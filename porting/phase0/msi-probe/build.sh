#!/bin/sh
# Builds the probe against rust-msi main at $rev plus porting/common/rust/patches/msi/0001-0005. The released msi 0.11.1 rejects
# the _Validation rows that kompou and real packages write ("Guid" category, fixed on main). The patches
# fix what Phase 0 found on main:
#   0001 _Validation KeyTable lists such as "File;Registry" are rejected
#   0002 a string can enter the pool twice when a freed entry precedes it (msi.dll then misses it)
#   0003 bit 15 of the refcount (strings with bytes >= 0x80) is neither read nor written
#   0004 summary information string sizes use the UTF-8 length, not the codepage length
#   0005 drop_table leaves the strings of the dropped rows referenced (refcounts too high)
#
#   sh build.sh [extra cargo build arguments, e.g. --target x86_64-unknown-linux-musl]
#
# MSI_SRC overrides where the rust-msi checkout goes (default: target/rust-msi). Temporary.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
rev=3767cf24a40f977b8c89259c79c4ec2c21e0607d
src="${MSI_SRC:-$here/target/rust-msi}"

[ -d "$src/.git" ] || git clone -q https://github.com/mdsteele/rust-msi "$src"
git -C "$src" cat-file -e "$rev^{commit}" 2>/dev/null || git -C "$src" fetch -q origin
git -C "$src" checkout -q --force "$rev"
git -C "$src" clean -qfdx
# The patches moved to the rust backend in Phase 2 (0006 and 0007 came then); the probe uses 0001-0005.
for p in "$here"/../../common/rust/patches/msi/000[1-5]-*.patch; do git -C "$src" apply "$p"; done

# cargo is a native program on Windows: give it a mixed-style path rather than an MSYS one.
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) src=$(cygpath -m "$src") ;; esac
cargo build --release --locked --manifest-path "$here/Cargo.toml" --config "patch.crates-io.msi.path=\"$src\"" "$@"
