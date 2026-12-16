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

1. Run the CI workflows (7). The last two commits have not been built on Windows or in CI.
2. Fix 1 and 2 together, then 4 and 21 together. 1 and 2 come first: they hit every product that changes its features
   after a release, and packages that are already on users' Macs cannot be changed.
3. Check an older macOS, and Intel if a machine is available (5), before calling the targets stable.
4. The rest, in any order.

Decisions for the maintainer, before any code:

| Issue | Question |
| ----- | -------- |
| 1, 2 | Where a definition names the features of earlier releases, and how it says that one was renamed |
| 3 | Remove a feature that the user deselects in an upgrade, or only document that it stays |
| 16 | Block a downgrade, warn, or leave it as it is |

## Summary

| # | Issue | Kind | Known |
| - | ----- | ---- | ----- |
| [1](#1-an-upgrade-leaves-the-files-of-a-removed-feature) | An upgrade leaves the files of a removed feature | fault | measured |
| [2](#2-a-renamed-feature-stays-at-the-old-release) | A renamed feature stays at the old release | fault | measured |
| [3](#3-a-feature-deselected-in-an-upgrade-stays) | A feature deselected in an upgrade stays | fault | measured |
| [4](#4-false-kompou1711-for-names-that-macos-takes-as-equal) | False `KOMPOU1711` for names that macOS takes as equal | fault | measured |
| [21](#21-two-files-whose-names-differ-only-in-case-are-not-reported) | Two files whose names differ only in case are not reported | fault | measured (build only) |
| [5](#5-older-macos-and-intel) | Older macOS and Intel | unverified | not checked |
| [6](#6-installerapp-with-the-home-folder) | Installer.app with the home folder | unverified | not checked |
| [7](#7-ci-of-the-last-two-commits) | CI of the last two commits | unverified | not checked |
| [8](#8-developer-id-and-notarization-of-a-bundle-with-links) | Developer ID and notarization of a bundle with links | unverified | not checked |
| [9](#9-deployment-as-root-mdm) | Deployment as root (MDM) | unverified | not checked |
| [10](#10-no-automated-test-of-the-apple-signer-with-a-framework) | No automated test of the `apple` signer with a framework | test gap | read |
| [11](#11-the-signing-tests-run-on-windows-only) | The signing tests run on Windows only | test gap | read |
| [12](#12-no-hardened-runtime-on-nested-code-without-notarization) | No hardened runtime on nested code without `notarization` | surprise | measured |
| [13](#13-links-that-git-turned-into-text-files) | Links that Git turned into text files | surprise | read, documented |
| [14](#14-a-framework-copied-without-its-links) | A framework copied without its links | surprise | read, documented |
| [15](#15-importdirectory-drops-empty-folders) | `importDirectory()` drops empty folders | surprise | read |
| [16](#16-downgrades-are-not-blocked) | Downgrades are not blocked | missing | measured, documented |
| [17](#17-uninstallers-for-the-dmg-and-for-peruserormachine) | Uninstallers for the `.dmg` and for `perUserOrMachine` | missing | documented |
| [18](#18-a-framework-outside-a-bundle-is-not-signed-as-a-whole) | A framework outside a bundle is not signed as a whole | missing | documented |
| [19](#19-files-of-4-gib-or-more) | Files of 4 GiB or more | missing | documented |
| [20](#20-files-shared-with-a-product-whose-receipt-has-no-bom) | Files shared with a product whose receipt has no `.bom` | missing | measured |

## Working on these

**Tests on a Mac.** `install-check.sh`, `uninstall-check.sh`, `signature-check.sh` and `macos-steps.sh` install into
`/Library` with `sudo`. Do not run them on a Mac that is in use: run them in a Tart VM that is deleted afterwards.
`tests/macos/local/run.sh` does that for the whole workflow (Docker and Tart); with Docker on another machine, run
`linux.sh` there and `macos.sh` on the Mac ([macos.md](macos.md#how-the-packages-are-checked)). Builds and `ctest` are
safe anywhere:

```console
cmake --preset macos-rust -S porting/macos/rust -DKOMPOU_EXPERIMENTAL_MACOS=ON
cmake --build build/macos-rust --parallel
ctest --test-dir build/macos-rust --output-on-failure        # 31 of 31 passed at 542fae3
```

**Where things are.**

| | |
| - | - |
| definition to packages, choices and payloads | `src/pkg/Lower.cpp` |
| Distribution and its JavaScript | `src/pkg/Distribution.cpp` |
| errors and warnings before that | `src/pkg/Check.cpp` |
| the uninstaller and its shell script | `src/pkg/Uninstaller.cpp` |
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
- The same definition must give the same bytes on Windows, macOS and Linux (`SOURCE_DATE_EPOCH`).

## Faults

### 1. An upgrade leaves the files of a removed feature

**Measured.** Release 1 has the features `Main` and `Old`, release 2 only `Main`. After 2 over 1, `old.txt` has its content
of release 1, and the receipt of `<identifier>.old` is still there at 1.0.0. There is no message, and macos.md does not
say it: it only tells authors to list the old id in `uninstaller.previousFeatures`, which the uninstaller reads and an
upgrade does not.

**Cause.** A feature is a component package of its own. macOS removes files that are gone from a new version of the same
package; it knows nothing about a package that is no longer in the product.

**Idea.** When the definition names features of earlier releases, delete their files and forget their receipts in a script
after the installation. `kScript` in `Uninstaller.cpp` has most of it: reading receipts, files shared with other
packages, the folders of macOS, launchd jobs. To watch:

- A file can move from the removed feature to one of this release. Deleting after the files are installed, and keeping
  every path in a current receipt of the product, covers it. (A file that moves between two features that are both
  installed is right today: measured.)
- `previousFeatures` is below `uninstaller`. It is needed with `uninstaller: false` and for a `.dmg` too.
- In the home folder the script runs as the user and needs `pkgutil --volume`.
- The script of the product (`postinstall`) must see the final state: decide which runs first.

**Done when** install-check.sh installs two releases, the second without a feature, for the whole computer and the home
folder; the files and the receipt are gone; files of the user, of other products and moved files stay; the fault shows
with the packages of `542fae3`; and macos.md describes it.

<details>
<summary>A definition that reproduces 1, 2 and 3</summary>

Build it with `V=1` and `V=2` for each `K`, install 1 and then 2 in a VM, and look at the folder and at
`pkgutil --pkgs | grep com.example.mv`. For 3, use `K=plain` and deselect `com.example.mvplain.old` with
`-applyChoiceChangesXML` in the second installation (install-check.sh has examples of that file).

```js
// p.js, with one.txt ("one") and two.txt ("two") next to it:
//   V=1 K=removed kompou build p.js --target pkg -o removed-1.pkg
const { defineProduct, env } = require("kompou");
const v = env("V"), k = env("K"), two = v === "2";
const F = (feature, names) => ({
  directory: "D", feature,
  files: names.map((name, i) => ({ source: two ? "two.txt" : "one.txt", name, keyPath: i === 0 })),
});
let features = { Main: { title: "Main" }, Old: { title: "Old" } };
let components = { Main: F("Main", ["main.txt"]), Old: F("Old", ["old.txt"]) };
if (k === "moved") components.Old = F("Old", ["old.txt", "moved.txt"]);
if (two && k === "removed") { delete features.Old; delete components.Old; }
if (two && (k === "renamed" || k === "renamedreq")) {
  features = { Main: features.Main, New: { title: "New", ...(k === "renamedreq" ? { allowAbsent: false } : {}) } };
  components = { Main: components.Main, New: F("New", ["old.txt"]) };
}
if (two && k === "moved") { components.Main = F("Main", ["main.txt", "moved.txt"]); components.Old = F("Old", ["old.txt"]); }
module.exports = defineProduct({
  product: { name: "Mv" + k, manufacturer: "Kompou tests", version: v + ".0.0", upgradeCode: "{0E0C4B6B-92C5-4F8B-8D0D-6A40E5C8B7AA}" },
  directories: { D: { parent: "MacApplicationSupportFolder", name: "Kompou Mv " + k } },
  features, components,
  macos: { pkg: { identifier: "com.example.mv" + k } },
});
```

| `K` | After 2 over 1 |
| --- | -------------- |
| `removed` | `old.txt` of 1, receipt `old` 1.0.0 |
| `renamed` | `old.txt` of 1, receipt `old` 1.0.0, `New` not installed |
| `renamedreq` | `old.txt` of 2, receipts `new` 2.0.0 and `old` 1.0.0 |
| `moved` | right: every file of 2 |
| `plain`, `Old` deselected | `old.txt` of 1, receipt `old` 1.0.0 |

</details>

### 2. A renamed feature stays at the old release

**Measured.** `Old` is called `New` in release 2, with the same file. An upgrade does not select `New`, because new features
are not selected in an upgrade (since `84e3af7`, documented). The user keeps the file of release 1, next to a `Main` of
release 2. With `allowAbsent: false` the file is updated, but the receipt of `old` stays at 1.0.0 and lists the same file.

**Cause.** `startSelected` in `Distribution.cpp` looks only for the receipts of the packages of this release.

**Idea.** Let a feature name its former ids, and count it as installed when one of their receipts is there. The receipt is
then removed as in 1. `previousFeatures` is a flat list of strings and does not say what replaced what, so it is not enough.
**Do not fix 1 without this case**: removing the files of `old` while `New` is not selected would take the feature away from
the user. A feature that was split into several needs the same.

**Done when** the upgrade selects the renamed feature if the old one was installed, and does not if it was not; only the new
receipt is left; both domains are in install-check.sh.

### 3. A feature deselected in an upgrade stays

**Measured.** The user clears the check box of an installed feature in an upgrade. Its files and receipt stay at the old
release, next to the other features at the new one.

**Cause.** A choice of the installer says what to install, not what to remove.

**Idea.** Document it in macos.md at least. Removing it needs a script that knows which features were deselected, and the
scripts of a package are not told the choices.

**Done when** the decision is made, and macos.md says what happens.

### 4. False `KOMPOU1711` for names that macOS takes as equal

**Measured**, two builds on this disk (APFS, the default without case sensitivity). In both, the link works on the disk and
the build stops with "is not in the package of its feature":

- the file is named with `e` and U+0301, the target of the link is written with U+00E9 (`é`);
- the file is `T/Name.txt`, the link points to `T/name.txt`.

It stops the build; it never makes a wrong package. Japanese names with dakuten are affected like accents.

**Cause.** `PayloadBuilder::resolve` in `Lower.cpp` compares the bytes of the names.

**Idea.** For accents, compare in one normalization form. `src/dmg/` has Unicode tables for HFS+
(`HfsUnicodeTable.inc`) that may serve, and they work on every system. For case, an error with a better text is the
safer answer: such a link is broken on a case-sensitive volume. Keep the target in the package as it is written.

**Done when** the unit tests next to `tests/unit_tests.cpp:1465` have both cases, and the build gives the same result on
Windows and Linux.

### 21. Two files whose names differ only in case are not reported

**Measured, the build only.** Two components install `A.txt` and `a.txt` into one folder. The build succeeds with 2 files and
no message. On a volume without case sensitivity these are one file, so one would replace the other. That is **not
checked** on a Mac.

**Cause.** `PayloadBuilder::file` finds duplicates (`KOMPOU4102`) by the bytes of the path. Names that differ only in
their Unicode normalization should behave the same (**read**).

**Idea.** One key for paths, used here and in 4. Check across the features of a product too: two packages can have the files.

**Done when** such a definition is an error or a warning, with a unit test.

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

### 7. CI of the last two commits

`84e3af7` and `542fae3` were not built on Windows, nor by any workflow. In the CI run before them, the Mac jobs
(`macos` of macos-pkg.yml, `macos / gnome` of porting.yml) were cancelled because no runner was free. The
maintainer starts macos-pkg.yml and porting.yml by hand on `build/experimental-macos`. Look at:

- Windows: the build and the unit tests; `ln -s` in `tests/macos/ci/framework-bundle.sh`, which needs
  `MSYS=winsymlinks:nativestrict` to work on the runner; `framework-*.pkg` with the same bytes as on Linux.
- porting.yml on Linux: `macos.uninstall-script` and `init.practice-macos` run, now that bsdtar is installed (`7be6cbf`).
- The Mac jobs finish.

### 8. Developer ID and notarization of a bundle with links

Bundles with a framework were signed ad hoc only, with rcodesign and with Apple's codesign;
`codesign --verify --deep --strict` accepted them after the installation. A build with Developer ID certificates and
notarization is missing. The job `sign` of macos-pkg.yml does it, and only from `main`.

### 9. Deployment as root (MDM)

For `perUser` and `perUserOrMachine`, the Distribution looks for receipts below `system.env.HOME`. When root installs (an
MDM, a script), that may be root's home folder, or empty, so that features in the home folder of the user are not found
and the defaults are selected. `perMachine` packages do not use it (**read**).

## Test gaps

### 10. No automated test of the `apple` signer with a framework

`insideOut` in `Signer.cpp` finds the version folder of a framework as a bundle since `542fae3`. It was checked once by
hand. A test needs a Mac with `codesign`; ad hoc needs no certificate, so a job on macOS can run it.

### 11. The signing tests run on Windows only

`sign.unit` and the `sign.pkg-*` and `sign.dmg-*` tests are in `tests/CMakeLists.txt`, and `porting/common/tests/CMakeLists.txt`
does not add them. macOS and Linux are where most of this code is used. Built by hand on a Mac, all of `sign.unit` passed
but `pe_detection`, which needs a file of Windows.

## Surprises

### 12. No hardened runtime on nested code without `notarization`

**Measured.** rcodesign without `notarization` in signing.json: the bundle gets the hardened runtime, the framework in it
only `flags=0x2(adhoc)`. [signing.md](signing.md#macos-packages) says that the code gets it. With `notarization`,
`--for-notarization` sets it on nested code too, so a notarized release should be right. The `apple` signer sets it on every file.

**Idea.** `Signer.cpp:586`: give `--code-signature-flags` for each nested path as well (see whether 0.29.0 takes a path with
it), or correct signing.md.

### 13. Links that Git turned into text files

Without `core.symlinks`, Git on Windows writes a link as a small text file. Kompou notices only `Versions/Current` of a
framework; another link, such as `libfoo.dylib` to `libfoo.1.dylib`, goes into the package as a broken file. Documented in
macos.md. **Idea:** warn when a file named `.dylib`, or one in a framework, is a short text that names a file next to it.

### 14. A framework copied without its links

When a tool replaced the links by copies, `Versions/Current` is a real folder. The package gets every file twice, and the
signature of the framework does not hold. Documented in macos.md. **Idea:** a warning when `Versions/Current` is a folder.

### 15. `importDirectory()` drops empty folders

Folders without files are left out (`src/frontend/runtime.js`, "Folders left without files"), for `.msi` too. A bundle that
needs an empty folder has to name it in `createFolders`. Three more points of the same kind, none of them in the docs (**read**):

- with `include`, a link to a folder that no pattern matches is left out without a message;
- the executable bit comes from the content (Mach-O or `#!`), not from the mode of the file on the disk;
- extended attributes are not packaged.

**Idea.** Document them in macos.md; keep the behavior of `importDirectory()` for `.msi`.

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

### 20. Files shared with a product whose receipt has no `.bom`

**Measured.** `pkgutil` does not list a package whose `.bom` is gone, so the uninstaller cannot know that the product has a file in
common, and deletes the file. A receipt with a damaged `.bom` stops the uninstaller, as it should. Rare: none of the 155
receipts on a Mac in use was like this. Left alone so far: document it, or look for a `.plist` without a `.bom`
in `/private/var/db/receipts`.
