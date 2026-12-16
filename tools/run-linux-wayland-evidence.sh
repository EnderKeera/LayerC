#!/usr/bin/env bash
set -Eeuo pipefail

tools_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$tools_dir/linux-lib.sh"

usage() {
  cat <<'EOF'
Usage: run-linux-wayland-evidence.sh <gnome|kde|wlroots> <native|flatpak>

Runs the physical Wayland preview checklist from docs/Wayland.md on the current
logged-in Wayland session without redirecting XDG_RUNTIME_DIR or modifying host
permissions, group membership, or extensions.

Environment:
  LAYERC_BIN_DIR             Installed binary directory for native mode (e.g. /usr/bin)
  LAYERC_BUILD_DIR           Native build directory fallback (default: build-linux)
  LAYERC_EVIDENCE_DIR        Artifact root (default: out/benchmarks/v27-wayland)
  LAYERC_INPUT_MODE          auto (default) or evdev (opt-in; never changes groups/Flatpak)
  LAYERC_MANUAL_RESULT       pass, fail, or pending; prompted on TTY when unset
  LAYERC_MANUAL_NOTES        Notes saved with the run
  LAYERC_BUILD_IDENTITY      Path to layerc-linux-build-identity.json (CI-deployed build)
  LAYERC_RUN_AUTOMATION      1 runs tools/run-linux-tests.sh --wayland required first
  LAYERC_AUTOMATION_SUMMARY  Existing summary.json to bind to this run
  LAYERC_REQUIRE_AUTOMATION  1 requires clean bound automated evidence or build identity
  LAYERC_RESOURCE_SAMPLES    Number of 1s resource samples (default: 10)
EOF
}

if [[ $# -ne 2 ]]; then
  usage >&2
  exit 64
fi

desktop=$1
mode=$2
case "$desktop" in gnome | kde | wlroots) ;; *)
  usage >&2
  exit 64
  ;;
esac
case "$mode" in native | flatpak) ;; *)
  usage >&2
  exit 64
  ;;
esac

input_mode=${LAYERC_INPUT_MODE:-auto}
case "$input_mode" in auto | evdev) ;; *)
  echo "error: LAYERC_INPUT_MODE must be auto or evdev" >&2
  exit 64
  ;;
esac

if [[ ${XDG_SESSION_TYPE:-} != wayland || -z ${WAYLAND_DISPLAY:-} ]]; then
  echo "error: run this from a logged-in Wayland session (XDG_SESSION_TYPE=wayland, WAYLAND_DISPLAY set)" >&2
  exit 77
fi

PYTHON=${PYTHON:-python3}
bin_dir=${LAYERC_BIN_DIR:-${LAYERC_BUILD_DIR:-build-linux}}
evidence_root=${LAYERC_EVIDENCE_DIR:-out/benchmarks/v27-wayland}
resource_samples=${LAYERC_RESOURCE_SAMPLES:-10}
[[ $resource_samples =~ ^[0-9]+$ ]] || {
  echo "error: LAYERC_RESOURCE_SAMPLES must be a non-negative integer" >&2
  exit 64
}

stamp=$(date -u +%Y%m%dT%H%M%SZ)
out="$evidence_root/$stamp-$desktop-$mode"
mkdir -p "$out"
exec > >(tee "$out/run.log") 2>&1

build_identity=${LAYERC_BUILD_IDENTITY:-}
automation_summary=${LAYERC_AUTOMATION_SUMMARY:-}
source_modes=0
[[ ${LAYERC_RUN_AUTOMATION:-0} == 1 ]] && source_modes=$((source_modes + 1))
[[ -n $automation_summary ]] && source_modes=$((source_modes + 1))
[[ -n $build_identity ]] && source_modes=$((source_modes + 1))
if (( source_modes > 1 )); then
  echo "error: set at most one of LAYERC_RUN_AUTOMATION, LAYERC_AUTOMATION_SUMMARY, or LAYERC_BUILD_IDENTITY" >&2
  exit 64
fi

build_source=local-build
if [[ -n $build_identity ]]; then
  [[ -f $build_identity ]] || {
    echo "error: missing build identity file: $build_identity" >&2
    exit 66
  }
  cp -- "$build_identity" "$out/layerc-linux-build-identity.json"
  build_source=ci-artifact
  printf 'status=ci-artifact\nsource=%s\n' "$build_identity" >"$out/automation-link.txt"
elif [[ ${LAYERC_RUN_AUTOMATION:-0} == 1 ]]; then
  automation_dir="$out/automated"
  flatpak_policy=off
  [[ $mode == flatpak ]] && flatpak_policy=required
  bash "$tools_dir/run-linux-tests.sh" --build-dir "${LAYERC_BUILD_DIR:-build-linux}" \
    --evidence-dir "$automation_dir" --wayland required --flatpak "$flatpak_policy"
  automation_summary="$automation_dir/summary.json"
fi

if [[ -n $automation_summary ]]; then
  commit=$(git rev-parse HEAD)
  "$PYTHON" - "$automation_summary" "$commit" "$mode" \
    "${LAYERC_REQUIRE_AUTOMATION:-0}" <<'PY'
import json
import sys
from pathlib import Path

summary = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
required = ["overall", "verify-headless", "verify-x11", "native-headless-smoke", "native-x11-smoke", "wayland", "dbus", "gjs"]
if sys.argv[3] == "flatpak":
    required.append("flatpak")
bad = [name for name in required if summary.get("automatedEvidence", {}).get(name, {}).get("status") != "pass"]
if summary.get("commit") != sys.argv[2]:
    raise SystemExit("automated evidence commit does not match the physical checkout")
if sys.argv[4] == "1" and summary.get("sourceTreeClean") is not True:
    raise SystemExit("release evidence requires a clean automated source tree")
if bad:
    raise SystemExit("automated evidence lacks passing stages: " + ", ".join(bad))
PY
  cp -- "$automation_summary" "$out/automated-summary.json"
  printf 'status=bound\nsource=%s\n' "$automation_summary" >"$out/automation-link.txt"
elif [[ -z $build_identity && ${LAYERC_REQUIRE_AUTOMATION:-0} == 1 ]]; then
  echo "error: LAYERC_REQUIRE_AUTOMATION=1 needs automated evidence or LAYERC_BUILD_IDENTITY" >&2
  exit 1
elif [[ -z $build_identity ]]; then
  printf 'status=not-bound\n' >"$out/automation-link.txt"
fi

if [[ -z $build_identity && ${LAYERC_REQUIRE_AUTOMATION:-0} == 1 && -n $(git status --porcelain 2>/dev/null || true) ]]; then
  echo "error: release physical evidence requires a clean checkout" >&2
  exit 1
fi

app_id=io.github.EnderKeera.LayerC
declare -a daemon ctl
if [[ $mode == native ]]; then
  daemon_bin="$bin_dir/layerd"
  ctl_bin="$bin_dir/layerctl"
  for command in "$daemon_bin" "$ctl_bin"; do
    [[ -x $command ]] || {
      echo "error: missing $command" >&2
      exit 66
    }
  done
  daemon=(env LAYERC_DISPLAY_BACKEND=wayland "$daemon_bin")
  if [[ $input_mode == evdev ]]; then
    daemon+=(--input=evdev)
  fi
  ctl=("$ctl_bin")
  sha256sum "$daemon_bin" "$ctl_bin" >"$out/binary-sha256.txt"
  [[ -x "$bin_dir/layere" ]] && sha256sum "$bin_dir/layere" >>"$out/binary-sha256.txt" || true
else
  command -v flatpak >/dev/null || { echo "error: flatpak is required" >&2; exit 66; }
  flatpak info "$app_id" >"$out/flatpak-info.txt"
  flatpak info --show-permissions "$app_id" >"$out/flatpak-permissions.txt"
  daemon=(flatpak run --env=LAYERC_DISPLAY_BACKEND=wayland --command=layerd "$app_id")
  if [[ $input_mode == evdev ]]; then
    daemon+=(--input=evdev)
  fi
  ctl=(flatpak run --command=layerctl "$app_id")
fi
run_ctl() { "${ctl[@]}" "$@"; }

{
  printf 'recordedAtUtc=%s\n' "$stamp"
  printf 'desktop=%s\nmode=%s\ninputMode=%s\nbuildSource=%s\n' \
    "$desktop" "$mode" "$input_mode" "$build_source"
  printf 'XDG_SESSION_TYPE=%s\n' "$XDG_SESSION_TYPE"
  printf 'XDG_CURRENT_DESKTOP=%s\n' "${XDG_CURRENT_DESKTOP:-}"
  printf 'WAYLAND_DISPLAY=%s\n' "$WAYLAND_DISPLAY"
  printf 'XWAYLAND_DISPLAY_SET=%s\n' "$([[ -n ${DISPLAY:-} ]] && echo yes || echo no)"
  uname -a
  if [[ -r /etc/os-release ]]; then
    grep -E '^(PRETTY_NAME|ID|VERSION_ID)=' /etc/os-release || true
  fi
} >"$out/environment.txt"

{
  case "$desktop" in
    kde)
      command -v kwin_wayland >/dev/null && kwin_wayland --version 2>&1 || true
      command -v plasmashell >/dev/null && plasmashell --version 2>&1 || true
      ;;
    gnome)
      command -v gnome-shell >/dev/null && gnome-shell --version 2>&1 || true
      command -v gnome-extensions >/dev/null &&
        gnome-extensions info layerc@enderkeera.github.io 2>&1 || true
      ;;
    wlroots)
      command -v sway >/dev/null && sway --version 2>&1 || true
      command -v labwc >/dev/null && labwc --version 2>&1 || true
      command -v hyprctl >/dev/null && hyprctl version 2>&1 | head -n 5 || true
      ;;
  esac
  command -v pipewire >/dev/null && pipewire --version 2>&1 || true
} >"$out/compositor-versions.txt"

if command -v kscreen-doctor >/dev/null 2>&1; then
  kscreen-doctor -o >"$out/outputs.txt" 2>&1 || true
elif command -v wlr-randr >/dev/null 2>&1; then
  wlr-randr >"$out/outputs.txt" 2>&1 || true
fi

git rev-parse HEAD >"$out/git-head.txt" 2>/dev/null || true
git status --short >"$out/git-status.txt" 2>/dev/null || true

if "${ctl[@]}" status --json >"$out/existing-daemon-status.json" \
    2>"$out/existing-daemon-error.txt"; then
  echo "error: a daemon is already active; stop it yourself before physical testing" >&2
  exit 1
fi

cat >"$out/manual-checklist.txt" <<'EOF'
Confirm all applicable Wayland preview items (docs/Wayland.md) before entering pass:
- Provider names, states, and reason tokens in status-before/status-after match the desktop.
- Native vs XWayland window matching behaves as documented (no false target claims).
- Overlay stacking, click-through, fullscreen visibility, and mixed-DPI scaling work on physical outputs.
- ScreenCast portal deny/cancel/grant/revoke and PipeWire capture work without repeated consent loops.
- Input stays passive: default XWayland XI2 reports degraded xwayland_focus_only; opt-in evdev
  (pre-existing input group only, never auto-added; Flatpak stays unavailable by default) triggers
  cooldowns and survives hotplug without grabbing or synthesizing input.
- Editor diagnostics mirror LayerD's display/provider rows; XWayland-only limitations stay visible.
- Stopping the daemon clears every owned surface, KWin script / GNOME actor, portal session, and socket.
EOF

layerc_daemon_pid=
cleanup() { layerc_daemon_cleanup run_ctl; }
trap cleanup EXIT

layerc_daemon_start run_ctl \
  "$out/layerd.log" "$out/status-before.json" \
  50 0.1 "error: daemon did not become ready" \
  "error: the daemon launched by this script exited before readiness" "${daemon[@]}"

echo "=== Initial LayerD Wayland status ==="
"$PYTHON" "$tools_dir/linux_deploy.py" status-summary --status-file "$out/status-before.json" || true

runtime_pid=$layerc_daemon_pid
if [[ $mode == flatpak ]]; then
  flatpak_pid=$(flatpak ps --columns=pid,application 2>/dev/null |
    awk -v app="$app_id" '$2 == app { print $1; exit }')
  [[ -n ${flatpak_pid:-} ]] && runtime_pid=$flatpak_pid
fi
for ((i = 0; i < resource_samples; ++i)); do
  ps -p "$runtime_pid" -o pid=,etimes=,pcpu=,rss=,vsz= >>"$out/resources.txt" 2>/dev/null || true
  if [[ -r /proc/$runtime_pid/smaps_rollup ]]; then
    awk '/^(Pss|Private_Clean|Private_Dirty|Swap):/ { printf "%s %s %s; ", $1, $2, $3 } END { print "" }' \
      "/proc/$runtime_pid/smaps_rollup" >>"$out/resources.txt" 2>/dev/null || true
  fi
  if [[ -d /proc/$runtime_pid/fd ]]; then
    printf 'fd=%s\n' "$(find "/proc/$runtime_pid/fd" -mindepth 1 -maxdepth 1 2>/dev/null | wc -l)" \
      >>"$out/resources.txt"
  fi
  sleep 1
done

cat "$out/manual-checklist.txt"
manual_result=${LAYERC_MANUAL_RESULT:-}
manual_notes=${LAYERC_MANUAL_NOTES:-}
if [[ -z $manual_result && -t 0 ]]; then
  read -r -p 'Manual checks result [pass/fail/pending]: ' manual_result
  read -r -p 'Notes: ' manual_notes
fi
manual_result=${manual_result:-pending}
case "$manual_result" in pass | fail | pending) ;; *)
  echo "error: manual result must be pass, fail, or pending" >&2
  exit 64
esac
printf 'result=%s\nnotes=%s\n' "$manual_result" "$manual_notes" \
  >"$out/manual-result.txt"

"${ctl[@]}" status --json >"$out/status-after.json"
echo "=== Final LayerD Wayland status ==="
"$PYTHON" "$tools_dir/linux_deploy.py" status-summary --status-file "$out/status-after.json" || true

layerc_daemon_stop run_ctl
trap - EXIT

"$PYTHON" - "$out" "$stamp" "$desktop" "$mode" "$input_mode" "$manual_result" "$build_source" <<'PY'
import json
import sys
from pathlib import Path

root = Path(sys.argv[1])
automated_state = (
    "ci-artifact"
    if (root / "layerc-linux-build-identity.json").exists()
    else "bound"
    if (root / "automated-summary.json").exists()
    else "not-bound"
)
summary = {
    "schemaVersion": 1,
    "recordedAtUtc": sys.argv[2],
    "desktop": sys.argv[3],
    "packageMode": sys.argv[4],
    "inputMode": sys.argv[5],
    "manualResult": sys.argv[6],
    "buildSource": sys.argv[7],
    "automatedEvidence": automated_state,
    "evidenceKind": "physical-wayland",
}
(root / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
PY

layerc_write_sha256sums "$out"

echo "Wayland preview evidence archived in $out"
if [[ $manual_result != pass ]]; then
  echo "error: physical Wayland checklist is not passed" >&2
  exit 2
fi
