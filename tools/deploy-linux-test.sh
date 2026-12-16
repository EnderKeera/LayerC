#!/usr/bin/env bash
set -Eeuo pipefail

tools_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$tools_dir/linux-lib.sh"

APP_ID=io.github.EnderKeera.LayerC
FLATPAK_RUNTIME=org.freedesktop.Platform//25.08
FLATHUB_URL=https://dl.flathub.org/repo/flathub.flatpakrepo
PYTHON=${PYTHON:-python3}

usage() {
  cat <<'EOF'
Usage:
  deploy-linux-test.sh deploy [source] [options]
  deploy-linux-test.sh smoke [--mode flatpak|deb|native] [--session headless|x11|wayland|current] [--bin-dir DIR]
  deploy-linux-test.sh uninstall [--mode flatpak|deb]

Rapidly download, verify, install, and smoke-test a Linux LayerC build from
GitHub Actions CI artifacts, a release tag, or a local package/artifact dir.

Deploy sources (pick exactly one):
  --pr NUMBER             Latest successful CI run for PR head/merge commit
  --branch NAME           Latest successful CI run on branch NAME
  --commit SHA            Latest successful CI run for exact 40-hex commit
  --run-id ID             Exact GitHub Actions CI run ID
  --release TAG           GitHub release tag (verifies SHA256SUMS)
  --from-package PATH     Local .flatpak/.deb file or staged CI artifact dir

Options:
  --mode flatpak|deb      Package mode (default: flatpak; distro-agnostic)
  --repo OWNER/REPO       GitHub repository (default: detected via gh or EnderKeera/LayerC)
  --stage-dir DIR         Staging directory for downloads and identity files
  --download-only         Download and verify only; do not install
  --install-runtime       Allow adding Flathub (--user) and installing runtime 25.08
  --install-deb           Required opt-in to run sudo apt-get install for .deb mode
  --smoke MODE            Run post-deploy smoke: headless, x11, wayland, or current
  --bin-dir DIR           Binary directory for `smoke --mode native` (default: /usr/bin)
  -h, --help              Show this help

Product boundaries:
  - Never adds Flatpak --device=all or broadens sandbox permissions.
  - Never modifies input group membership, enables systemd units, or enables
    the GNOME Shell extension automatically.
  - Never stops an already-running daemon owned by the user.
EOF
}

fail() { echo "error: $*" >&2; exit 1; }
note() { printf '==> %s\n' "$*"; }

resolve_repo() {
  local repo=$1
  if [[ -z $repo ]]; then
    if command -v gh >/dev/null 2>&1; then
      repo=$(gh repo view --json nameWithOwner -q .nameWithOwner 2>/dev/null || true)
    fi
    repo=${repo:-EnderKeera/LayerC}
  fi
  [[ $repo =~ ^[A-Za-z0-9-]{1,39}/[A-Za-z0-9._-]{1,100}$ ]] || fail "Invalid repository: $repo"
  printf '%s\n' "$repo"
}

default_stage_dir() {
  local mode=$1 stamp repo_root
  stamp=$(date -u +%Y%m%dT%H%M%SZ)
  repo_root=$(cd -- "$tools_dir/.." && pwd)
  if [[ -d $repo_root/.git || -f $repo_root/.git ]]; then
    printf '%s/out/linux-deploy/%s-%s\n' "$repo_root" "$stamp" "$mode"
  else
    printf '%s/layerc-deploy-%s-%s\n' "${TMPDIR:-/tmp}" "$stamp" "$mode"
  fi
}

run_smoke() {
  local mode=$1 session=$2 bin_dir=$3
  local smoke_dir daemon ctl
  local -a daemon_cmd ctl_cmd env_cmd

  case "$mode" in
    flatpak)
      command -v flatpak >/dev/null 2>&1 || fail 'flatpak is required.'
      flatpak info "$APP_ID" >/dev/null 2>&1 || fail "$APP_ID is not installed in Flatpak."
      daemon_cmd=(flatpak run --command=layerd "$APP_ID")
      ctl_cmd=(flatpak run --command=layerctl "$APP_ID")
      ;;
    deb | native)
      daemon="$bin_dir/layerd"
      ctl="$bin_dir/layerctl"
      [[ -x $daemon ]] || fail "Missing executable: $daemon"
      [[ -x $ctl ]] || fail "Missing executable: $ctl"
      daemon_cmd=("$daemon")
      ctl_cmd=("$ctl")
      ;;
    *) fail "Unsupported smoke mode: $mode" ;;
  esac

  smoke_dir=$(mktemp -d "${TMPDIR:-/tmp}/layerc-smoke-XXXXXX")
  layerc_daemon_pid=
  smoke_ctl() { "${env_cmd[@]}" "${ctl_cmd[@]}" "$@"; }
  smoke_cleanup() {
    layerc_daemon_cleanup smoke_ctl
    rm -rf -- "$smoke_dir"
  }
  trap smoke_cleanup EXIT

  case "$session" in
    headless)
      mkdir -p "$smoke_dir/config" "$smoke_dir/data" "$smoke_dir/runtime"
      chmod 700 "$smoke_dir/runtime"
      if [[ $mode == flatpak ]]; then
        env_cmd=(env -u DISPLAY -u WAYLAND_DISPLAY -u WAYLAND_SOCKET
          LAYERC_DISPLAY_BACKEND=auto)
        daemon_cmd=(flatpak run --env=LAYERC_DISPLAY_BACKEND=auto
          --unset-env=DISPLAY --unset-env=WAYLAND_DISPLAY --unset-env=WAYLAND_SOCKET
          --command=layerd "$APP_ID")
        ctl_cmd=(flatpak run --unset-env=DISPLAY --unset-env=WAYLAND_DISPLAY
          --unset-env=WAYLAND_SOCKET --command=layerctl "$APP_ID")
      else
        env_cmd=(env -u DISPLAY -u WAYLAND_DISPLAY -u WAYLAND_SOCKET
          XDG_CONFIG_HOME="$smoke_dir/config"
          XDG_DATA_HOME="$smoke_dir/data"
          XDG_RUNTIME_DIR="$smoke_dir/runtime"
          LAYERC_DISPLAY_BACKEND=auto)
      fi
      if smoke_ctl status --json >/dev/null 2>&1; then
        fail 'A LayerC daemon is already active on this socket; stop it before running smoke.'
      fi
      note "Starting headless smoke ($mode)"
      layerc_daemon_start smoke_ctl "$smoke_dir/layerd.log" "$smoke_dir/status.json" \
        50 0.1 'error: daemon did not become ready' \
        'error: daemon exited before readiness' "${env_cmd[@]}" "${daemon_cmd[@]}"
      "$PYTHON" "$tools_dir/linux_deploy.py" status-summary \
        --status-file "$smoke_dir/status.json" --require-session none
      layerc_daemon_stop smoke_ctl
      ;;
    x11)
      command -v xvfb-run >/dev/null 2>&1 || fail 'xvfb-run (xvfb) is required for --smoke x11.'
      mkdir -p "$smoke_dir/config" "$smoke_dir/data" "$smoke_dir/runtime"
      chmod 700 "$smoke_dir/runtime"
      note "Starting private Xvfb smoke ($mode)"
      if [[ $mode == flatpak ]]; then
        xvfb-run -a bash -Eeuo pipefail -c '
          source "$1/linux-lib.sh"
          app=$2 smoke=$3 py=$4 tools=$1
          ctl() { flatpak run --command=layerctl "$app" "$@"; }
          if ctl status --json >/dev/null 2>&1; then
            echo "error: a Flatpak LayerC daemon is already running" >&2
            exit 1
          fi
          layerc_daemon_pid=
          trap "layerc_daemon_cleanup ctl" EXIT
          layerc_x11_exec 50 0.2 true
          layerc_daemon_start ctl "$smoke/layerd.log" "$smoke/status.json" \
            50 0.1 "error: daemon did not become ready" \
            "error: daemon exited before readiness" \
            flatpak run --env=LAYERC_DISPLAY_BACKEND=x11 --unset-env=WAYLAND_DISPLAY \
            --unset-env=WAYLAND_SOCKET --command=layerd "$app"
          "$py" "$tools/linux_deploy.py" status-summary \
            --status-file "$smoke/status.json" --require-session x11
          layerc_daemon_stop ctl
          trap - EXIT
        ' _ "$tools_dir" "$APP_ID" "$smoke_dir" "$PYTHON"
      else
        xvfb-run -a bash -Eeuo pipefail -c '
          source "$1/linux-lib.sh"
          daemon=$2 ctl_bin=$3 smoke=$4 py=$5 tools=$1
          export XDG_CONFIG_HOME="$smoke/config" XDG_DATA_HOME="$smoke/data" XDG_RUNTIME_DIR="$smoke/runtime"
          unset WAYLAND_DISPLAY WAYLAND_SOCKET
          ctl() { "$ctl_bin" "$@"; }
          layerc_daemon_pid=
          trap "layerc_daemon_cleanup ctl" EXIT
          layerc_x11_exec 50 0.2 true
          layerc_daemon_start ctl "$smoke/layerd.log" "$smoke/status.json" \
            50 0.1 "error: daemon did not become ready" \
            "error: daemon exited before readiness" \
            env LAYERC_DISPLAY_BACKEND=x11 "$daemon"
          "$py" "$tools/linux_deploy.py" status-summary \
            --status-file "$smoke/status.json" --require-session x11
          layerc_daemon_stop ctl
          trap - EXIT
        ' _ "$tools_dir" "$daemon" "$ctl" "$smoke_dir" "$PYTHON"
      fi
      ;;
    wayland | current)
      env_cmd=(env)
      local require_flag=()
      if [[ $session == wayland ]]; then
        [[ -n ${WAYLAND_DISPLAY:-} ]] || fail 'WAYLAND_DISPLAY must be set for --smoke wayland.'
        if [[ $mode == flatpak ]]; then
          daemon_cmd=(flatpak run --env=LAYERC_DISPLAY_BACKEND=wayland --command=layerd "$APP_ID")
        else
          daemon_cmd=(env LAYERC_DISPLAY_BACKEND=wayland "$daemon")
        fi
        require_flag=(--require-session wayland)
      fi
      if smoke_ctl status --json >/dev/null 2>&1; then
        fail 'A LayerC daemon is already active; stop it yourself before running smoke.'
      fi
      note "Starting live session smoke ($mode, $session)"
      layerc_daemon_start smoke_ctl "$smoke_dir/layerd.log" "$smoke_dir/status.json" \
        50 0.1 'error: daemon did not become ready' \
        'error: daemon exited before readiness' "${daemon_cmd[@]}"
      "$PYTHON" "$tools_dir/linux_deploy.py" status-summary \
        --status-file "$smoke_dir/status.json" "${require_flag[@]}"
      layerc_daemon_stop smoke_ctl
      ;;
    *) fail "Unsupported smoke session: $session" ;;
  esac

  trap - EXIT
  rm -rf -- "$smoke_dir"
  note "Smoke passed ($mode, $session)."
}

install_flatpak_bundle() {
  local bundle=$1 allow_runtime=$2 stage=$3
  command -v flatpak >/dev/null 2>&1 || fail 'flatpak is required to install a Flatpak bundle.'
  if ! flatpak info "$FLATPAK_RUNTIME" >/dev/null 2>&1; then
    if [[ $allow_runtime == 1 ]]; then
      note "Installing Flatpak runtime $FLATPAK_RUNTIME (--user)"
      flatpak remote-add --user --if-not-exists flathub "$FLATHUB_URL"
      flatpak install --user -y flathub "$FLATPAK_RUNTIME"
    else
      fail "Missing Flatpak runtime $FLATPAK_RUNTIME. Re-run with --install-runtime or run:
  flatpak remote-add --user --if-not-exists flathub $FLATHUB_URL
  flatpak install --user -y flathub $FLATPAK_RUNTIME"
    fi
  fi
  note "Installing $bundle into user Flatpak scope"
  flatpak install --user --reinstall -y "$bundle"
  flatpak info --user "$APP_ID" >"$stage/flatpak-info.txt"
  flatpak info --user --show-permissions "$APP_ID" >"$stage/flatpak-permissions.txt"
  local installed_commit
  installed_commit=$(flatpak info --user --show-commit "$APP_ID")
  printf '%s\n' "$installed_commit" >"$stage/flatpak-installed-commit.txt"
  note "Installed Flatpak $APP_ID (commit $installed_commit)"
}

install_deb_package() {
  local deb=$1 allow_deb=$2 stage=$3
  if [[ $allow_deb != 1 ]]; then
    fail "Refusing to invoke sudo apt-get install without --install-deb.
Verified package is staged at: $deb
Install manually with: sudo apt-get install -y $(printf '%q' "$deb")
Or re-run with --install-deb."
  fi
  command -v sudo >/dev/null 2>&1 || fail 'sudo is required for --install-deb.'
  command -v apt-get >/dev/null 2>&1 || fail 'apt-get is required for --install-deb.'
  note "Installing $deb via sudo apt-get install"
  sudo apt-get install -y "$deb"
  dpkg -s layerc >"$stage/deb-installed.txt"
  sha256sum /usr/bin/layerd /usr/bin/layerctl /usr/bin/layercal /usr/bin/layere \
    >"$stage/binary-sha256.txt" 2>/dev/null || true
  note "Installed Debian package layerc."
}

cmd_deploy() {
  local mode=flatpak repo='' stage_dir='' pr='' branch='' commit='' run_id='' release_tag=''
  local from_package='' download_only=0 install_runtime=0 install_deb=0 smoke_mode=''

  while [[ $# -gt 0 ]]; do
    case "$1" in
      --mode) mode=${2:?}; shift 2 ;;
      --repo) repo=${2:?}; shift 2 ;;
      --stage-dir) stage_dir=${2:?}; shift 2 ;;
      --pr) pr=${2:?}; shift 2 ;;
      --branch) branch=${2:?}; shift 2 ;;
      --commit) commit=${2:?}; shift 2 ;;
      --run-id) run_id=${2:?}; shift 2 ;;
      --release) release_tag=${2:?}; shift 2 ;;
      --from-package) from_package=${2:?}; shift 2 ;;
      --download-only) download_only=1; shift ;;
      --install-runtime) install_runtime=1; shift ;;
      --install-deb) install_deb=1; shift ;;
      --smoke) smoke_mode=${2:?}; shift 2 ;;
      -h | --help) usage; exit 0 ;;
      *) fail "Unknown option: $1" ;;
    esac
  done

  case "$mode" in flatpak | deb) ;; *) fail "--mode must be flatpak or deb." ;; esac

  local source_count=0
  for src in "$pr" "$branch" "$commit" "$run_id" "$release_tag" "$from_package"; do
    [[ -n $src ]] && source_count=$((source_count + 1))
  done
  if [[ $source_count -ne 1 ]]; then
    fail 'Specify exactly one source: --pr, --branch, --commit, --run-id, --release, or --from-package.'
  fi

  stage_dir=${stage_dir:-$(default_stage_dir "$mode")}
  mkdir -p "$stage_dir"
  stage_dir=$(cd -- "$stage_dir" && pwd)

  local package_path='' identity_path=''

  if [[ -n $from_package ]]; then
    if [[ -d $from_package ]]; then
      if [[ -f $from_package/layerc-linux-build-identity.json ]]; then
        identity_path="$from_package/layerc-linux-build-identity.json"
        cp "$identity_path" "$stage_dir/layerc-linux-build-identity.json"
        identity_path="$stage_dir/layerc-linux-build-identity.json"
      fi
      if [[ -d $from_package/packages ]]; then
        package_path=$("$PYTHON" - "$from_package/packages" "$mode" <<'PY'
import sys
from pathlib import Path
p = Path(sys.argv[1])
mode = sys.argv[2]
files = sorted(p.glob("*.flatpak" if mode == "flatpak" else "layerc_*.deb"))
if len(files) != 1:
    raise SystemExit(f"expected 1 {mode} package in {p}, found {len(files)}")
print(files[0])
PY
        )
      else
        package_path=$("$PYTHON" - "$from_package" "$mode" <<'PY'
import sys
from pathlib import Path
p = Path(sys.argv[1])
mode = sys.argv[2]
files = sorted(p.glob("*.flatpak" if mode == "flatpak" else "layerc_*.deb"))
if len(files) != 1:
    raise SystemExit(f"expected 1 {mode} package in {p}, found {len(files)}")
print(files[0])
PY
        )
      fi
    elif [[ -f $from_package ]]; then
      package_path=$(cd -- "$(dirname -- "$from_package")" && pwd)/$(basename -- "$from_package")
    else
      fail "Path does not exist: $from_package"
    fi
    note "Using local package: $package_path"
  elif [[ -n $release_tag ]]; then
    command -v gh >/dev/null 2>&1 || fail 'gh CLI is required to download releases.'
    repo=$(resolve_repo "$repo")
    local dl="$stage_dir/release"
    mkdir -p "$dl"
    local pattern='*.flatpak'
    [[ $mode == deb ]] && pattern='layerc_*.deb'
    note "Downloading release $release_tag ($pattern + SHA256SUMS) from $repo"
    gh release download "$release_tag" --repo "$repo" --dir "$dl" \
      --pattern 'SHA256SUMS' --pattern "$pattern"
    package_path=$("$PYTHON" "$tools_dir/linux_deploy.py" verify-release \
      --download-dir "$dl" --package-mode "$mode" --print-field package)
    note "Verified release package: $package_path"
  else
    command -v gh >/dev/null 2>&1 || fail 'gh CLI is required to download CI artifacts.'
    repo=$(resolve_repo "$repo")

    if [[ -n $pr ]]; then
      [[ $pr =~ ^[1-9][0-9]*$ ]] || fail 'PR number must be a positive integer.'
      commit=$(gh pr view "$pr" --repo "$repo" --json headRefOid,state,mergeCommit \
        -q 'if .state == "MERGED" then .mergeCommit.oid else .headRefOid end')
      [[ $commit =~ ^[0-9a-fA-F]{40}$ ]] || fail "Could not resolve commit for PR #$pr."
      commit=${commit,,}
      note "Resolved PR #$pr -> commit $commit"
    fi

    if [[ -z $run_id ]]; then
      if [[ -n $commit ]]; then
        [[ $commit =~ ^[0-9a-fA-F]{40}$ ]] || fail 'Commit must be a 40-digit hex SHA.'
        commit=${commit,,}
        run_id=$(gh run list --repo "$repo" --workflow CI --commit "$commit" \
          --status success --limit 1 --json databaseId -q '.[0].databaseId // empty')
        [[ -n $run_id ]] || fail "No successful CI run found for commit $commit in $repo."
      elif [[ -n $branch ]]; then
        run_id=$(gh run list --repo "$repo" --workflow CI --branch "$branch" \
          --status success --limit 1 --json databaseId -q '.[0].databaseId // empty')
        [[ -n $run_id ]] || fail "No successful CI run found for branch $branch in $repo."
      fi
    fi
    [[ $run_id =~ ^[1-9][0-9]*$ ]] || fail "Invalid CI run id: $run_id"

    local artifact_name=layerc-linux-flatpak-evidence
    [[ $mode == deb ]] && artifact_name=layerc-linux-debian-stable-evidence
    local artifact_dir="$stage_dir/artifact"
    mkdir -p "$artifact_dir"
    note "Downloading CI artifact $artifact_name from run $run_id ($repo)"
    gh run download "$run_id" --repo "$repo" -n "$artifact_name" -D "$artifact_dir"

    local parents_file=''
    if [[ -n $commit && -f $artifact_dir/summary.json ]]; then
      local built_commit
      built_commit=$("$PYTHON" -c 'import json,sys; print(json.load(open(sys.argv[1]))["commit"])' "$artifact_dir/summary.json")
      if [[ $built_commit != "$commit" ]]; then
        parents_file="$stage_dir/built-commit-parents.txt"
        gh api "repos/$repo/commits/$built_commit" --jq '.parents[].sha' >"$parents_file"
      fi
    fi

    identity_path="$stage_dir/layerc-linux-build-identity.json"
    local verify_args=(
      verify-ci
      --artifact-dir "$artifact_dir"
      --package-mode "$mode"
      --run-id "$run_id"
      --artifact-name "$artifact_name"
      --out-identity "$identity_path"
      --print-field package
    )
    [[ -n $commit ]] && verify_args+=(--commit "$commit")
    [[ -n $parents_file ]] && verify_args+=(--built-commit-parents "$parents_file")

    package_path=$("$PYTHON" "$tools_dir/linux_deploy.py" "${verify_args[@]}")
    note "Verified CI artifact package: $package_path"
    note "Build identity written to: $identity_path"
  fi

  if [[ $download_only == 1 ]]; then
    note "Download-only complete. Stage: $stage_dir"
    return 0
  fi

  if [[ $mode == flatpak ]]; then
    install_flatpak_bundle "$package_path" "$install_runtime" "$stage_dir"
  else
    install_deb_package "$package_path" "$install_deb" "$stage_dir"
  fi

  if [[ -n $smoke_mode ]]; then
    run_smoke "$mode" "$smoke_mode" /usr/bin
  fi

  note "Ready for testing! Stage artifacts saved in: $stage_dir"
  if [[ -n $identity_path ]]; then
    printf '  Build identity: %s\n' "$identity_path"
  fi
  if [[ $mode == flatpak ]]; then
    printf '  Wayland evidence: LAYERC_BUILD_IDENTITY=%q bash tools/run-linux-wayland-evidence.sh kde flatpak\n' "${identity_path:-}"
    printf '  X11 evidence:     bash tools/run-linux-v26-evidence.sh kde flatpak -\n'
  else
    printf '  Wayland evidence: LAYERC_BIN_DIR=/usr/bin LAYERC_BUILD_IDENTITY=%q bash tools/run-linux-wayland-evidence.sh kde native\n' "${identity_path:-}"
    printf '  X11 evidence:     LAYERC_BUILD_DIR=/usr/bin bash tools/run-linux-v26-evidence.sh kde native -\n'
  fi
}

cmd_smoke() {
  local mode=flatpak session=headless bin_dir=/usr/bin
  while [[ $# -gt 0 ]]; do
    case "$1" in
      --mode) mode=${2:?}; shift 2 ;;
      --session) session=${2:?}; shift 2 ;;
      --bin-dir) bin_dir=${2:?}; shift 2 ;;
      -h | --help) usage; exit 0 ;;
      *) fail "Unknown option: $1" ;;
    esac
  done
  run_smoke "$mode" "$session" "$bin_dir"
}

cmd_uninstall() {
  local mode=flatpak
  while [[ $# -gt 0 ]]; do
    case "$1" in
      --mode) mode=${2:?}; shift 2 ;;
      -h | --help) usage; exit 0 ;;
      *) fail "Unknown option: $1" ;;
    esac
  done
  case "$mode" in
    flatpak)
      command -v flatpak >/dev/null 2>&1 || fail 'flatpak is required.'
      note "Removing user Flatpak $APP_ID"
      flatpak uninstall --user -y "$APP_ID"
      ;;
    deb)
      command -v sudo >/dev/null 2>&1 || fail 'sudo is required.'
      note "Removing Debian package layerc"
      sudo apt-get remove -y layerc
      ;;
    *) fail "--mode must be flatpak or deb." ;;
  esac
}

if [[ $# -eq 0 ]]; then
  usage >&2
  exit 64
fi

subcommand=$1
case "$subcommand" in
  deploy) shift; cmd_deploy "$@" ;;
  smoke) shift; cmd_smoke "$@" ;;
  uninstall) shift; cmd_uninstall "$@" ;;
  -h | --help) usage; exit 0 ;;
  *) fail "Unknown command: $subcommand (expected deploy, smoke, or uninstall)" ;;
esac
