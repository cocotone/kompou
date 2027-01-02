# Building Kompou and its releases

![Where Kompou is built, and where the release files run](images/environments.svg)

This page is for building Kompou itself: a development build, the release files, the tests, and signed
releases on your own machine. The Windows build comes first; the macOS and Linux builds are in
[macOS and Linux](#macos-and-linux).

- [Building from source](#building-from-source)
- [User environments](#user-environments): which release file runs where
- [Build environments](#build-environments): what each PC or runner can make
- [Build trees and presets](#build-trees-and-presets)
- [Tests](#tests): the groups, the [levels](#test-levels), the [test workflow](#the-test-workflow), the
  [cross test](#the-cross-test), the [end-to-end test](#the-end-to-end-test),
  [winget and Homebrew](#winget-and-homebrew), and
  [on your machine](#running-the-tests-on-your-machine)
- [Release files](#release-files)
- [Lifecycle tests](#lifecycle-tests) and [clean environments](#clean-environments)
- [Who runs what](#who-runs-what): the workflows and the scripts, and what they write
- [macOS and Linux](#macos-and-linux)
- [Local signed releases](#local-signed-releases)

## Building from source

Requirements on Windows:

- Visual Studio 2022 with the C++ desktop workload (MSVC). The ARM64 programs also need the MSVC ARM64
  build tools.
- CMake 3.25 or later.
- Node.js, for esbuild and the type checks.
- The Windows SDK's `MsiVal2` package for the tests, which validate with the ICE rules.

CMake downloads the C++ dependencies, choc (which includes QuickJS) and miniz, and with `KOMPOU_LINUX_TARGETS` XZ Embedded and zstd. The x86 tree also downloads the
WebView2 SDK, for the WebView2 loader of the 32-bit `kompou-gui.exe`
([cmake/Dependencies.cmake](../cmake/Dependencies.cmake)).

```console
> npm ci
> cmake --preset x64
> cmake --build --preset x64-release
> ctest --preset x64-release
> npm run typecheck
```

This makes `build\x64\src\Release\kompou.exe` and `kompou-gui.exe`. The custom action host DLL is built at the same
time and embedded in both. For a debug build, use `cmake --build --preset x64-debug`.

On macOS and Linux, `sh porting/build.sh` builds and tests Kompou;
[platforms.md](platforms.md#building-from-source) has the requirements and the separate steps.

### The hosts of the other CPUs

The `x64` preset embeds the x64 host only. To build x86 and ARM64 packages with custom action scripts too, build
those hosts first (the ARM64 one needs the MSVC ARM64 build tools):

```console
> cmake --preset x86 && cmake --build --preset x86-release
> cmake --preset arm64 && cmake --build --preset arm64-release
> cmake --preset x64-all-hosts && cmake --build --preset x64-all-hosts-release
```

The x86 and ARM64 `kompou.exe` and `kompou-gui.exe` come after that x64 build, whose x64 host they embed. They are in
`build\<arch>\src\Release\`:

```console
> cmake --preset x86-all-hosts && cmake --build --preset x86-all-hosts-release
> ctest --preset x86-all-hosts-release
> cmake --preset arm64-all-hosts && cmake --build --preset arm64-all-hosts-release
```

`ctest --preset arm64-all-hosts-release` runs the ARM64 tests on an Arm64 PC.
[Build trees and presets](#build-trees-and-presets) explains the order.

### The build scripts

| Script | What it does | Output |
| ------ | ------------ | ------ |
| `scripts\build-cli.bat` | the two CMake steps of the `x64` preset. Puts `esbuild.exe` and its license from `node_modules` next to `kompou.exe`, which uses it when a project has no esbuild of its own | `.out\cli\x64\` |
| `scripts\build-gui.bat` | the same for `kompou-gui.exe` | `.out\gui\x64\` |
| `scripts\build-examples.bat` | builds every package of [examples/](../examples/) with ICE validation, and the macOS packages of some of them | `.out\examples\<platform>\`, `.out\examples\macos\` |
| `scripts\build-release.bat` | the type checks, every build above, the tests this PC can run, and the release zips with `SHA256SUMS-windows.txt` ([Build environments](#build-environments)) | `.out\release\` |
| `scripts\workflow-windows.bat`, `scripts/workflow-macos.sh`, `scripts/workflow-linux.sh` | build, sign and package in one run, with your own certificate ([Local signed releases](#local-signed-releases)) | `.out\release\`, `.out/porting/` |

- `build-examples.bat` uses a `kompou.exe` that is already in `build\<arch>\src\Release\`: this PC's own CPU
  first, then the others it can run. It does not rebuild one it finds, and runs `build-cli.bat` only when there is none.
- `build-examples.bat` and `build-release.bat` run `npm ci` when `node_modules` is missing.
- `build-release.bat --skip-tests` skips the tests, and `--minimum-tests` runs only the [minimum](#test-levels).
  `--install-tests` adds [tests/security/tamper.ps1](../tests/security/tamper.ps1), which installs and uninstalls test
  packages. `--no-package` stops before the zips.

The published releases are built by GitHub Actions ([releasing.md](releasing.md)).

## User environments

For Windows, a release has one zip per CPU: `kompou-<version>-win-x64.zip`, `-win-x86.zip` and
`-win-arm64.zip`, with the same set of files in each ([Release files](#release-files)). Each `kompou.exe`
embeds the custom action host for all three package platforms, so the CPU of `kompou.exe` does not limit
the packages it builds: every zip builds x64, x86 and ARM64 packages. The package's `platform` picks the
host (see [architecture.md](architecture.md#build)).

| Windows of the user | win-x64.zip | win-x86.zip | win-arm64.zip | Use |
| ------------------- | ----------- | ----------- | ------------- | --- |
| Windows 10 / 11, x64 | native | runs under WOW64 | does not run | win-x64 |
| Windows 11, Arm64 | runs under x64 emulation | runs under x86 emulation | native | win-arm64 |
| Windows 10, Arm64 | does not run (Windows 10 on Arm emulates x86 only) | runs under x86 emulation | native | win-arm64 |
| Windows 10, 32-bit | does not run | native | does not run | win-x86 |

Windows 11 has no 32-bit edition. ICE validation (`--validate`) needs the Windows SDK's `MsiVal2`
package on every CPU, and `kompou-gui.exe` needs the WebView2 Runtime (part of Windows 11 and of
current Windows 10).

What has been run: on Windows 11 x64, the x64 and x86 `kompou.exe` pass all the tests, and the x86
zip builds and validates packages on its own. The ARM64 `kompou.exe` runs in CI on GitHub's Arm64
Windows runner (below). The other cells follow from how Windows runs programs for each CPU.

The macOS and Linux packages, and the systems they run on, are listed in
[platforms.md](platforms.md#requirements-and-packages).

## Build environments

| Build environment | ARM64 CA host | Zips | Tests |
| ----------------- | ------------- | ---- | ----- |
| GitHub Actions `windows-latest` (x64): release-windows.yml, test.yml | built, embedded in all three `kompou.exe` | x64, x86, arm64 (release-windows.yml, and test.yml at the level `full`) | x64 natively, x86 under WOW64 (release-windows.yml runs them only with the tests `minimum` or `full`, see [releasing.md](releasing.md#the-workflows)) |
| GitHub Actions `windows-11-arm` (Arm64): the `windows-arm64` jobs of release-windows.yml and test.yml (level `full`) | | (runs the ARM64 `kompou.exe` built above) | every sample and example built with the ARM64 `kompou.exe`, and the ARM64 package with script custom actions installed and uninstalled |
| x64 PC, Visual Studio with the MSVC ARM64 build tools: `scripts/build-release.bat` | built, embedded | x64, x86, arm64 | x64 and x86; the ARM64 `kompou.exe` is not tested (warning) |
| x64 PC, Visual Studio without the ARM64 build tools: `scripts/build-release.bat` | skipped (warning) | x64, x86, each without the ARM64 host: they cannot build ARM64 packages with script custom actions (`KOMPOU1300`) | x64 and x86 |
| Arm64 PC, Visual Studio with the MSVC x64/x86 build tools: `scripts/build-release.bat` | built natively, embedded | x64, x86, arm64 | all three (x64 and x86 under emulation) |
| 32-bit Windows | | not supported: Visual Studio 2022 runs on 64-bit Windows only | |

release-windows.yml uploads the zips only when both the `windows-latest` job and the `windows-11-arm`
job pass. GitHub provides Arm64 Windows runners to public repositories; a private repository needs
Arm64 larger runners for the `windows-arm64` jobs.

The runners of test.yml, the release workflows and macos-pkg.yml, on the three OSes:

![The runners: what each one builds and checks in test.yml, the release workflows and macos-pkg.yml](images/ci-runners.svg)

## Build trees and presets

![Release build: presets, what each one builds, and the release files](images/build-pipeline.svg)

The custom action host (`kompou-cahost-<arch>.dll`) is built once for each CPU. Each `kompou.exe`
builds the host for its own CPU and embeds the other two as prebuilt DLLs, so the trees are built
in this order:

| Step | Configure / build preset | Tree | Builds | Embeds |
| ---- | ------------------------ | ---- | ------ | ------ |
| 1 | `x86` / `x86-release` | `build\x86` | `kompou-cahost-x86.dll` (the `kompou_cahost` target only) | |
| 2 | `arm64` / `arm64-release` | `build\arm64` | `kompou-cahost-arm64.dll` (the `kompou_cahost` target only) | |
| 3 | `x64-all-hosts` / `x64-all-hosts-release` | `build\x64` | `kompou-cahost-x64.dll`, x64 `kompou.exe`, `kompou-gui.exe`, tests | x86 host (1), ARM64 host (2) |
| 4 | `x86-all-hosts` / `x86-all-hosts-release` | `build\x86` | x86 `kompou.exe`, `kompou-gui.exe`, tests | x64 host (3), ARM64 host (2) |
| 5 | `arm64-all-hosts` / `arm64-all-hosts-release` | `build\arm64` | ARM64 `kompou.exe`, `kompou-gui.exe`, tests | x64 host (3), x86 host (1) |
| 6 | test presets `x64-all-hosts-release`, `x86-all-hosts-release`, `arm64-all-hosts-release` | | the same tests against each `kompou.exe` that this PC can run | |
| 7 | [tools/package-release.ps1](../tools/package-release.ps1) `-Arch x64,x86,arm64` | | the zips and `SHA256SUMS-windows.txt` | |

- Steps 3 to 5 need each other's host DLLs, so steps 1 and 2 build the x86 and ARM64 hosts alone
  first. Steps 4 and 5 configure the trees of steps 1 and 2 again, with the other hosts added.
- Without the ARM64 build tools, `scripts/build-release.bat` skips steps 2 and 5 and runs steps 3 and 4
  with `-DKOMPOU_CAHOST_ARM64=`.
- An x64 PC cannot run the ARM64 binaries, so CI uploads the ARM64 zip and the ARM64 sample programs
  (`sample-service.exe`, `sample-app.exe`, `sample-com-server.dll`), and the `windows-arm64` job runs
  [tests/smoke/arm64-zip.ps1](../tests/smoke/arm64-zip.ps1) with them. That script runs
  [tests/smoke/build-all.ps1](../tests/smoke/build-all.ps1), which builds the same definitions as the
  ctest `build.*` and `platform.*` tests, and two of them as `.pkg` and `.dmg`, without a CMake tree.
  It then checks the scripts and the demo programs in `extras\` of the zip, installs and uninstalls
  `platform-arm64.msi` with [tests/smoke/roundtrip.ps1](../tests/smoke/roundtrip.ps1), and runs
  [tests/security/tamper.ps1](../tests/security/tamper.ps1) on it.
- `tamper.ps1` installs packages with a forged CustomActionData, so it is not a ctest test. test.yml runs it
  for the x64, x86 and ARM64 hosts, and release-windows.yml for the ARM64 host always and for x64 and x86
  with the tests `minimum` or `full`; `scripts/build-release.bat --install-tests`
  runs it locally (x64 and x86, and ARM64 on an Arm64 PC).
- [tests/security/elevated.ps1](../tests/security/elevated.ps1) checks what the host does as LocalSystem in
  per-machine installations (configuration edits, links on their path, a password in the log, a firewall rule, a
  scheduled task). It is run by hand, elevated, in a throwaway Windows; no workflow runs it.
- The x86 tests run the 32-bit `kompou.exe` under WOW64. They catch code that behaves differently in
  a 32-bit process. For example, `kompou inspect` reads the 64-bit Program Files and System32
  folders from the environment there, because `FOLDERID_ProgramFilesX64` is not available to 32-bit
  processes.
- The macOS targets (`--target pkg`, `dmg`) are built by default. `-DKOMPOU_MACOS_TARGETS=OFF` leaves them out
  ([macos.md](macos.md#a-kompou-without-the-macos-targets)). The `*-all-hosts` presets set it `ON` (the test
  `release.targets` checks this), so the release zips always have them, even from a tree once configured without.
  [tools/package-release.ps1](../tools/package-release.ps1)
  reads the option from each tree's `CMakeCache.txt`: with it on, the zip gets `licenses\miniz.txt` and
  `licenses\Unicode.txt`, and both in `sbom.spdx.json`.
- The Linux targets (`--target deb`, `--target rpm`, and `kompou import` and `kompou diff` of these files) are experimental and built only with `-DKOMPOU_LINUX_TARGETS=ON`
  ([linux.md](linux.md#enabling-the-linux-targets)). The `*-all-hosts` presets set it `OFF` (`release.targets` checks this too), so
  the release zips do not have them. They need miniz as well, and XZ Embedded and zstd for reading packages; a zip of a tree with the option on
  gets their license texts and SBOM entries too.
- `kompou import` of `.pkg` and `.dmg` files and `kompou diff` of `.pkg` files are experimental too, and built only with
  `-DKOMPOU_MACOS_IMPORT=ON` ([macos.md](macos.md#enabling-the-import)). The `*-all-hosts` presets set it `OFF`, which `release.targets`
  checks.

## Tests

`ctest` runs these groups on Windows (names before the first dot). The macOS and Linux builds run their own set, with
many of the same tests ([porting/README.md](../porting/README.md)).

| Tests | What they check |
| ----- | --------------- |
| `build.*`, `ui-showcase.*`, `platform.*` | every sample, cookbook recipe, example and `tests/integration` definition builds with `--validate`: 0 ICE errors and 0 warnings |
| `import.*` | `kompou import` of the `build.*` and `ui-showcase.*` packages, rebuilt, has no differences (`kompou diff`); an existing output file, a file that is not a package and missing cabinets are reported; `import.pkg-*` and `import.dmg-*`, in a build with the [import of these files](macos.md#enabling-the-import): a `.pkg` and a `.dmg` of test definitions, rebuilt with the time of the original, have the same bytes; `import.deb-*` and `import.rpm-*`, in a build with the [Linux targets](linux.md#importing-a-deb-or-an-rpm), check the same of a `.deb` and an `.rpm`, and `import.deb-other` and `import.rpm-other` that the definition of one of another tool builds, with the same files |
| `fail.*` | each definition in `tests/fail` is rejected with the code on its first line |
| `warn.*` | each definition in `tests/warn` builds and reports the code on its first line (an `ICE` code with `--validate`) |
| `cli.*` | the options of every command, `kompou targets`, and errors of the command line, of `.json` definitions and of output that cannot be written |
| `init.*`, `cli.init-targets` | the projects that `kompou init` writes, for every target and with `--practice`, and that they build |
| `diff.*`, `upgrade.*` | the warnings of `kompou diff` and of `--baseline`, such as a broken component rule; `diff.pkg`, in a build with the same option: two `.pkg` files; `diff.linux`, in a build with the [Linux targets](linux.md#enabling-the-linux-targets): two `.deb` and two `.rpm` files |
| `inspect.*`, `preview.*` | the report of `kompou inspect` (scopes, conditions, permissions, scripts) and the pages that `kompou preview` draws |
| `localized-msi.*`, `culture.*`, `strings.*` | the texts and code page of a language, `--culture`, and `kompou strings` |
| `media.*`, `import-directory.*` | external cabinets, the uncompressed layout, and the files that `importDirectory` leaves out |
| `validate.*` | validation refuses a package that brings ICE tables or actions of its own |
| `security.*`, `lint.*` | hidden data stays hidden and an old custom action host is refused; the lint of scripts reports what it should and nothing else |
| `sign.*` | code signing: the unit tests, the plan of a dry run, errors of `signing.json`, the staging folder, and real signing tools with a throwaway certificate (`sign.e2e`, skipped when a tool is missing) |
| `macos.*` | the `.pkg` and `.dmg` files; `macos.not-built-*` instead in a build without the [macOS targets](macos.md#a-kompou-without-the-macos-targets); `macos.readers`, or `macos.not-built-import*` and `macos.not-built-diff` without the [import](macos.md#enabling-the-import), the default; `macos.import-separation` in both: nothing else depends on the readers |
| `linux.*` | the `.deb` and `.rpm` files: the same bytes on every system, what is in them, and the definitions that are refused; `linux.readers`: the import and the comparison of crafted and damaged ones; `linux.not-built-*` instead in a build without the [Linux targets](linux.md#enabling-the-linux-targets), the default; `linux.separation` in both: the other packages do not depend on their writers |
| `practices.check` | the files of `practices/` match their schema and `types/msi.d.ts`; needs Node.js |
| `m1_hardcoded*` | a package assembled in C++, without a definition, passes ICE validation |
| `diagnostics.coverage` | every diagnostic code is reported by a test (or has a reason in `tests/diagnostics-untested.txt`) and is listed in [diagnostics.md](diagnostics.md#all-codes) |
| `definition.keys` | every key of the definition reader is used by a definition that builds, or has a reason in `tests/definition-keys-untested.txt` |
| `api.surface` | the declarations of `types/msi.d.ts` match the frozen API in `tests/api/msi.d.ts.api` ([compatibility.md](compatibility.md)); needs Node.js and `npm ci` |
| `release.sbom` | `tools/make-sbom.mjs` writes the SBOM of the release zip for the binaries of this tree; needs Node.js |
| `release.targets` | the release presets, and the options by default, have the [macOS targets](macos.md#a-kompou-without-the-macos-targets) and not the experimental [import of `.pkg` and `.dmg` files](macos.md#enabling-the-import) and [Linux targets](linux.md#enabling-the-linux-targets) |
| `source.line-ends` | the files `cmd.exe` runs (`*.bat`, `*.cmd`, except the payloads of `examples\`) have CR LF line ends in this checkout, whatever its `core.eol` and `core.autocrlf` (the CI checks out with LF line ends): `.gitattributes` must give each `eol=crlf`; needs git and a clone |
| `gui.codemirror` | `src/gui/web/codemirror.js` and `third_party/licenses/CodeMirror.txt` are what `node tools/bundle-codemirror.mjs` makes from `package-lock.json` ([gui.md](gui.md)); needs Node.js and `npm ci` |
| `gui.typescript` | likewise `src/gui/web/typescript.js`, `third_party/licenses/TypeScript.txt` and `node tools/bundle-typescript.mjs` |
| `gui.completion` | the code completion of kompou-gui, without the app: its worker answers for definitions written in `tests/gui/completion.mjs`; needs Node.js |
| `gui.build` | the Build pane of kompou-gui and the panes that can be hidden and resized, without the app: `src/gui/web/app.js` and `editor.js` with a stand-in for the host (`tests/gui/build.mjs`): the package a definition is built into, what the build asks for, the choices kept for each definition, where the package goes, what opens in the Previewer, what closing the project keeps, the tree of its files, the widths of the panes, the lists of recent files, the theme, the look of the code's text, and the forms that make a new installer; needs Node.js |
| `lifecycle.*` | the packages of the [lifecycle tests](#lifecycle-tests) build with `--validate` for every scope and every platform whose host is embedded |
| `extras.scripts` | the scripts of `extras\` (the [sandbox E2E test](#clean-environments) of the release zip) without a sandbox: they parse and have a UTF-8 BOM, the `.wsb`, the checks of the PC and of scenarios, the leftover comparison |
| `extras.ci-parity` | the automatic expectation of a package covers what every install round trip of CI expects (read from `tests/smoke/roundtrip-all.ps1`) |
| `extras.vcredist` | the VC++ runtime tools of `extras\vcredist`, with the demo programs of `tests\fixtures\vcrt-demo` and made-up programs of every architecture: the dependency finder, the demo packages (built with ICE validation), `install.ps1` of the setup folder with a fake `vc_redist` and `msiexec`, `make-template.bat`, and that the knowledge, `vcruntime.ts` and the cookbook's VC++ runtime recipe agree |
| `unit`, `cahost` | C++ unit tests of Kompou and of the custom action host (`unit` also pins the derived GUIDs) |

The first line of a `tests/fail` or `tests/warn` definition names what it must report:
`// expect: KOMPOU1037`, a regular expression (`// expect: KOMPOU1403.*NoSuchAction`), or several
codes (`// expect: KOMPOU1010 KOMPOU1011 KOMPOU1014`), which become one test each. Errors of one
stage do not stop the checks of the same stage, so one definition can check a stage's codes
together. Errors of a stage stop the stages after it (reading the definition, lowering, the
sequences, the tables), so such codes need a definition of their own.

A new diagnostic code needs a test that reports it and a row in
[diagnostics.md](diagnostics.md#all-codes); `diagnostics.coverage` fails until both are there. A
new key of the definition reader needs a definition that uses it, usually in
`tests/integration/keys-*.ts` (these are also imported again by `import.*`). A change of
`types/msi.d.ts` must be additive in 1.x; `node tools/api-surface.mjs --write` updates the frozen
copy (see [compatibility.md](compatibility.md#changing-the-api)).

### Test levels

The tests come in two levels, the same on GitHub Actions and on a local machine:

- **minimum** runs the tests that [tests/minimum-tests.txt](../tests/minimum-tests.txt) names: the unit
  tests, the command line, one package of each kind (per machine, per user, custom actions of each
  platform, upgrade, localized, macOS) and the reading back of one of them, and the porting layer.
  [cmake/TestLevels.cmake](../cmake/TestLevels.cmake) gives them, and the tests they depend on, the
  ctest label `minimum` when CMake configures (it prints how many): `ctest -L minimum`. The list holds
  regular expressions of whole test names, one a line, for the Windows and the porting trees alike.
- **full** runs every test.

The build scripts take the level: `scripts\build-release.bat --minimum-tests`,
`porting/build.sh --minimum-tests`, `porting/linux/common/build-static.sh --tests minimum`, and
`scripts/workflow-*` `--tests full|minimum|none`.

### The test workflow

[.github/workflows/test.yml](../.github/workflows/test.yml) is started by hand with a level
(`gh workflow run test.yml --ref <branch> -f level=full`; `-f macos=false` leaves the macOS jobs out, and
`-f font-tables=true` measures the font widths of `porting/common/data` again, which takes tens of minutes).

![test.yml: the jobs, their runners, and the artifacts they hand on](images/test-flow.svg)

| Level | Jobs |
| ----- | ---- |
| `minimum` | Windows x64 with the three custom action hosts, `ctest -L minimum` and the install round trips of [tests/smoke/roundtrip-all.ps1](../tests/smoke/roundtrip-all.ps1) `-Level minimum`; `macos-rust` on Apple silicon and `linux-rust` on x64 with `ctest -L minimum`; the cross test of the three |
| `full` | Windows x64, x86 and ARM64 with every test, every install round trip and the release zips; the ARM64 zip on Arm64 Windows; a build without the macOS and Linux targets; the [lifecycle tests](#lifecycle-tests); the installer dialogs clicked through ([tests/smoke/uiwalk-all.ps1](../tests/smoke/uiwalk-all.ps1)) and compared with `kompou preview`; `macos-universal`, `macos-gnome`, `linux-rust` on x64 and Arm64 with kompou-gui, `linux-gnome`, each with the code page corrections against Microsoft's tables; the static Linux programs built in Alpine; the porting layer's PE, SDDL and font code against Windows; [macos-pkg.yml](../.github/workflows/macos-pkg.yml) without its signing jobs (its large package test can be left out: input `large-packages`, then no release accepts the run); the cross test of all of them |

The custom action hosts of the macOS and Linux builds come from
[cahosts.yml](../.github/workflows/cahosts.yml), built at the same time on Windows: those jobs build
without them first, and embed them when they arrive. The Windows job links kompou and kompou-gui again with them
after its tests (`--cahost-dir`), because two MSVC builds of a host are not the same bytes: every producer of the
cross test then embeds the same hosts.

A release with the tests `smoke` (the default of the release workflows) needs a passed run of test.yml at the level
`full` on its commit; the macOS release needs it with the macOS jobs ([releasing.md](releasing.md#the-workflows)).

At both levels the Windows job also checks the workflows' own scripts:

- the release workflows read the version of `CMakeLists.txt` as CMake does
  ([tests/workflow/cmake-version-test.sh](../tests/workflow/cmake-version-test.sh), against `build\x64`);
- `--fetch-cahosts` takes no artifact of a fork
  ([tests/workflow/cahosts-test.mjs](../tests/workflow/cahosts-test.mjs));
- a downloaded producer cannot name a folder outside the cross test's
  ([tests/workflow/cross-test.mjs](../tests/workflow/cross-test.mjs)).

### The cross test

What kompou writes must not depend on the OS it runs on. Each build is a *producer*: it builds every
definition of the root's tests (the samples, `tests/integration`, the cookbook, the examples,
`tests/platforms` for x64, x86 and ARM64) and the macOS test packages of
[tests/macos/ci/build-pkgs.sh](../tests/macos/ci/build-pkgs.sh) into `.out/cross/<name>/`. Each
*consumer* reads every producer with its own kompou (and msi.dll on Windows) and compares it with the
reference producer, `windows-x64`. The result is a matrix, producers by consumers, in the summary of
the run and in the artifact `test-report`:

![The cross test: what produce writes, and which consumer checks which producer](images/cross-test.svg)

| Cell | Checks |
| ---- | ------ |
| tables | what kompou lowered each definition to is the reference's |
| dump | the producer's packages, read back by the producer's kompou, are the reference's packages read back by the reference's |
| read | the producer's packages read by the consumer's kompou are the reference's: msi.dll reads what macOS and Linux wrote, macOS and Linux read what Windows wrote |
| ice | Windows: ICE validation of the producer's packages gives what it gives for the reference's (minimum: ten of them; full: all) |
| pkgs | the producer's `.pkg` and `.dmg` files are the same bytes as the reference's |
| install | Windows: some packages of each producer of another OS installed and removed (`roundtrip-all.ps1 -Level cross`) |
| preview | macOS, Linux: the reference's packages of `examples/ui-showcase` drawn by `kompou preview` are the SVGs Windows drew |
| import | macOS, Linux, full: `kompou import` of the consumer's own packages builds the same package again |

The producers are named `<os>-<cpu>[-<backend>]`: `windows-x64`, `macos-arm64` and `linux-x64` at both
levels; at the full level also `windows-x86`, `windows-arm64`, `macos-x64` (the x86_64 half of the
universal kompou, under Rosetta), `macos-arm64-gnome`, `linux-arm64`, `linux-x64-gnome`,
`linux-x64-musl` and `linux-arm64-musl`. The differences allowed are in
[porting/common/tests/cross/known-differences.txt](../porting/common/tests/cross/known-differences.txt),
each with its reason. Every checkout of the workflow has LF line ends, so that the payloads (text
files) are the same bytes on every OS; a producer on a checkout with CR LF line ends warns that its
packages will differ.

### The end-to-end test

The cross test reads what each kompou writes. The end-to-end test,
[.github/workflows/e2e-producer-consumer.yml](../.github/workflows/e2e-producer-consumer.yml), checks a published
release the way its users meet it: a *producer* (an author) installs Kompou as [install.md](install.md) says, builds
installers with it and gives them to a *consumer* (a third party), who has no Kompou and installs and removes them.
Nothing is built: kompou is the one of the GitHub release, installed by the install scripts of main. It is started by
hand (`gh workflow run e2e-producer-consumer.yml`, the latest release; `-f version=x.y.z` for another;
`-f macos=false` leaves the macOS jobs out).

| Job | What it does |
| --- | ------------ |
| author | installs kompou with `irm …/install.ps1 \| iex` or `curl -fsSL …/install.sh \| sh`, then builds the installers of [tests/e2e/packages.json](../tests/e2e/packages.json) with it ([tests/e2e/author.py](../tests/e2e/author.py)): no `npm ci`, so kompou compiles the definitions with the esbuild it came with. Fails when kompou is not signed as a release is: on Windows, `Get-AuthenticodeSignature` of Windows PowerShell gives `Valid` for `kompou.exe`; on macOS, the first `Authority` of `codesign -dv` is a `Developer ID Application`, and `spctl` accepts `kompou-gui.app` as notarized. Authors: `windows-x64`, `macos-arm64`, `linux-x64` |
| windows | a Windows runner with no kompou and no Node.js installs, checks and removes one author's `.msi` files with msiexec ([tests/e2e/windows.ps1](../tests/e2e/windows.ps1): `roundtrip-all.ps1 -Level minimum`) |
| macos | a macOS runner with no kompou installs, checks and removes every author's `.pkg` and `.dmg` files with Apple's installer ([tests/e2e/macos.py](../tests/e2e/macos.py): `install-check.sh`, `uninstall-check.sh`, `dmg-check.sh` of [tests/macos/ci](../tests/macos/ci)); authors whose packages are the same bytes are installed once |
| report | the authors by the third parties ([tests/e2e/report.py](../tests/e2e/report.py)), in the summary of the run and in the artifact `e2e-report` |

The scripts of `tests/e2e` are those of the commit the workflow runs on; the definitions and the checks the third
parties run are those of the tag `v<version>`, the ones the release was made with.

The report shows the signer that each author's check found: the subject of the Authenticode certificate on Windows,
the `Developer ID Application` name with the Team ID on macOS. The log of the author job shows it too. Anyone who
downloads the release can read the same thing in the signature of the program, so it is not kept out of the logs.
When a check fails, the report gives its error on one line of at most 200 characters: the start of the error of
Windows PowerShell, which names the error before where it was, and the end of the errors of `codesign` and `spctl`,
which give the path before the reason.

`author.py` starts Windows PowerShell (`powershell`) without `PSModulePath`. The author job runs under `pwsh`, and
`PSModulePath` there names the modules of PowerShell 7, which Windows PowerShell cannot load: `Get-AuthenticodeSignature`
then fails with `CouldNotAutoloadMatchingModule`. With the variable gone, Windows PowerShell builds its own default.

`-f macos=false` is for when no macOS runner is free, and for a change that only Windows or Linux runs: the authors
are then `windows-x64` and `linux-x64`, the only third party is the Windows runner, and the name of the run ends in
"without macOS". The macOS author, its signature and the `.pkg` and `.dmg` files are not checked in such a run.

### winget and Homebrew

[.github/workflows/e2e-package-managers.yml](../.github/workflows/e2e-package-managers.yml) checks the two package
managers that install a published release. It is started by hand (`gh workflow run e2e-package-managers.yml`) after the
winget manifest and the cask of [cocotone/homebrew-tap](https://github.com/cocotone/homebrew-tap) have the new version.

| Job | Runners | Installs with |
| --- | ------- | ------------- |
| winget | `windows-latest` | `winget install --id COCOTONE.Kompou` |
| homebrew | `macos-latest`, `ubuntu-24.04`, `ubuntu-24.04-arm` | `brew install --cask cocotone/tap/kompou` |

Each job finds `kompou` on PATH, builds a `.msi` and a `.pkg` from the project of `kompou init` with the esbuild of the
package, checks the signature (Authenticode; Developer ID and the notarization of `kompou-gui.app`; none on Linux),
removes Kompou and checks that it is gone. The last step compares the version with the latest release, and fails when
the package manager still has an older one; the steps before it have then checked that older version.

Windows on Arm is not checked: the image `windows-11-arm` has no winget. The installers are not installed here: the
package managers deliver the files of the release, which the end-to-end test covers.

### Running the tests on your machine

[scripts\test.bat](../scripts/test.bat) (Windows) and [scripts/test.sh](../scripts/test.sh)
(macOS, Linux) run the commands of the workflow's jobs ([scripts/test/main.mjs](../scripts/test/main.mjs)):
`build` builds kompou for this OS and runs its tests at the level, `produce` and `check` are the two
halves of the cross test, `report` merges the checks into the matrix, and `fetch` downloads the
producers of a run of test.yml with the GitHub CLI. Without a command they run `build`, `produce`
and `check`, at the level `minimum`.

```console
> scripts\test.bat                                    the minimum level: build, produce, check
> scripts\test.bat --level full --install-tests       every test, and the install round trips (they install on this PC)
$ sh scripts/test.sh                                  the minimum level on macOS and Linux
$ sh scripts/test.sh --level full                     every test (macos-universal on a Mac)
$ sh scripts/test.sh fetch                            the producers of the last passed run of test.yml on this commit
$ sh scripts/test.sh check report                     read them all with this kompou, and the matrix
$ sh scripts/test.sh --help                           every command and option
```

- On Windows, `--cahost-dir` links kompou and kompou-gui again with those hosts after the tests (test.yml passes
  the ones of cahosts.yml): without it, the packages of this PC differ from those of macOS and Linux in the bytes of
  the hosts (the `Binary` table).
- On macOS and Linux, the definitions with custom actions need the three custom action hosts: `--cahost-dir`, or
  `.secrets/cahost/` (`sh scripts/workflow-macos.sh --fetch-cahosts` downloads them). The definitions that install
  the sample programs need those of a Windows producer in `.out/cross/` (or `--sample-bin`). Without them, those
  definitions are skipped; `--strict` (on in CI) makes a skipped definition a failure.
- `--install-tests` installs and removes packages on this PC: use a throwaway machine (Windows Sandbox,
  [Clean environments](#clean-environments)) or accept the changes.
- A cross test between your own machines: run `produce` on each, put their `.out/cross/<name>/` folders together,
  then `check` on each and `report` once.
- The log of each run is in `.out/test/logs/`.

## Release files

![The release files of the three OSes: where each one runs, what it needs, and how it was checked before it was published](images/release-files.svg)

The Windows files are below; the macOS and Linux files are in [macOS and Linux](#macos-and-linux).

| File | Contents |
| ---- | -------- |
| `kompou-<version>-win-x64.zip` | the x64 `kompou.exe` and `kompou-gui.exe`, x64 `esbuild.exe`, `msi.d.ts`, `signing.schema.json`, `README.md`, `LICENSE`, `docs\`, `examples\`, `practices\` (for `kompou init --practice`), `extras\` ([extras/README.md](../extras/README.md): the Windows Sandbox E2E test, the VC++ runtime tools with their demo programs `vcrt-demo-md.exe`, `-mt` and `-omp`), `licenses\`, and `sbom.spdx.json` (SPDX 2.3: the third-party code inside, with versions, licenses and checksums) |
| `kompou-<version>-win-x86.zip` | the same, with the x86 `kompou.exe`, `kompou-gui.exe` and `esbuild.exe` |
| `kompou-<version>-win-arm64.zip` | the same, with the ARM64 `kompou.exe`, `kompou-gui.exe` and `esbuild.exe` |
| `SHA256SUMS-windows.txt` | SHA-256 of the zips (`SHA256SUMS.txt` in 1.3.0 and earlier) |

Kompou is not published as an npm package: the zips cover the same use without Node.js. A project
that uses Node.js gets esbuild and `npm run typecheck` from the `package.json` that `kompou init`
writes, and the types from `msi.d.ts` (`kompou init --types-only` refreshes it after an upgrade).

`esbuild.exe` must be the version that `package.json` pins. The packaging script checks this, using
the version recorded where the file came from rather than running it, because the ARM64 one does
not run on an x64 PC. `npm ci` installs only the esbuild for the PC's own CPU
(`node_modules\@esbuild\win32-x64` on an x64 PC). For the other CPUs,
[tools/resolve-esbuild.bat](../tools/resolve-esbuild.bat) downloads the same version with
`npm pack` into `build\esbuild\<version>\win32-<cpu>\` (`win32-ia32` for x86).

## Lifecycle tests

[tests/smoke/lifecycle.mjs](../tests/smoke/lifecycle.mjs) takes one product
([tests/lifecycle/product.ts](../tests/lifecycle/product.ts)) in two versions through its whole
life and checks the files, the registry values and the product registration after every step:

1. a first installation that fails (`FAIL=1`, a deferred action) leaves nothing;
2. installation;
3. repair (`msiexec /fomus`) brings back a deleted file and a deleted registry value;
4. change: `ADDLOCAL=Extras` adds a feature, `REMOVE=Extras` removes it;
5. an upgrade that fails: with `majorUpgrade.schedule` `afterInstallInitialize` the old version
   stays; with the default `afterInstallValidate` it has already been removed in its own
   transaction, nothing is left, and the old version is installed again;
6. upgrade;
7. a downgrade is refused with the downgrade message;
8. uninstallation leaves nothing.

[tests/smoke/lifecycle-all.mjs](../tests/smoke/lifecycle-all.mjs) builds the packages for one
platform and runs the lifecycle for each kind of installation: per-user, dual-purpose for the
user, and, in an elevated prompt, per-machine, dual-purpose for the machine (`MSIINSTALLPERUSER=""`)
and per-machine with `afterInstallInitialize`.

```console
> node tests\smoke\lifecycle-all.mjs --kompou build\x64\src\Release\kompou.exe --platform x64
```

The `lifecycle` job of CI runs it on these runners:

| Runner | Packages | kompou.exe |
| ------ | -------- | --------- |
| `windows-2022` (Windows Server 2022) | x64, x86 | x64 |
| `windows-2025` (Windows Server 2025) | x64, x86 | x64 |
| `windows-11-arm` (Windows 11 on Arm64) | ARM64 | ARM64 |

GitHub has no Windows 10 or x64 Windows 11 runners; run the lifecycles on those in Windows Sandbox
(below).

Rolling back the removal of a per-user product (a failed upgrade with `afterInstallInitialize`) can
fail to restore its upgrade code registration: the log shows "Error in rollback skipped. Return: 5",
and later upgrades no longer find the old version. That is why only the per-machine packages are
tested with that schedule.

### Clean environments

[tests/smoke/sandbox.mjs](../tests/smoke/sandbox.mjs) runs `lifecycle-all.mjs` in Windows Sandbox:
a clean Windows of the same version as the PC, with nothing installed, deleted when it closes. It
shows that the packages need nothing that a developer machine happens to have, and covers the
Windows versions that CI has no runners for.

```console
> node tests\smoke\sandbox.mjs --kompou build\x64\src\Release\kompou.exe [--platform x86] [--keep-open]
```

It needs the Windows Sandbox feature (Windows 10 or 11 Pro or Enterprise) and `npm ci`. The sandbox
sees the repository read-only, the folder of `node.exe`, and `build\sandbox\results`, where the
output and the logs end up; networking is off. Its user is an administrator, so the per-machine
lifecycles run as well. Without `--keep-open` the sandbox shuts down when the tests end.

In Windows 11 the sandbox starts with Smart App Control in evaluation mode, and Windows Installer
then waits two minutes for the reputation of every package it installs ("SOFTWARE RESTRICTION
POLICY: Verifying package" in the log). `sandbox.mjs` turns Smart App Control off inside the
sandbox before the tests, which leaves the PC as it is. `--only perUser,perMachine` runs some of
the lifecycles.

For users of the release zip, [extras/sandbox-e2e](../extras/sandbox-e2e/README.md) does the same
without the repository or Node.js: `try-sandbox-e2e.bat` installs a package (or the examples) in
Windows Sandbox, checks what `kompou inspect` says it installs, uninstalls it and lists what was
left behind. [tests/smoke/sandbox-lifecycle.ps1](../tests/smoke/sandbox-lifecycle.ps1) runs the
eight steps of `lifecycle.mjs` as a scenario of it, for one scope and platform:

```console
> powershell -ExecutionPolicy Bypass -File tests\smoke\sandbox-lifecycle.ps1 -Scope perMachine -Platform x86
```

GitHub's runners have no nested virtualization, so Windows Sandbox does not run in CI; the install
round trips and the lifecycle tests above remain what CI checks. `ctest -R extras` checks the parts
that need no sandbox.

## Who runs what

The test and release workflows are started by hand ([releasing.md](releasing.md#the-workflows) lists every
workflow). The test workflows (test.yml, macos-pkg.yml, macos-import.yml, linux-pkg.yml) leave their results as artifacts of the run; the release
workflows write to the GitHub release of a tag, which the install scripts ([install.md](install.md)) read. The
scripts that run on your machine write the same files under `.out/` as the jobs upload:

![On a machine and in CI: the local commands, the files they write under .out/, and the artifacts of the same files](images/local-ci.svg)

| Runner | Steps | Output |
| ------ | ----- | ------ |
| [.github/workflows/test.yml](../.github/workflows/test.yml), level `minimum` or `full` ([The test workflow](#the-test-workflow)) | `minimum`: 1–3, 6 (x64, `ctest -L minimum`) and the install round trips; `full`: 1–7, the ARM64 checks, the install round trips, the [lifecycle tests](#lifecycle-tests) and dialog screenshots; at both levels the macOS and Linux builds and the [cross test](#the-cross-test) | artifacts: the producers of the cross test, the matrix; at `full` also the three zips with `SHA256SUMS-windows.txt` (`windows-release`, not published) |
| [scripts\test.bat](../scripts/test.bat), [scripts/test.sh](../scripts/test.sh) | the same jobs on this machine ([Running the tests on your machine](#running-the-tests-on-your-machine)) | `.out/cross/`, `.out/test/` |
| [scripts/build-release.bat](../scripts/build-release.bat) `[--skip-tests] [--minimum-tests] [--install-tests] [--no-package]` | 1–7, as far as the PC allows (see [Build environments](#build-environments)) | `.out\release\` |
| [scripts/workflow-windows.bat](../scripts/workflow-windows.bat), `workflow-macos.sh`, `workflow-linux.sh` | the same builds, signed with your own certificate ([Local signed releases](#local-signed-releases)) | `.out\release\`, `.out/porting/` |
| `scripts/build-cli.bat`, `scripts/build-gui.bat` | the `x64` preset only | `.out\cli\x64\`, `.out\gui\x64\` (only the x64 host is embedded) |
| `scripts/build-examples.bat` | none: uses a `kompou.exe` that is built, or runs `build-cli.bat` | `.out\examples\` |
| [.github/workflows/release.yml](../.github/workflows/release.yml), from main, with the version, which calls release-windows.yml, release-macos.yml and release-linux.yml (each can also be started on its own) | 1–7 with `scripts\workflow-windows.bat`, signed, and the ARM64 checks; the [macOS and Linux](#macos-and-linux) packages, signed (Developer ID and notarization; GPG) ([releasing.md](releasing.md)) | the zips with `SHA256SUMS-windows.txt`, the `.dmg` with `SHA256SUMS-macos.txt`, the Linux packages with `SHA256SUMS-linux.txt`, in the release of the tag `v<version>` |

The version given to the release workflows must match `project(VERSION)` in `CMakeLists.txt` of the
commit they build. When the tag `v<version>` exists, they build the tag's commit again. Otherwise they
build the commit of the draft release `v<version>` when an earlier run made one, else main; the draft is
published, which creates the tag, when the files of all three OSes are on it ([releasing.md](releasing.md)
describes the order and the signing secrets).

To change the version, run [scripts/bump-version.bat](../scripts/bump-version.bat) `major|minor|patch|x.y.z [--dry-run]`
at the repository root, or [scripts/bump-version.sh](../scripts/bump-version.sh) with the same arguments on macOS and
Linux (with no argument either prints the current version). It rewrites only
`project(VERSION)`; the code's `KOMPOU_VERSION`, the CA host's version resource and the zip names
follow from it. It refuses a version that is not higher than the current one or whose tag
`v<version>` already exists, and it neither commits nor tags.

Before a release, re-check the facts of
[extras/vcredist/knowledge/vcredist.json](../extras/vcredist/knowledge/vcredist.json) against their
sources (the package links, the winget identifiers, the build tools' folders, the exit codes) and
update `checkedOn`; `vcruntime.ts` names the date of the knowledge (`ctest -R extras.vcredist`
checks that they agree).

## macOS and Linux

The macOS and Linux builds ([platforms.md](platforms.md)) are defined in [porting/](../porting/README.md), apart from
the Windows build: `porting/<os>/rust` is the CMake entry (presets `macos-rust`, `macos-universal`, `linux-rust`), and
the root's sources are compiled with the porting layer. They embed the custom action hosts that the Windows build
makes (`-DKOMPOU_CAHOST_X64`, `_X86`, `_ARM64`), so the hosts in every package come from MSVC.

![The custom action hosts in the macOS and Linux builds: built first without them, then configured again with them](images/cahost-embedding.svg)

| File | Contents |
| ---- | -------- |
| `kompou-<version>-macos-universal.dmg` | a disk image (signed, notarized and stapled) with the folder of the package: `bin/kompou` and `bin/esbuild` (arm64 and x86_64 in one binary, macOS 11 or later), `kompou-gui.app`, `msi.d.ts`, `signing.schema.json`, `README.md`, `LICENSE`, `docs/`, `examples/`, `practices/`, `licenses/`, `sbom.spdx.json`, and `extras/` with [tart-e2e](../extras/tart-e2e/README.md) |
| `kompou-<version>-linux-x64.tar.gz` | `bin/kompou` (statically linked with musl) and `bin/esbuild` for x64, and the same files without `kompou-gui.app` and `extras/` |
| `kompou-<version>-linux-arm64.tar.gz` | the same for Arm64 |
| `kompou-<version>-linux-x64-gui.tar.gz`, `-linux-arm64-gui.tar.gz` | `bin/kompou`, `bin/kompou-gui` and `bin/esbuild` built with glibc, linking the system's GTK 3 and WebKitGTK 4.1; `share/` with the desktop file and the icons, and the same files |
| `kompou_<version>_amd64.deb`, `_arm64.deb` | the same programs for Debian and Ubuntu: `/usr/lib/kompou/`, `kompou` and `kompou-gui` in `/usr/bin`, the documentation in `/usr/share/doc/kompou/`, and the examples, the practices, `msi.d.ts` and `signing.schema.json` in `/usr/share/kompou/` |
| `kompou-<version>-1.x86_64.rpm`, `-1.aarch64.rpm` | the same for Fedora, with the license texts in `/usr/share/licenses/kompou/` (with a GPG signature inside when the key is set) |
| `SHA256SUMS-macos.txt`, `SHA256SUMS-linux.txt` | SHA-256 of these packages (with `.asc` GPG signatures of the Linux ones when the key is set) |

[.github/workflows/release-macos.yml](../.github/workflows/release-macos.yml) and
[release-linux.yml](../.github/workflows/release-linux.yml) build them, called by release.yml with the Windows zips
or started on their own ([releasing.md](releasing.md#the-jobs)). The job `cahosts` ([cahosts.yml](../.github/workflows/cahosts.yml))
builds the three custom action hosts on `windows-latest` and checks the tables that Kompou takes from Windows
against Windows, while the other jobs build:

- `macos` (release-macos.yml) builds, signs and notarizes on macOS.
- `linux`, `linux-gui`, `linux-deb`, `linux-rpm` and `linux-sign` (release-linux.yml) build and package on Linux x64 and
  Arm64: in Alpine, and the `-gui`, `.deb` and `.rpm` packages on Ubuntu 22.04, the oldest system they are for. They install
  and run the `.deb` on newer Ubuntu and Debian and the `.rpm` on Fedora, and sign with GPG.

Both package with [porting/common/tools/package.mjs](../porting/common/tools/package.mjs), which also writes
`SHA256SUMS-macos.txt` or `SHA256SUMS-linux.txt` (the names of the release, locally too). The esbuild of each package
is the version that `package.json` pins, checked against the integrity of `package-lock.json` as for the zips.
[.github/workflows/test.yml](../.github/workflows/test.yml) builds and tests the macOS and Linux entries, and its
[cross test](#the-cross-test) compares their packages with those of `kompou.exe`.
[.github/workflows/macos-pkg.yml](../.github/workflows/macos-pkg.yml) checks the `.pkg` and `.dmg` files of the macOS targets: built
by the `kompou` of every system and CPU that has a release, compared, read by other readers, and installed with macOS Installer
([macos.md](macos.md#how-the-packages-are-checked)).
[.github/workflows/macos-import.yml](../.github/workflows/macos-import.yml) builds `kompou` with the experimental `KOMPOU_MACOS_IMPORT` and
tests it on Windows, macOS and Linux. No other workflow calls it, and a release does not need it.
[.github/workflows/linux-pkg.yml](../.github/workflows/linux-pkg.yml) does so for the `.deb` and `.rpm` files of the experimental Linux
targets, with a `kompou` built with `KOMPOU_LINUX_TARGETS`, and installs them on the distributions
([linux.md](linux.md#working-on-the-linux-targets)). No other workflow calls it, and a release does not need it.

## Local signed releases

The release workflows sign with the project's secrets on GitHub. To build, sign and package on your own machine,
with your own certificate, there is one script per OS:

| Script | Steps | Output |
| ------ | ----- | ------ |
| [scripts/workflow-windows.bat](../scripts/workflow-windows.bat) | `build` ([build-release.bat](../scripts/build-release.bat) `--no-package`), `sign` (signtool on copies of `kompou.exe` and `kompou-gui.exe` in `.out\workflow\signed\<arch>\`; the build tree keeps the unsigned ones), `package` ([package-release.ps1](../tools/package-release.ps1) `-SignedDir`), `verify` (the signatures inside each zip, `SHA256SUMS-windows.txt`) | `.out\release\` |
| [scripts/workflow-macos.sh](../scripts/workflow-macos.sh) | `build` (`porting/build.sh macos-universal`), `package` (package.mjs: Developer ID signature, notarization, stapled ticket, then the same for the `.dmg`), `verify` (codesign, stapler, spctl) | `.out/porting/` |
| [scripts/workflow-linux.sh](../scripts/workflow-linux.sh) | `build` (`porting/build.sh linux-rust`), `package` (the `-gui` tar.gz, the `.deb` and the `.rpm`; not the static tar.gz, which release-linux.yml builds in Alpine), `sign` (GPG: the `.rpm` with rpmsign, then `<file>.asc` for `SHA256SUMS-linux.txt` and each package), `verify` | `.out/porting/` |

The certificates and passwords are in `.secrets/workflow.json` at the repository root. The `.secrets/` folder is
ignored by git, and the scripts refuse a settings file that git would track. `--init` makes it from
[scripts/workflow/settings.example.json](../scripts/workflow/settings.example.json), with the block of your OS only
(it never overwrites the file); then replace the example values with yours:

```console
> scripts\workflow-windows.bat --init
$ sh scripts/workflow-macos.sh --init
$ sh scripts/workflow-linux.sh --init
```

The Windows block, for example:

```json
{
  "windows": {
    "pfx": "codesign.pfx",
    "pfxPassword": "...",
    "timestampUrls": ["http://timestamp.digicert.com", "http://timestamp.sectigo.com"]
  }
}
```

- Relative paths are relative to the settings file, so the `.pfx` (or the `.p8` key, or the CA hosts) can sit next to
  it in `.secrets/`.
- A password can be written in the file, or kept in an environment variable whose name is given with the key plus
  `Env` (`"pfxPasswordEnv": "CODESIGN_PFX_PASSWORD"`).
- Passwords are shown as `***` on the screen and in the log.
- Unknown keys are errors.
- Windows: the certificate is a `.pfx` file (`pfx`), a certificate in the store (`certThumbprint`, for a hardware
  token), or signtool arguments of your own (`signtoolArgs`, for Azure Artifact Signing's `/dlib`).
- macOS: the Developer ID certificate must be in a keychain. Notarization uses an Apple ID with an app-specific password
  (`notaryAppleId`, `notaryTeamId`, `notaryPassword`), an App Store Connect API key (`notaryKey`), or a profile of
  `xcrun notarytool store-credentials` (`notaryKeychainProfile`).
- Linux: the `.rpm` needs `rpmbuild` and `rpmsign` (Debian and Ubuntu: the package `rpm`), the `.deb` needs `dpkg-dev`;
  `"rpm": false` or `"deb": false` leaves one out. `rpmPackager` and `debMaintainer` are the contact in each.
- macOS and Linux need the three custom action hosts of a Windows build (`cahostDir`, or `--cahost-dir`). Without a
  Windows PC, `--fetch-cahosts` downloads them into `cahostDir` (default `.secrets/cahost/`) and stops. It takes the
  newest artifact `cahost` (test.yml and the release workflows make it) from a branch of the repository itself whose
  hosts are of this version. It needs a token: `GH_TOKEN` or `GITHUB_TOKEN` (a fine-grained token with
  "Actions: read" is enough), or the GitHub CLI signed in.

```console
> scripts\workflow-windows.bat --doctor             checks the tools, the certificate and its password, and stops
> scripts\workflow-windows.bat                      every step
> scripts\workflow-windows.bat --skip build         sign, package and verify the last build again
> scripts\workflow-windows.bat --no-sign            unsigned zips, as build-release.bat makes them
$ sh scripts/workflow-macos.sh --help               the steps and every option
```

A check of the tools and the settings runs before the steps, so a missing or wrong password stops the run before
the build, not after it. The log of each run is `.out/workflow/logs/workflow-<os>-<date>-<time>.log`: every
command, its environment variables (names only) and its output.

What is not signed here:

- The custom action hosts: Kompou writes the custom action scripts into its host when it builds a package, which
  invalidates any signature, and signs the host then when the package is signed ([signing.md](signing.md)).
- `esbuild.exe`: it is esbuild's own program, packaged as npm installed it.
- The `.deb` and the `.tar.gz` themselves: their `.asc` signatures are detached. The `.rpm` is signed.
