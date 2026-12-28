#Requires -Version 5.1
[CmdletBinding()]
param(
    [string]$BaselineBuildDirectory = '',
    [string]$CandidateBuildDirectory = '',
    [ValidateRange(10, 200)]
    [int]$Samples = 40,
    [string]$OutputPath = '',
    [switch]$IncludeInputDisplay
)

$ErrorActionPreference = 'Stop'
$repository = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($BaselineBuildDirectory)) {
    $BaselineBuildDirectory = Join-Path $repository 'build\mingw-v11'
}
if ([string]::IsNullOrWhiteSpace($CandidateBuildDirectory)) {
    $CandidateBuildDirectory = Join-Path $repository 'build\mingw-preset'
}
$BaselineBuildDirectory = [IO.Path]::GetFullPath($BaselineBuildDirectory)
$CandidateBuildDirectory = [IO.Path]::GetFullPath($CandidateBuildDirectory)
Import-Module (Join-Path $PSScriptRoot 'LayerC.Tools.psm1') -Force
Assert-LayerCExecutables $BaselineBuildDirectory @('layerd.exe')
Assert-LayerCExecutables $CandidateBuildDirectory @('layerd.exe', 'lctest.exe')
Assert-LayerCQuiescent -ProcessNames layerd, lctest `
    -FailureMessage 'Close existing LayerD and lctest processes before the latency benchmark.'

function Send-TriggerChord {
    $scanCode = 0x0008 # KEYEVENTF_SCANCODE
    $keyUp = 0x0002
    [LayerCBenchmarkNative]::keybd_event(0x10, 42, $scanCode, [UIntPtr]::Zero)
    [LayerCBenchmarkNative]::keybd_event(0x45, 18, $scanCode, [UIntPtr]::Zero)
    [LayerCBenchmarkNative]::keybd_event(0x45, 18, $scanCode -bor $keyUp, [UIntPtr]::Zero)
    [LayerCBenchmarkNative]::keybd_event(0x10, 42, $scanCode -bor $keyUp, [UIntPtr]::Zero)
}

function Percentile([double[]]$Values, [double]$P) {
    $ordered = @($Values | Sort-Object)
    $index = [Math]::Ceiling($P * $ordered.Count) - 1
    return $ordered[[Math]::Max(0, [Math]::Min($ordered.Count - 1, $index))]
}

# The input panel stays visible at rest. Timestamp the same cooldown HWND
# in all three legs, never the first window in Z order.
function Find-HiddenPulse([int]$DaemonId) {
    $after = [IntPtr]::Zero
    $hidden = [IntPtr]::Zero
    $count = 0
    $visible = 0
    for ($i = 0; $i -lt 16; ++$i) {
        $after = [LayerCBenchmarkNative]::FindWindowEx(
            [IntPtr]::Zero, $after, 'LayerDOverlayWindow', 'LayerD Overlay')
        if ($after -eq [IntPtr]::Zero) { break }
        [uint32]$owner = 0
        [void][LayerCBenchmarkNative]::GetWindowThreadProcessId($after, [ref]$owner)
        if ($owner -ne $DaemonId) { continue }
        ++$count
        if ([LayerCBenchmarkNative]::IsWindowVisible($after)) { ++$visible }
        else { $hidden = $after }
    }
    if ($count -eq 2 -and $visible -eq 1) { return $hidden }
    return [IntPtr]::Zero
}

function Measure-Version([string]$BuildDirectory, [Diagnostics.Process]$Game, [switch]$WithInput) {
    $daemon = $null
    $activator = New-Object -ComObject WScript.Shell
    try {
        $daemon = Start-LayerCDaemon -BuildDirectory $BuildDirectory
        $overlay = [IntPtr]::Zero
        for ($attempt = 0; $attempt -lt 80; ++$attempt) {
            if ($daemon.HasExited) { throw "LayerD exited with code $($daemon.ExitCode)." }
            $Game.Refresh()
            $foreground = Set-BenchmarkForeground $Game $activator
            # Overlay HWNDs are created lazily on the first visible cooldown.
            # Warm the real Raw Input path after giving profile/window matching
            # time to settle; the timed samples below begin only after it hides.
            if ($foreground -and $attempt -ge 10 -and
                    ($attempt % 5) -eq 0) {
                Send-TriggerChord
            }
            if ($WithInput) {
                if ($attempt -gt 10) { $overlay = Find-HiddenPulse $daemon.Id }
            } else {
                $overlay = [LayerCBenchmarkNative]::FindWindow('LayerDOverlayWindow', 'LayerD Overlay')
            }
            if ($overlay -ne [IntPtr]::Zero) { break }
            Start-Sleep -Milliseconds 100
        }
        if ($overlay -eq [IntPtr]::Zero) { throw 'LayerD did not create the benchmark overlay.' }
        $values = [Collections.Generic.List[double]]::new()
        for ($sample = 0; $sample -lt $Samples; ++$sample) {
            for ($attempt = 0; $attempt -lt 200 -and
                    [LayerCBenchmarkNative]::IsWindowVisible($overlay); ++$attempt) {
                Start-Sleep -Milliseconds 2
            }
            if ([LayerCBenchmarkNative]::IsWindowVisible($overlay)) {
                throw 'Overlay did not return to its ready-hidden state.'
            }
            if (-not (Set-BenchmarkForeground $Game $activator)) {
                throw 'Benchmark sample interrupted: lctest lost foreground.'
            }
            $clock = [Diagnostics.Stopwatch]::StartNew()
            Send-TriggerChord
            while (-not [LayerCBenchmarkNative]::IsWindowVisible($overlay) -and
                   $clock.Elapsed.TotalMilliseconds -lt 500.0) {
                [Threading.Thread]::SpinWait(64)
            }
            $clock.Stop()
            if (-not [LayerCBenchmarkNative]::IsWindowVisible($overlay)) {
                throw 'Injected benchmark chord did not produce an overlay transition.'
            }
            $values.Add($clock.Elapsed.TotalMilliseconds)
        }
        return $values.ToArray()
    } finally {
        Stop-LayerCBenchmarkProcess -Process $daemon
    }
}

function Get-Summary([double[]]$Values) {
    return [ordered]@{
        samples = $Values.Count
        medianMs = [Math]::Round((Percentile $Values 0.5), 3)
        p95Ms = [Math]::Round((Percentile $Values 0.95), 3)
        minimumMs = [Math]::Round(($Values | Measure-Object -Minimum).Minimum, 3)
        maximumMs = [Math]::Round(($Values | Measure-Object -Maximum).Maximum, 3)
    }
}

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
if ([string]::IsNullOrWhiteSpace($OutputPath)) {
    $outputDirectory = Join-Path $repository 'out\benchmarks'
    [IO.Directory]::CreateDirectory($outputDirectory) | Out-Null
    $OutputPath = Join-Path $outputDirectory "v22-input-overlay-latency-$stamp.json"
}
$temporary = Join-Path ([IO.Path]::GetTempPath()) "LayerC-latency-$PID-$stamp"
$profiles = Join-Path $temporary 'profiles'
[IO.Directory]::CreateDirectory($profiles) | Out-Null
$profile = @'
{
  "schemaVersion": 1,
  "id": "latency", "name": "Latency gate",
  "game": {"executableName":"lctest.exe"},
  "cooldowns": [{"id":"pulse","name":"Pulse","durationMs":120}],
  "panels": [{"id":"pulse-bar","name":"Pulse","style":"bar",
    "bar":{"width":240,"height":20,"fillColor":"#50BAC8",
      "backgroundColor":"#202A31","borderColor":"#80D8E8",
      "textColor":"#F1F5F7","hideWhenReady":true},
    "anchorX":0.5,"anchorY":0.75,"cooldowns":["pulse"]}],
  "bindings": [{"cooldownId":"pulse","chord":[
    {"device":"keyboard","code":42},{"device":"keyboard","code":18}]}]
}
'@
# Keep the baseline and ordinary candidate profiles byte-identical. Only the
# withInput legs have a bound-input panel.
$withInput = $profile | ConvertFrom-Json
$withInput.schemaVersion = 5
# Schema 5 rejects a profile without these collections.
foreach ($name in 'modules', 'hidBindings', 'cooldownGroups') {
    $withInput | Add-Member -NotePropertyName $name -NotePropertyValue @()
}
$withInput.cooldowns[0] | Add-Member -NotePropertyName recovery -NotePropertyValue 'single'
$withInput.panels += @([ordered]@{
    id = 'keys'; name = 'Bound keys'; style = 'bar'
    anchorX = 0.5; anchorY = 0.25
    bar = $withInput.panels[0].bar
    cooldowns = @()
    items = @([ordered]@{ id = 'pressed'; kind = 'input'; cooldownId = 'pulse' })
})
$inputProfile = $withInput | ConvertTo-Json -Depth 10

# The second round mirrors the first, so a steady drift in the machine or the
# shared lctest window affects every version equally instead of the later one.
$order = @('baseline', 'candidate')
if ($IncludeInputDisplay) { $order += 'withInput' }
$mirrored = @($order)
[Array]::Reverse($mirrored)
$legs = $order + $mirrored
$pooled = @{}
foreach ($name in $order) { $pooled[$name] = [Collections.Generic.List[double]]::new() }
$legResults = [Collections.Generic.List[object]]::new()
$oldProfiles = [Environment]::GetEnvironmentVariable('LAYERC_PROFILE_DIR', 'Process')
$game = $null
try {
    Enter-LayerCProfileSandbox -ProfileDirectory $profiles
    $game = Start-Process -FilePath (Join-Path $CandidateBuildDirectory 'lctest.exe') -PassThru
    for ($attempt = 0; $attempt -lt 80; ++$attempt) {
        Start-Sleep -Milliseconds 50
        $game.Refresh()
        if ($game.MainWindowHandle -ne 0) { break }
    }
    if ($game.MainWindowHandle -eq 0) { throw 'lctest did not create its window.' }
    foreach ($leg in $legs) {
        $display = $leg -eq 'withInput'
        $text = if ($display) { $inputProfile } else { $profile }
        [IO.File]::WriteAllText((Join-Path $profiles 'latency.json'), $text,
            (New-Object Text.UTF8Encoding($false)))
        Start-Sleep -Milliseconds 500
        $build = if ($leg -eq 'baseline') { $BaselineBuildDirectory } else { $CandidateBuildDirectory }
        [double[]]$values = Measure-Version $build $game -WithInput:$display
        $pooled[$leg].AddRange($values)
        $legResults.Add([ordered]@{ version = $leg; result = Get-Summary $values })
    }
    $baseline = Get-Summary $pooled['baseline'].ToArray()
    $candidate = Get-Summary $pooled['candidate'].ToArray()
    $medianRegression = $candidate.medianMs - $baseline.medianMs
    $p95Regression = $candidate.p95Ms - $baseline.p95Ms
    $thresholds = [ordered]@{ maximumAllowedRegressionMs = 1.0 }
    $passed = $medianRegression -le $thresholds.maximumAllowedRegressionMs -and
        $p95Regression -le $thresholds.maximumAllowedRegressionMs
    $data = [ordered]@{
        samplesPerVersion = $baseline.samples
        samplesPerLeg = $Samples
        baselineBuild = $BaselineBuildDirectory
        candidateBuild = $CandidateBuildDirectory
        baseline = $baseline
        candidate = $candidate
        medianRegressionMs = [Math]::Round($medianRegression, 3)
        p95RegressionMs = [Math]::Round($p95Regression, 3)
        legs = $legResults.ToArray()
        note = 'Same-machine A/B in mirrored order through the real Raw Input chord and hidden-to-visible overlay transition.'
    }
    if ($IncludeInputDisplay) {
        $shown = Get-Summary $pooled['withInput'].ToArray()
        $data['candidateWithInput'] = $shown
        $data['inputMedianRegressionMs'] = [Math]::Round($shown.medianMs - $baseline.medianMs, 3)
        $data['inputP95RegressionMs'] = [Math]::Round($shown.p95Ms - $baseline.p95Ms, 3)
        $passed = $passed -and
            $data.inputMedianRegressionMs -le $thresholds.maximumAllowedRegressionMs -and
            $data.inputP95RegressionMs -le $thresholds.maximumAllowedRegressionMs
    }
    $result = New-LayerCBenchmarkResult -OutputPath $OutputPath `
        -BuildDirectory $CandidateBuildDirectory -Data $data `
        -Thresholds $thresholds -Passed $passed -Depth 6
    $result | ConvertTo-Json -Depth 6
    if (-not $passed) { exit 1 }
} finally {
    if ($null -ne $game -and -not $game.HasExited) {
        [void]$game.CloseMainWindow()
        if (-not $game.WaitForExit(3000)) {
            Stop-Process -Id $game.Id -Force -ErrorAction SilentlyContinue
        }
    }
    Exit-LayerCProfileSandbox -PreviousDirectory $oldProfiles `
        -TemporaryDirectory $temporary
}
