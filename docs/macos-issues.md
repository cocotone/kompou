# Open issues of the macOS targets

A work list for `--target pkg` and `--target dmg`, as of 2026-12-17 at `542fae3` (branch `build/experimental-macos`).
It is what is left between [experimental](macos.md) and stable. Delete an entry when it is done, and this file when it is
empty: what stays a limitation belongs in [macos.md](macos.md).

Each entry says how it is known:

- **measured**: seen in a run, on macOS 26.6.2 (arm64) unless the entry says otherwise;
- **read**: follows from the code, not run;
- **not checked**: nobody has looked yet. It may turn out to be no problem.

"Idea" is a starting point, not a decision.

## Order

1. Check 5, 6 and 9 in a VM, and Intel (5) on a runner of GitHub.
2. Fix 3, then 16.
3. 17 and 19.
4. Check 8, from `main`.

The targets can be called stable after 2 and 4. 18 stays a limitation.

Decided:

| Issue | Decision |
| ----- | -------- |
| 3 | An upgrade removes a feature that the user deselects |
| 16 | A downgrade is blocked by default |

## Summary

| # | Issue | Kind | Known |
| - | ----- | ---- | ----- |
| [3](#3-a-feature-deselected-in-an-upgrade-stays) | A feature deselected in an upgrade stays | fault | measured |
| [5](#5-older-macos-and-intel) | Older macOS and Intel | unverified | not checked |
| [6](#6-installerapp-with-the-home-folder) | Installer.app with the home folder | unverified | not checked |
| [8](#8-developer-id-and-notarization-of-a-bundle-with-links) | Developer ID and notarization of a bundle with links | unverified | not checked |
| [9](#9-deployment-as-root-mdm) | Deployment as root (MDM) | unverified | not checked |
| [16](#16-downgrades-are-not-blocked) | Downgrades are not blocked | missing | measured, documented |
| [17](#17-uninstallers-for-the-dmg-and-for-peruserormachine) | Uninstallers for the `.dmg` and for `perUserOrMachine` | missing | documented |
| [18](#18-a-framework-outside-a-bundle-is-not-signed-as-a-whole) | A framework outside a bundle is not signed as a whole | missing | documented |
| [19](#19-files-of-4-gib-or-more) | Files of 4 GiB or more | missing | documented |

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

## Faults

### 3. A feature deselected in an upgrade stays

**Measured.** The user clears the check box of an installed feature in an upgrade. Its files and receipt stay at the old
release, next to the other features at the new one.

**Cause.** A choice of the installer says what to install, not what to remove.

**Idea.** Document it in macos.md at least. The scripts of a package are not told the choices, but the Distribution knows them:
a hidden choice that is selected when a feature is installed and not selected could remove it with the script of
`macos.pkg.previousFeatures` (`previousScript` in `Uninstaller.cpp`, `selectedWithAll` in `Lower.h`).

**Done when** such a feature is removed, for the computer and in the home folder, and macos.md says so.

## Not verified yet

### 5. Older macOS and Intel

All installations ran on macOS 26.6.2 on arm64, in a VM. The docs give `minimumSystemVersion: "11.0"` as an example. Most
at risk is the JavaScript in the Distribution: `packageUpgradeAction`, `system.files`, `my.choice`, and `choices` while
the start state is computed. If it throws, `startSelected` falls back to the defaults of the definition and writes to
`install.log`, so an upgrade would go wrong quietly.

**To do.** Run `macos.sh` with another image: `KOMPOU_TART_IMAGE=<image of an older macOS>`. Tart needs Apple silicon, so
Intel needs a real Mac or a CI runner. Write the versions that were checked into macos.md.

### 6. Installer.app with the home folder

The command line installs into the home folder as it should. In Installer.app, only the Customize page of a package for
the whole computer was looked at. Check `perUser` and `perUserOrMachine`: the page for the destination, and whether an
upgrade shows the right check boxes after the user picks the home folder (the script runs before or after that choice,
which is not known).

### 8. Developer ID and notarization of a bundle with links

Bundles with a framework were signed ad hoc and with self-signed certificates only; `codesign --verify --deep --strict`
accepted the ad hoc ones after the installation. A build with Developer ID certificates and notarization is missing. The job
`sign` of macos-pkg.yml does it (`signed/framework.pkg` of `sign-pkgs.sh`), and only from `main`.

### 9. Deployment as root (MDM)

For `perUser` and `perUserOrMachine`, the Distribution looks for receipts below `system.env.HOME`. When root installs (an
MDM, a script), that may be root's home folder, or empty, so that features in the home folder of the user are not found
and the defaults are selected. `perMachine` packages do not use it (**read**).

## Missing

### 16. Downgrades are not blocked

**Measured** with the `installer` command: an older package replaces a newer one without a warning. Installer.app was not
looked at. `majorUpgrade` has no effect on macOS. The Distribution can refuse an installation in an `installation-check`
script. An upgrade from a release that Kompou did not build, and features at different releases, need an answer first.

### 17. Uninstallers for the `.dmg` and for `perUserOrMachine`

`--target dmg` writes no uninstaller, and `perUserOrMachine` is refused (`KOMPOU1706`, `uninstaller()` in `Check.cpp`). For
the second, the uninstaller has to know whether the product is in the home folder, on the computer, or both.

### 18. A framework outside a bundle is not signed as a whole

`MacFrameworksFolder` (`/Library/Frameworks`) is offered, but only the Mach-O files of a framework there are signed. The way
around it is in [signing.md](signing.md#macos-packages): sign it before the build and use `alreadySigned: "skip"`.
`MacStage.cpp` looks for folders with `Contents/Info.plist`; a framework has `Versions/<version>/Resources/Info.plist`.

### 19. Files of 4 GiB or more

`KOMPOU4101` in `Lower.cpp`. Sample libraries are the likely case. The sizes in the Bom and in the cpio archive both have to
be looked at.
