#!/bin/sh
# The linux job of .github/workflows/macos-pkg.yml in Docker, without GitHub Actions: builds the image of
# tests/macos/local/Dockerfile and runs linux-steps.sh in it on this checkout (mounted read-only).
#
#   tests/macos/local/linux.sh [<out folder>]     (default: build/macos-local)
#
# Writes <out>/linux/pkgs, signed and listings, which macos.sh takes, and <out>/linux/linux.log. The builds
# stay in the volume kompou-macos-local-work between runs (docker volume rm kompou-macos-local-work to
# start over). DOCKER names the command (default: docker; podman works too). The Developer ID secrets of
# sign-pkgs.sh (KOMPOU_MACOS_CERTIFICATE ...) are passed on when they are set.
set -eu
repo=$(cd "$(dirname "$0")/../../.." && pwd)
out=${1:-$repo/build/macos-local}
mkdir -p "$out/linux"
out=$(cd "$out" && pwd)
docker=${DOCKER:-docker}
channel=$(sed -n 's/^channel *= *"\(.*\)"/\1/p' "$repo/porting/common/rust/rust-toolchain.toml")
image="kompou-macos-local:rust-$channel"

"$docker" build --build-arg RUST_CHANNEL="$channel" -t "$image" "$repo/tests/macos/local"

log="$out/linux/linux.log"
status_file=$(mktemp)
trap 'rm -f "$status_file"' EXIT
{
  if "$docker" run --rm \
      -v "$repo:/src:ro" \
      -v kompou-macos-local-work:/work \
      -v "$out/linux:/out" \
      -e HOST_UID="$(id -u)" -e HOST_GID="$(id -g)" \
      -e KOMPOU_MACOS_CERTIFICATE -e KOMPOU_MACOS_CERTIFICATE_PASSWORD \
      -e KOMPOU_MACOS_INSTALLER_CERTIFICATE -e KOMPOU_MACOS_INSTALLER_CERTIFICATE_PASSWORD \
      -e KOMPOU_NOTARY_KEY -e KOMPOU_NOTARY_KEY_ID -e KOMPOU_NOTARY_ISSUER \
      "$image" sh /src/tests/macos/local/linux-steps.sh; then
    echo 0 > "$status_file"
  else
    echo $? > "$status_file"
  fi
} 2>&1 | tee "$log"
status=$(cat "$status_file")
[ "$status" = 0 ] || echo "error: the linux steps failed ($status): $log" >&2
exit "$status"
