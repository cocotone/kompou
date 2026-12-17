# Open issues of the macOS targets

A work list for `--target pkg` and `--target dmg`, as of 2026-12-17 (branch `build/experimental-macos`).
It is what is left between [experimental](macos.md) and stable. Delete an entry when it is done, and this file when it is
empty: what stays a limitation belongs in [macos.md](macos.md).

Each entry says how it is known:

- **measured**: seen in a run, on macOS 26.6.2 (arm64) unless the entry says otherwise;
- **read**: follows from the code, not run;
- **not checked**: nobody has looked yet. It may turn out to be no problem.

"Idea" is a starting point, not a decision.

## Order

1. Run macos-pkg.yml (5).
2. Check 8, from `main`.

The targets can be called stable after 1 and 2. 18 stays a limitation.

## Summary

| # | Issue | Kind | Known |
| - | ----- | ---- | ----- |
| [5](#5-macos-15-and-intel) | macOS 15 and Intel | unverified | not checked |
| [8](#8-developer-id-and-notarization-of-a-bundle-with-links) | Developer ID and notarization of a bundle with links | unverified | not checked |
| [18](#18-a-framework-outside-a-bundle-is-not-signed-as-a-whole) | A framework outside a bundle is not signed as a whole | missing | documented |

## Working on these

**Tests on a Mac.** `install-check.sh`, `uninstall-check.sh`, `signature-check.sh` and `macos-steps.sh` install into
`/Library` with `sudo`. Do not run them on a Mac that is in use: run them in a Tart VM that is deleted afterwards.
`tests/macos/local/run.sh` does that for the whole workflow (Docker and Tart); with Docker on another machine, run
`linux.sh` there and `macos.sh` on the Mac ([macos.md](macos.md#how-the-packages-are-checked)). Builds and `ctest` are
safe anywhere:

```console
cmake --preset macos-rust -S porting/macos/rust -DKOMPOU_EXPERIMENTAL_MACOS=ON
cmake --build build/macos-rust --parallel
ctest --test-dir build/macos-rust --output-on-failure
```

**Where things are.**

| | |
| - | - |
| definition to packages, choices and payloads | `src/pkg/Lower.cpp` |
| Distribution and its JavaScript | `src/pkg/Distribution.cpp` |
| errors and warnings before that | `src/pkg/Check.cpp` |
| the uninstaller, the removal of features of earlier releases, and their shell script | `src/pkg/Uninstaller.cpp` |
| reading the `macos` section; its types | `src/ir/FromJson.cpp`, `src/ir/Model.h`; `types/msi.d.ts` |
| signing | `src/sign/Signer.cpp`, `src/sign/MacStage.cpp` |
| packages for the checks; the checks | `tests/macos/ci/build-pkgs.sh`; `tests/macos/ci/*-check.sh` |

**Traps.**

- `src/frontend/Frontend.cpp` has a counterpart in `porting/common/src/frontend/`. After a change of a root file that
  `porting/` replaces, update its hash in `porting/common/cmake/RootSources.cmake`, or `porting.check-root` fails.
- The installer makes JavaScript names of choice ids. `.`, `-` and `_` are the same there, and most other characters
  (`:` for one) break the script; `$` works.
- `packageUpgradeAction` knows the receipts of the computer only. For the home folder the script looks for the `.bom`.
- `pkgutil --files` ends with 0 when it cannot read a receipt, and `--only-files` leaves out some names that are not ASCII.
- A package without a payload leaves no receipt.
- The installer writes the receipts after all scripts: a `postinstall` sees those of the release before.
- When a file is replaced by one whose name differs only in case, the disk keeps the old name. Compare files on a Mac by
  inode, not by name (`drop_kept` in `Uninstaller.cpp`).
- The same definition must give the same bytes on Windows, macOS and Linux (`SOURCE_DATE_EPOCH`).

## Not verified yet

### 5. macOS 15 and Intel

The checks passed in VMs with macOS 26.6 and 13.7 on arm64. The job `macos` of macos-pkg.yml runs them on `macos-15` and on
`macos-15-intel` too, which has not happened yet. GitHub has runners with Intel processors until the fall of 2027.

macOS 11 and 12 cannot be checked this way: there are no runners, and Tart cannot read the images of macOS 12 any more ("disk
chunks must start with a disk.v2 base"). `minimumSystemVersion: "11.0"` in the docs and tests is an example, not a version that was
checked.

### 8. Developer ID and notarization of a bundle with links

Bundles with a framework were signed ad hoc and with self-signed certificates only; `codesign --verify --deep --strict`
accepted the ad hoc ones after the installation. A build with Developer ID certificates and notarization is missing. The job
`sign` of macos-pkg.yml does it (`signed/framework.pkg` of `sign-pkgs.sh`), and only from `main`.

## Missing

### 18. A framework outside a bundle is not signed as a whole

`MacFrameworksFolder` (`/Library/Frameworks`) is offered, but only the Mach-O files of a framework there are signed. The way
around it is in [signing.md](signing.md#macos-packages): sign it before the build and use `alreadySigned: "skip"`.
`MacStage.cpp` looks for folders with `Contents/Info.plist`; a framework has `Versions/<version>/Resources/Info.plist`.
