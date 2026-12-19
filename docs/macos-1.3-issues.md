# Making the macOS targets stable in v1.3.0

A work list for `--target pkg` and `--target dmg`, as of 2026-12-17 (branch `feature/target-macos-pkg-dmg`, from v1.2.0). Until
v1.2.0 they are [experimental](compatibility.md#experimental), and no release contains them. v1.3.0 is to contain them, and to
make the promises of [compatibility.md](compatibility.md) for them.

Each session takes one or more entries. Delete an entry when it is done and move what stays useful to the page it belongs to.
Keep the numbers of the others. Delete this file before the tag ([20](#20-delete-this-file)): `docs/` is in the release packages.

Each entry says how it is known:

- **measured**: seen in a run;
- **read**: follows from the code or the workflows, not run;
- **not checked**: nobody has looked yet. It may turn out to be no problem.

A "Proposal" is not decided. [macos.md](macos.md#working-on-the-macos-targets) says where the code is, what is easy to get wrong, and
which checks must not run on a Mac that is in use.

## Order

1. Decide 1 to 5. The other entries depend on them, and after the release the answers hold until 2.0.
2. Do 6 to 9, so that every build has the targets, then 10 to 13.
3. Check 14 to 17 with those builds. 14 can change the answers to 1 and 2, so start it early.
4. Do 18 to 20 last.

## Summary

| # | Issue | Kind | Known |
| - | ----- | ---- | ----- |
| [1](#1-stable-at-once-or-first-in-a-release-as-experimental) | Stable at once, or first in a release as experimental | decision | |
| [2](#2-the-names-and-defaults-that-become-fixed) | The names and defaults that become fixed | decision | read |
| [3](#3-which-signers-are-stable) | Which signers are stable | decision | read |
| [4](#4-which-versions-of-macos-are-supported) | Which versions of macOS are supported | decision | measured |
| [5](#5-the-cmake-option) | The CMake option | decision | read |
| [6](#6-build-the-targets-everywhere) | Build the targets everywhere | build | read |
| [7](#7-release-builds-that-never-had-the-targets) | Release builds that never had the targets | build | not checked |
| [8](#8-the-release-workflows-do-not-test-the-targets) | The release workflows do not test the targets | tests | read |
| [9](#9-licenses-and-the-sbom) | Licenses and the SBOM | build | read |
| [10](#10-the-promises-and-tests-that-hold-them) | The promises, and tests that hold them | promise | read |
| [11](#11-upgrades-between-packages-of-different-kompou-versions) | Upgrades between packages of different Kompou versions | tests | not checked |
| [12](#12-the-diagnostics) | The diagnostics | promise | read |
| [13](#13-texts-of-the-programs-that-say-experimental) | Texts of the programs that say experimental | texts | read |
| [14](#14-a-real-product) | A real product | check | not checked |
| [15](#15-the-signer-apple-with-a-developer-id) | The signer `apple` with a Developer ID | check | not checked |
| [16](#16-notarized-packages-on-older-macos-and-on-intel) | Notarized packages on older macOS and on Intel | check | not checked |
| [17](#17-the-workflows-on-the-code-of-v120) | The workflows on the code of v1.2.0 | check | not checked |
| [18](#18-kompou-gui) | kompou-gui | texts | read |
| [19](#19-the-documentation) | The documentation | docs | read |
| [20](#20-delete-this-file) | Delete this file | docs | |

## Decisions

### 1. Stable at once, or first in a release as experimental

"In the releases" and "stable" are two steps. No release has had the targets, so only people who build Kompou from source can have
tried them, and a name that is stable cannot change before 2.0. The release workflows take only tags `v<major>.<minor>.<patch>`, so
there is no beta release.

- A: v1.3.0 has the targets, stable.
- B: v1.3.0 has them as experimental, and a later minor version makes them stable.

Proposal: A when [14](#14-a-real-product) went well, else B. With B, 6 to 9 and most of 19 stay the same, and 10 and 12 wait.

### 2. The names and defaults that become fixed

Go through these once as a whole, before they are fixed:

- `macos.pkg`, `macos.dmg`, `MacFolder` and the values of `target()` in [types/msi.d.ts](../types/msi.d.ts);
- `--target pkg`, `--target dmg`, `kompou stage --target pkg` and `kompou sign --stage pkg`;
- the macOS keys of signing.json ([types/signing.schema.json](../types/signing.schema.json));
- what others can depend on in the packages: the ids of the packages (`<identifier>.<feature id in lowercase>`), the ids of the
  choices (for `installer -applyChoiceChangesXML`), and the file name `Uninstall <name>.pkg`, next to a `.pkg` and in a `.dmg`.

Questions that came up already:

- `uninstaller: true` is accepted in a `.json` definition (`src/ir/FromJson.cpp`), but the type is `false | MacUninstallerSpec`. Allow
  it in the type or refuse it in the reader.
- The choice of a feature with files and features below it is `<package id>$files`, and the generated choices are `leftout$1`,
  `previous$2` and so on. Proposal: document the ids of the features' choices, and say that the generated ones may change.
- The defaults that an upgrade follows: an older package is refused, a feature that the user clears is removed, and the uninstaller is
  written. Changing one later changes what a package does.

### 3. Which signers are stable

| Signer | What was run |
| ------ | ------------ |
| `rcodesign` | signing with Developer ID certificates and notarization, checked on a Mac (macos-pkg.yml, 2026-12-17) |
| `apple` | `codesign` ad hoc on a Mac (`sign.pkg-apple`). For `productsign`, `notarytool` and `stapler` only the command lines are tested |
| `quill` | nothing: only the command lines are tested |

Proposal: `rcodesign` is stable. `apple` is stable after [15](#15-the-signer-apple-with-a-developer-id). `quill` stays experimental, because
it signs neither bundles nor packages and nobody has run it.

### 4. Which versions of macOS are supported

The checks passed on macOS 26.6 and 13.7 (arm64, in VMs), and on macOS 15 (arm64 and Intel) and the newest macOS of GitHub. The
pages of Installer were looked at on 26.6 only. macOS 11, 12 and 14 were not checked.

Proposal: say that packages are checked on macOS 13 and later, and do not promise older ones. Then change
`minimumSystemVersion: "11.0"` in [examples/audio-plugin](../examples/audio-plugin/installer.ts), macos.md and definition.md. Kompou does
not refuse a lower version: the product may support it. Check 14 in a Tart VM, or leave it out of the statement.

### 5. The CMake option

`KOMPOU_EXPERIMENTAL_MACOS` is `OFF` by default, and its name is wrong once the targets are stable.

Proposal: `KOMPOU_MACOS_TARGETS`, `ON` by default. Keep a build without the targets possible: it has no miniz and no Unicode data, and
`KOMPOU0005` and `macos.not-built-*` stay for it. Then one CI build has to have it `OFF`, as today's `ci.yml`. Stop with an error when the old
name is set, so that a script which turns the targets off is not ignored. The alternative is to remove the option, with `KOMPOU0005`
listed as retired.

## Builds and releases

### 6. Build the targets everywhere

- the option: `CMakeLists.txt`, `porting/common/cmake/Porting.cmake`; the names in `src/CMakeLists.txt`, `cmake/Dependencies.cmake`,
  `porting/common/cmake/` (`RootSources.cmake` and `CheckRoot.cmake` have a class `EXPERIMENTAL`), `#if` in `src/` and `tests/`;
- the presets `*-all-hosts` in `CMakePresets.json`, which set it `OFF`;
- `release.no-experimental-macos` (`tests/ReleasePresets.cmake`, in both test lists) checks that it is off in releases: turn it around, so
  that no release goes out without the targets;
- `-DKOMPOU_EXPERIMENTAL_MACOS=ON` in macos-pkg.yml, porting.yml and `tests/macos/local/linux-steps.sh`; the comments in ci.yml.

Find the rest with `git grep -i "experimental.macos"`.

### 7. Release builds that never had the targets

macos-pkg.yml builds x64 for Windows, and porting.yml the universal macOS build and Linux with glibc (x64 and arm64). These are in the
releases, and no workflow has built them with the targets:

- Windows x86 and ARM64. The x86 one is a 32-bit process: check large files and many entries there too.
- The static Linux builds with musl, x64 and arm64 (`porting/linux/common/build-static.sh` in Alpine). The script passes CMake options on.

Each has to write the same bytes as the others. `tests/macos/ci/build-pkgs.sh` takes a kompou and makes the packages to compare.

### 8. The release workflows do not test the targets

With the option on, the release workflows run the `macos.*` and `sign.pkg-*` tests. Tests that need a program are left out or check less
when it is missing, without a failure:

- `bsdtar`: not installed by release-linux.yml or by `build-static.sh` in Alpine. Windows and macOS have it.
- `rcodesign` (`sign.pkg-e2e`): macos-pkg.yml downloads it, the release workflows and ci.yml do not.
- `tests/smoke/build-all.ps1`, the only test of the ARM64 `kompou.exe`, builds no macOS package.
- `check-static.sh` builds only an `.msi` with the packaged program.

Proposal: install `bsdtar` where it is missing, build one `.pkg` and one `.dmg` in `build-all.ps1` and `check-static.sh`, and leave signing and the
installation to macos-pkg.yml. Say in [releasing.md](releasing.md#making-a-release) that macos-pkg.yml has to pass from main before the tag.

### 9. Licenses and the SBOM

The packages then need the licenses of miniz and of the Unicode data, and both in the SBOM. `tools/package-release.ps1` and
`porting/common/tools/third-party.mjs` do that when the option is on, but no release has used it. Look into one package of each system.

- `release.sbom` in `tests/CMakeLists.txt` does not pass `--experimental-macos`: it always tests the SBOM without them.
- [security.md](security.md#third-party-code-and-the-sbom) says that miniz is in `kompou` and in the SBOM of each release. That is not so in
  v1.2.0, and will be in v1.3.0. The Unicode data is missing there.

## Promises

### 10. The promises, and tests that hold them

- [compatibility.md](compatibility.md): move what [2](#2-the-names-and-defaults-that-become-fixed) and
  [3](#3-which-signers-are-stable) decide from "Experimental" to the table of promises. Add the package ids there, as derived GUIDs are
  for `.msi`: an upgrade finds the old release only by them.
- A unit test that fixes the ids of the packages, as `derived_guids_are_frozen` does for GUIDs. Today some tests compare single ids.
- Remove `@experimental` in `types/msi.d.ts`, also the sentence that released versions do not build the targets. `api.surface` covers the
  declarations already: it ignores comments, so it did not treat them as experimental.

### 11. Upgrades between packages of different Kompou versions

The upgrade tests build both releases of a product with the same kompou. The promise is about two versions of Kompou: a package of 1.3.x has to
upgrade one of an earlier 1.x, and the uninstaller of one has to remove what the other installed.

Proposal: keep the package that v1.3.0 makes of `tests/macos/previous.ts` as a test file after the release, and have
`install-check.sh` upgrade it. Before the release, do it once by hand with a package of v1.2.0 built with the option.

### 12. The diagnostics

[diagnostics.md](diagnostics.md#stability): `KOMPOU1700`–`1799`, `KOMPOU4100`–`4199`, `KOMPOU0422` and `KOMPOU0423` become stable. A warning cannot
become an error in 1.x afterwards, so look at the warnings first: `KOMPOU0423`, `KOMPOU1713`, `KOMPOU1715` and `KOMPOU4107`.

The row of `KOMPOU1706` still names `macos.pkg.uninstaller` with the scope `perUserOrMachine`, which works now.

### 13. Texts of the programs that say experimental

- `kompou targets`: the note, and `experimental` in `--json` (`src/cli/TargetsCommand.cpp`; its tests are in both test lists). The field stays.
- The usage text (`src/cli/Commands.cpp`), what `kompou init` says after a practice for macOS (`src/cli/InitCommand.cpp`), and the text of
  `KOMPOU0005` (`src/pipeline/BuildPipeline.cpp`).
- kompou-gui: [18](#18-kompou-gui).

## Checks

### 14. A real product

Only the products of the tests were packaged so far. Take one real product through its life: package it, sign and notarize it, install
it on a Mac with an earlier release (also one whose `.pkg` was made with another tool), upgrade, clear a feature, and uninstall.
Download the `.dmg` with a browser, so that Gatekeeper checks it as for a customer. Write down what was unclear in the definition or in the
documentation: that is the last chance to change names.

This needs a product from its owner. Use a VM or a Mac kept for tests.

### 15. The signer `apple` with a Developer ID

`"signer": "apple"` was never run with certificates: `productsign`, `notarytool` with an API key and with a `keychainProfile`, and
`stapler`. It needs a Mac whose keychain has the Developer ID certificates. Check the result with `tests/macos/ci/signature-check.sh`, in a VM.

Either once by hand, or as a job of macos-pkg.yml in the environment `signing-macos`. The result goes into the table of
[signing-agents.md](signing-agents.md), which lists how each tool is tested.

### 16. Notarized packages on older macOS and on Intel

The job `macos-signed` of macos-pkg.yml runs on `macos-latest` only. The packages with self-signed certificates were checked on macOS 15
(arm64 and Intel) too, the notarized ones were not.

Proposal: the same matrix as the job `macos`. The artifact `pkgs-developer-id` of a run can also be checked in a Tart VM with macOS 13.

### 17. The workflows on the code of v1.2.0

macos-pkg.yml last passed on `ab6feb0`. Since then two changes reached the code that reads definitions: exceptions of host functions
(`c87cd5a`) and definitions with very many components (`00b3b80`). The release workflows of v1.2.0 do not build the macOS targets.

Run macos-pkg.yml, and porting.yml with `macos`. On a Mac, the tests of the preset `macos-rust` with the targets passed on
`999fb74` (v1.2.0, 59 of 59, 2026-12-17); nothing was installed.

## Texts

### 18. kompou-gui

kompou-gui builds `.msi` packages only. Its Practices dialog makes a definition for macOS and then says to build it on the command
line, "experimental" (`src/gui/web/app.js`).

Proposal: that stays a limitation in v1.3.0, and only the text changes. Building a `.pkg` in the Editor is a feature of its own.

### 19. The documentation

- README.md, README.ja.md and README.zh-CN.md; [examples/README.md](../examples/README.md) and the comment in
  `examples/audio-plugin/installer.ts`.
- [macos.md](macos.md): the status at the top and "Enabling the macOS targets"; what is supported ([4](#4-which-versions-of-macos-are-supported)).
- [macos-upgrades.md](macos-upgrades.md), [uninstall.md](uninstall.md), [cli.md](cli.md#targets), [build.md](build.md),
  [signing.md](signing.md#macos-packages), [signing-agents.md](signing-agents.md#macos-packages-are-experimental), [llms.txt](llms.txt),
  [porting/README.md](../porting/README.md).
- [releasing.md](releasing.md): the secrets that macos-pkg.yml needs for notarization are those of the App Store Connect API key. An Apple ID
  is enough for release-macos.yml only.
- The public site (`site/`) does not mention the macOS targets. Change it only when the owner asks for it.

Find the rest with `git grep -i experimental`.

### 20. Delete this file

Before the tag v1.3.0. `docs/` is copied into the release packages.

## Not for v1.3.0

These are documented limits. They do not stop the release:

- a framework outside a bundle is not signed as a whole ([macos.md](macos.md#folders));
- a `postinstall` that fails is not rolled back ([macos-upgrades.md](macos-upgrades.md#when-something-fails));
- `duplicateFiles` and `configurableDirectory` (`KOMPOU1706`), and files of 8 GiB or more (`KOMPOU4101`);
- a missing entry of `previousFeatures` is not noticed ([macos-upgrades.md](macos-upgrades.md#limits)).
