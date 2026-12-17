#!/bin/sh
# The steps of the linux job of .github/workflows/macos-pkg.yml, run in the container of linux.sh: copies
# the checkout (/src, read-only) to /work/kompou (a volume, so that builds and node_modules stay between
# runs), builds kompou of porting/ (linux-rust), the packages (build-pkgs.sh) and the signed packages
# (sign-pkgs.sh: with the Developer ID secrets when they are in the environment, else self-signed), then
# reads them: kompou-pkg-reader and the lsbom of stuckliste (check-boms.sh), 7-Zip and fsck.hfsplus
# (check-dmgs.sh). Writes pkgs/, signed/ and listings/ to /out, owned by HOST_UID:HOST_GID.
set -eu
src=/src
work=/work/kompou
out=/out
trap 'chown -R "${HOST_UID:-0}:${HOST_GID:-0}" "$out" 2> /dev/null || true' EXIT

echo "== copy the checkout"
mkdir -p "$work"
rsync -a --delete --exclude /.git/ --exclude /build/ --exclude /node_modules/ --exclude /.tmp/ "$src/" "$work/"
cd "$work"

echo "== npm ci"
npm ci --no-audit --no-fund

echo "== build kompou"
cmake --preset linux-rust -S porting/linux/rust -DKOMPOU_PORTING_STRICT=ON -DKOMPOU_EXPERIMENTAL_MACOS=ON
cmake --build build/linux-rust --parallel --target kompou

rm -rf "$out/pkgs" "$out/signed" "$out/listings"
echo "== build the packages"
sh tests/macos/ci/build-pkgs.sh build/linux-rust/kompou "$out/pkgs"

echo "== build the signed packages"
sh tests/macos/ci/sign-pkgs.sh build/linux-rust/kompou "$(command -v rcodesign)" "$out/signed"

echo "== read the packages and compare their Boms with their Payloads"
cargo build --release --locked --manifest-path tests/macos/pkg-reader/Cargo.toml --target-dir build/pkg-reader
for p in keys plugin per-user features-1.1 previous-1.1 framework-1.0; do
  build/pkg-reader/release/kompou-pkg-reader "$out/pkgs/$p.pkg" "$out/listings/$p"
  sh tests/macos/ci/check-boms.sh /opt/stuckliste/bin/lsbom "$out/pkgs/$p.pkg" "$out/listings/$p"
done
build/pkg-reader/release/kompou-pkg-reader "$out/signed/signed/plugin.pkg" "$out/listings/signed-plugin"
sh tests/macos/ci/check-boms.sh /opt/stuckliste/bin/lsbom "$out/signed/signed/plugin.pkg" "$out/listings/signed-plugin"

echo "== read the disk images"
sh tests/macos/ci/check-dmgs.sh "$out/pkgs"
echo "ok: the linux steps"
