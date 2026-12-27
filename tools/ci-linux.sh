#!/usr/bin/env bash
# Run the complete automated Linux gate in a digest-pinned distro container.
# Options after the evidence directory go to tools/run-linux-tests.sh (for
# example --editor required --package required); --flatpak stays off here.
set -Eeuo pipefail

if [[ $# -lt 1 ]]; then
  echo "Usage: $0 <image> [evidence-directory] [run-linux-tests options...]" >&2
  exit 64
fi
image=$1
if [[ $image != *@sha256:* ]]; then
  echo "$0: the image must be digest-pinned (name@sha256:...): $image" >&2
  exit 64
fi
if [[ ${2:-} == -* ]]; then
  echo "$0: give the evidence directory before run-linux-tests options" >&2
  exit 64
fi
repo=${GITHUB_WORKSPACE:-$(git rev-parse --show-toplevel)}
evidence=${2:-$repo/out/linux-ci/$(date -u +%Y%m%dT%H%M%SZ)}
shift $(($# < 2 ? $# : 2))
for option in "$@"; do
  case $option in
    --flatpak|--flatpak=*|--flatpak-only)
      echo "$0: the container gate runs with --flatpak off; $option is not accepted" >&2
      exit 64 ;;
  esac
done
mkdir -p "$evidence"
evidence=$(cd "$evidence" && pwd)

# LAYERC_CCACHE_DIR keeps compiler results between runs. ci.yml sets it;
# release.yml does not, so release packages never use cached objects.
cache=()
if [[ -n ${LAYERC_CCACHE_DIR:-} ]]; then
  mkdir -p "$LAYERC_CCACHE_DIR"
  cache=(-v "$(cd "$LAYERC_CCACHE_DIR" && pwd):/ccache" -e CCACHE_DIR=/ccache
    -e CCACHE_MAXSIZE=500M -e CMAKE_C_COMPILER_LAUNCHER=ccache
    -e CMAKE_CXX_COMPILER_LAUNCHER=ccache)
fi

# The image digest is the reproducibility pin. Package versions are recorded in
# the evidence bundle so distro updates remain visible without stale apt pins.
# The container is the disposable root the package stage installs into; only
# this launcher declares it so (LAYERC_DISPOSABLE_ROOT).
docker run --rm \
  -e HOST_UID="$(id -u)" -e HOST_GID="$(id -g)" -e LAYERC_DISPOSABLE_ROOT=1 \
  -v "$repo:/work:ro" -v "$evidence:/evidence" "${cache[@]}" \
  "$image" \
  bash -Eeuo pipefail -c '
    cleanup() {
      chown -R "$HOST_UID:$HOST_GID" /evidence 2>/dev/null || true
      if [[ -n ${CCACHE_DIR:-} ]]; then
        ccache --show-stats || true
        chown -R "$HOST_UID:$HOST_GID" "$CCACHE_DIR" 2>/dev/null || true
      fi
    }
    trap cleanup EXIT
    bash /work/tools/linux-gate-in-root.sh /work /tmp/build-linux /evidence \
      --flatpak off "$@"
  ' _ "$@"
