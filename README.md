<h1><img src="docs/images/logo/kompou-banner.svg" width="100%" alt="Kompou"></h1>

**English** | [日本語](README.ja.md) | [简体中文](README.zh-CN.md)

> **Disclaimer:** Kompou is an independent open-source project. It is not affiliated with,
> endorsed by, or sponsored by Microsoft Corporation or Micro-Star International Co., Ltd.
> "MSI" here refers only to the Windows Installer package file format (`.msi`).
>
> 本プロジェクトは独立したオープンソースプロジェクトであり、Microsoft Corporation および
> Micro-Star International Co., Ltd. とは一切関係ありません。

Build Windows Installer (`.msi`) packages from a TypeScript definition, and from the same definition
the macOS installer package (`.pkg`) and disk image (`.dmg`) of the product.

```ts
// installer.ts
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "My App",
    manufacturer: "My Company",
    version: "1.0.0",
    upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}",
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "My App" },
  },
  features: { Main: { title: "My App" } },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "bin/myapp.exe" },
  },
});
```

```console
> kompou build installer.ts --validate
built installer.msi (1 components, 1 files)
ICE validation: 0 error(s), 0 warning(s)
```

## What it is

- **One command-line tool**, `kompou.exe` (C++20, statically linked), plus an optional desktop app. It writes the database with the
  Windows Installer API (`msi.dll`) and the cabinet with `cabinet.dll`, both of which ship with Windows.
- **MSI first.** Every key in a definition maps 1:1 to a Windows Installer table
  (`directories` → Directory, `components` → Component, `registry` → Registry, …), and the names in
  the type definitions match the Windows Installer reference.
- **Covers the usual installer work with tables:** files (with versions and hashes), registry,
  shortcuts, environment variables, Windows services, file associations, COM classes, .ini files,
  and searches of the target machine (AppSearch). Packages can target x64, x86 and ARM64.
- **Escape hatch.** `product.table("AnyTable").add({...})` writes rows into any standard table
  (typed from the schema) or into your own custom tables.
- **Declarative by default.** Script custom actions are opt-in. When a script looks like something a
  standard table already does (registry, files, shortcuts, environment, services, …), `kompou build`
  warns you.
- **Safe defaults.** Component GUIDs are derived from what each component installs, so they stay
  stable across versions. Each component gets one key path, sequence numbers are assigned for you,
  8.3 short names are generated, and major upgrades (the Upgrade table) are on by default.
- **Diagnostics you can act on.** Every error states what is wrong and how to fix it, including ICE
  validation results: `kompou build --validate` runs the ICE rules (`darice.cub` from the
  Windows SDK).
- **Release checks.** `kompou diff old.msi new.msi` and `kompou build --baseline old.msi` compare a
  package with the previous release and flag broken upgrades (UpgradeCode, version, component
  rules).
- **Code signing.** `kompou build --signing signing.json` signs the programs and scripts the package
  installs, the custom action host, the external cabinets and the package, in that order, then
  checks every signature. jsign, signtool or any command signs; secrets stay in environment
  variables ([code signing](#code-signing)).
- **Moving from another tool.** `kompou import product.msi` turns a released package into a
  definition plus its files, keeping the UpgradeCode, ProductCode and component GUIDs; rebuilt, it
  matches the original row for row ([migration guide](docs/migration.md)).
- **Built for tools and AI agents too.** You get strict type definitions
  ([types/msi.d.ts](types/msi.d.ts)), JSON diagnostics (`--json-diagnostics`), a JSON dump of every
  table (`--dump-tables`), short samples, and [docs/llms.txt](docs/llms.txt).
- **Tools for packages you already have.** `kompou validate` runs the ICE rules on any `.msi`,
  `kompou dump` writes its tables as JSON, `kompou strings` writes a strings file to translate the
  dialogs, and `kompou guid` prints new GUIDs ([command line](docs/cli.md)).
- **Installer dialogs.** `ui: { dialogs: "setupType" }` adds a complete wizard (welcome, license,
  folder or features, progress, finish, change/repair/remove) in English or Japanese, with your
  own bitmaps and texts, and pages of your own (`ui.pages`: edit boxes, check boxes, choices). Other languages come from a strings file: one package per language with
  `--culture` ([localization](docs/localization.md)). `kompou preview` draws the dialogs as SVG without installing anything.
- **macOS packages from the same definition.** `kompou build --target pkg` writes a macOS installer
  package (a package and a choice per feature) with its uninstaller, which macOS does not have, and
  `--target dmg` a disk image with both. An upgrade keeps the features that are installed and removes
  those that were dropped ([upgrades](docs/macos-upgrades.md)); `target()` picks what differs. Kompou writes them itself, so
  they build the same bytes on Windows, macOS and Linux, and `--signing` signs and notarizes them ([macOS packages](docs/macos.md)). The releases
  have this from v1.3.0.
- **Desktop app.** `kompou-gui.exe` has an Editor (edit, build a `.msi`, `.pkg` or `.dmg`,
  jump to diagnostics) and a Previewer that shows what any `.msi` would do to this PC: files, registry, shortcuts, services,
  custom actions, sequences, dialogs and what stays after uninstall, without installing it.
  `kompou inspect` writes the same report as JSON.
- **Examples and practices to start from.** Nine complete [example projects](examples/README.md), and
  practices: how a kind of product is installed, with the source of every fact. `kompou init --practice
  audio-plugin` writes the `installer.ts` of an audio plug-in (VST3, CLAP, AAX, LV2) from your
  answers, and `--practice audio-plugin-macos` one for macOS (VST3, Audio Unit, CLAP, AAX, LV2)
  ([practices](docs/practices.md)).

Out of scope: bundles (bootstrappers), merge modules, patches, transforms and embedded UI handlers
([what to do instead](docs/cookbook.md#what-kompou-does-not-build)).

<p align="center">
<img src="docs/images/ui/setup-type/SetupTypeDlg.svg" width="380" alt="Setup type page of the setupType dialog set">
<img src="docs/images/ui/scope/ScopeDlg.svg" width="380" alt="Scope page of the scope dialog set">
</p>

## How it works

![kompou build pipeline](docs/images/pipeline.svg)

## Getting started

![Your first package: create, describe, build, check, install, ship](docs/images/getting-started.svg)

Requirements: Windows 10/11 on x64, x86 or Arm64. Node.js is not needed. ICE validation needs the
Windows SDK (only its `MsiVal2` package).

Install it with one line. Each script puts the release for your system in your user folder and adds
`kompou` to PATH, without administrator rights ([docs/install.md](docs/install.md)):

```sh
# Windows (PowerShell)
irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex
# macOS and Linux
curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh
```

Or get `kompou.exe` from a GitHub release yourself, in the zip for your Windows: `kompou-<version>-win-x64.zip`,
`kompou-<version>-win-x86.zip` (32-bit Windows) or `kompou-<version>-win-arm64.zip`. Each one builds
packages for x64, x86 and ARM64 ([which zip for which Windows](docs/build.md#user-environments)).
The zip also contains `kompou-gui.exe` and [esbuild](https://esbuild.github.io/)'s `esbuild.exe`.
Kompou uses esbuild to compile `.ts` definitions, and finds the copy in its own folder. Keep the
three files together. The zip's `examples` folder has the packages of [examples/](examples/), ready
to build from the zip's folder: `kompou build examples/hello/installer.ts --validate`.
`examples\build-all.bat [--validate]` builds all of them into `examples\out\`.
To try a package on a clean Windows, drop it on `extras\sandbox-e2e\try-sandbox-e2e.bat`: it
installs, checks and uninstalls the package in a disposable Windows Sandbox and lists leftovers
(Windows 11 22H2 or later, Pro, Enterprise or Education; [extras/sandbox-e2e](extras/sandbox-e2e/README.md)).
For programs built with Visual C++, drop them on `extras\vcredist\find-dependency.bat`: it tells
which Visual C++ runtime they need and how to deliver it with your package
([extras/vcredist](extras/vcredist/README.md)).

```console
> kompou init my-installer
> cd my-installer
> kompou build --validate
> msiexec /i installer.msi /l*v install.log
```

With Node.js you can also run `npm install` in the project: the `package.json` that `kompou init`
writes pins esbuild in the project and adds a type check (`npm run typecheck`).

**macOS and Linux** (secondary platforms): `kompou` also runs on macOS 11 or later (Apple silicon and
Intel, with `kompou-gui.app`) and on Linux x64 and Arm64, from `kompou-<version>-macos-universal.dmg`,
`kompou-<version>-linux-x64.tar.gz` and `kompou-<version>-linux-arm64.tar.gz`; with `kompou-gui` on Linux, from the
`-gui` packages, the `.deb` packages for Debian and Ubuntu, or the `.rpm` packages for Fedora. It builds the same
packages from the same definitions. On macOS, build the project of `kompou init` with
`kompou build --target pkg`. ICE validation (`--validate`) and installing need Windows, and a
few other things differ: see [docs/platforms.md](docs/platforms.md).

![The kompou commands and what they read and write](docs/images/commands.svg)

- [docs/install.md](docs/install.md): installing Kompou with one line, on Windows, macOS and Linux
- [docs/getting-started.md](docs/getting-started.md): first package, step by step
- [docs/definition.md](docs/definition.md): every key of `defineProduct` and the table it maps to
- [docs/cookbook.md](docs/cookbook.md): recipes for common products (desktop application, service, COM server, per-user, multi-feature, VC++ runtime, conditions, shared components)
- [docs/ui.md](docs/ui.md): installer dialogs (dialog sets, branding, texts, preview)
- [docs/localization.md](docs/localization.md): packages in other languages, from strings files
- [docs/custom-actions.md](docs/custom-actions.md): JavaScript custom actions (immediate, deferred, rollback)
- [docs/cli.md](docs/cli.md): command-line reference
- [docs/signing.md](docs/signing.md): code signing (what is signed, signing.json, CI)
- [docs/macos.md](docs/macos.md): macOS installer packages and disk images from the same definition (`--target pkg`, `--target dmg`)
- [docs/macos-upgrades.md](docs/macos-upgrades.md): how a `.pkg` upgrades a product, with pictures, compared with `.msi` and `.deb`
- [docs/uninstall.md](docs/uninstall.md): which package formats Windows, macOS and Linux can uninstall, and what stays
- [docs/releasing.md](docs/releasing.md): how Kompou itself is released and signed (the release workflows and their secrets)
- [docs/gui.md](docs/gui.md): the desktop app (Editor and Previewer)
- [docs/practices.md](docs/practices.md): practices, and an `installer.ts` made from one (audio plug-ins, your own)
- [docs/diagnostics.md](docs/diagnostics.md): error codes, lint rules and the ICE validation policy
- [docs/migration.md](docs/migration.md): moving a released product from another tool to Kompou
- [docs/compatibility.md](docs/compatibility.md): what stays compatible in 1.x and what is deprecated
- [docs/security.md](docs/security.md): the security model of custom actions and native actions,
  signing, and the SBOM; [SECURITY.md](SECURITY.md) for reporting vulnerabilities
- [docs/architecture.md](docs/architecture.md): how Kompou works inside, and its design decisions
- [docs/build.md](docs/build.md): build and user environments, presets, release files, the tests and the cross test
- [docs/platforms.md](docs/platforms.md): Kompou on macOS and Linux, and what differs from Windows
- [docs/llms.txt](docs/llms.txt): a compact summary for AI agents and other tools
- [docs/samples/](docs/samples/): short, buildable samples
- [examples/](examples/README.md): complete sample projects and what each one shows, including the
  [dialog showcase](examples/ui-showcase/README.md)
- [extras/sandbox-e2e](extras/sandbox-e2e/README.md): install, check and uninstall a package in Windows Sandbox
- [extras/tart-e2e](extras/tart-e2e/README.md): install, check and uninstall a `.pkg` or `.dmg` in a macOS VM
- [extras/vcredist](extras/vcredist/README.md): find which Visual C++ runtime a program needs, and deliver it

## Start from an example or a practice

**Examples.** [examples/](examples/README.md) has nine complete projects, from `hello` (one file) to
`full` (most features), `localized-msi` (one `.msi` per language), `localized-pkg` (one `.pkg` in three languages) and `ui-showcase` (every dialog set).
`hello`, `desktop-app` and `audio-plugin` build a `.msi`, a `.pkg` and a `.dmg` from one definition.
Build them as they are, or copy one and change it. In kompou-gui, the **Examples** menu copies one to
`Documents\Kompou Examples` and opens it.

![The examples and what each one shows](docs/images/examples-catalog.svg)

**Practices.** A practice says how a kind of product is installed on Windows or on macOS, with the source
of every fact. From a practice and your answers, `kompou init --practice` writes the `installer.ts` of
your product, with each folder and the facts behind it as comments. Kompou comes with the practices for
audio plug-ins on Windows (VST3, CLAP, AAX, LV2) and on macOS (VST3, Audio Unit, CLAP, AAX, LV2), and you
can add your own ([docs/practices.md](docs/practices.md)).

```console
> kompou practices
> kompou init my-plugin --practice audio-plugin --set "vendor=My Company" --set "plugin=My Plug-in" --set formats=vst3,clap
> cd my-plugin
> kompou build --validate
```

In kompou-gui: **Practices** › **New installer…**.

![A practice and your answers make an installer.ts; kompou build makes the package](docs/images/practices-overview.svg)

## Code signing

What to sign is part of the definition; who signs is in `signing.json`, given with `--signing`.
Without `--signing` the same definition builds an unsigned package.

```ts
export default defineProduct({
  // ...
  signing: { description: "My App", url: "https://example.com", exclude: ["vendor/**"] },
});
```

```console
> kompou build --signing signing.json --dry-run     (the plan: what is signed, and why the rest is not)
> kompou build --signing signing.json
```

Kompou copies the PE files (found by their headers) and scripts (`.ps1`, `.psm1`, `.psd1`, `.vbs`,
`.wsf`) of the File and Binary tables into a staging folder, signs the copies (files signed already
are kept as they are, by default), builds the package from them, signs the external cabinets and
the package, and checks that nothing in the package is left unsigned. The input files are never
changed. signing.json holds no secrets: only the names of the environment variables that hold them,
and their values are masked in the output. The three usual setups, all with
[jsign](https://ebourg.github.io/jsign/) (Java 8 or later):

**A PFX file** (local builds):

```json
{
  "signer": "jsign",
  "jsign": { "jar": "C:/tools/jsign-7.6.jar" },
  "keystore": { "type": "pkcs12", "file": "C:/secure/codesign.pfx", "passwordEnv": "CODESIGN_PFX_PASSWORD" },
  "timestamp": { "urls": ["http://timestamp.digicert.com", "http://timestamp.sectigo.com"] }
}
```

**Azure Artifact Signing** (the token from
`az account get-access-token --resource https://codesigning.azure.net --query accessToken -o tsv`):

```json
{
  "signer": "jsign",
  "jsign": { "jar": "tools/jsign-7.6.jar" },
  "keystore": {
    "type": "artifactSigning",
    "endpoint": "weu.codesigning.azure.net",
    "account": "contoso-signing",
    "profile": "contoso-public",
    "accessTokenEnv": "AZURE_CODESIGNING_TOKEN"
  },
  "timestamp": { "urls": ["http://timestamp.acs.microsoft.com"] }
}
```

**SSL.com eSigner**:

```json
{
  "signer": "jsign",
  "jsign": { "jar": "tools/jsign-7.6.jar" },
  "keystore": {
    "type": "esigner",
    "credentialId": "8b072e22-7685-4771-b5c6-48e46614915f",
    "usernameEnv": "ES_USERNAME",
    "passwordEnv": "ES_PASSWORD",
    "totpSecretEnv": "ES_TOTP_SECRET"
  },
  "timestamp": { "urls": ["http://ts.ssl.com"] }
}
```

signtool (a PFX, the certificate store, or Artifact Signing with Microsoft's dlib) and any other
signing command work too. For CI, `kompou stage` and `kompou sign --stage payload|msi` split the
build so that the job holding the credentials runs only the signing. See
[docs/signing.md](docs/signing.md).

## Building from source

Requirements: Visual Studio 2022 (MSVC, C++ desktop workload), CMake ≥ 3.25, Node.js (for esbuild
and the type checks). The C++ dependencies, choc (which includes QuickJS) and miniz, are downloaded
by CMake. The x86 tree also downloads the WebView2 SDK, for the WebView2 loader of the 32-bit
`kompou-gui.exe` ([cmake/Dependencies.cmake](cmake/Dependencies.cmake)).

```console
> npm ci
> cmake --preset x64
> cmake --build --preset x64-release
> ctest --preset x64-release
> npm run typecheck
```

`scripts/build-cli.bat` runs the two CMake steps and copies `kompou.exe` to `.out/cli/x64/`, with
`esbuild.exe` and its license from `node_modules` next to it (kompou uses it when a project has no
esbuild of its own).
`scripts/build-examples.bat` builds every package in [examples/](examples/) with ICE validation and copies
them to `.out/examples/<platform>/` (and runs `npm ci` when `node_modules` is missing). It uses a
`kompou.exe` that is already built under `build/<arch>/src/Release/`, whichever of x64, x86 and
arm64 this PC runs (its own first), and runs `scripts/build-cli.bat` only when there is none; it does not
rebuild one it finds. `scripts/build-gui.bat` builds `kompou-gui.exe` and copies it to `.out/gui/x64/`.

The tool is `build/x64/src/Release/kompou.exe`. The custom action host DLL is built at the same time
and embedded in `kompou.exe`. To embed the x86 and ARM64 hosts too (needs the MSVC ARM64 build
tools), build them first:

```console
> cmake --preset x86 && cmake --build --preset x86-release
> cmake --preset arm64 && cmake --build --preset arm64-release
> cmake --preset x64-all-hosts && cmake --build --preset x64-all-hosts-release
```

The x86 and ARM64 `kompou.exe` and `kompou-gui.exe` come from the `build/x86` and `build/arm64`
trees, after the x64 build above (they embed its x64 host): `build/<arch>/src/Release/`.

```console
> cmake --preset x86-all-hosts && cmake --build --preset x86-all-hosts-release
> ctest --preset x86-all-hosts-release
> cmake --preset arm64-all-hosts && cmake --build --preset arm64-all-hosts-release
```

`ctest --preset arm64-all-hosts-release` runs the ARM64 tests on an Arm64 PC.

Releases are built by `.github/workflows/release.yml`, started by hand (Actions tab → Release →
Run workflow, with the version). It calls `release-windows.yml`, `release-macos.yml` and
`release-linux.yml`, which can also be started on their own to make one OS again; the draft release is
published, and the `v<version>` tag created, when the files of all three are on it
([docs/releasing.md](docs/releasing.md)).
`scripts/build-release.bat` makes the same files locally in `.out/release/`: `kompou-<version>-win-x64.zip`,
`-win-x86.zip` and `-win-arm64.zip` (each with the `esbuild.exe` for its CPU) and
`SHA256SUMS-windows.txt`. It runs `npm ci` when `node_modules` is missing, the type checks, the builds
above, the tests this PC can run (`--skip-tests` skips them; `--install-tests` adds
[tests/security/tamper.ps1](tests/security/tamper.ps1), which installs and uninstalls test packages) and
[tools/package-release.ps1](tools/package-release.ps1), the packaging script that the workflow
runs too. What it makes depends on the PC (an x64 PC without the MSVC ARM64 build tools makes no
ARM64 zip, for example); [docs/build.md](docs/build.md#build-environments) lists every case.
To sign them with your own certificate, `scripts/workflow-windows.bat` builds, signs and packages in one run
(`scripts/workflow-macos.sh` and `scripts/workflow-linux.sh` for the other packages), with the certificate and
passwords kept in `.secrets/workflow.json`, which git ignores ([docs/build.md](docs/build.md#local-signed-releases)).

The macOS and Linux builds come from [porting/](porting/README.md) and leave the Windows build above
unchanged; [docs/platforms.md](docs/platforms.md#building-from-source) shows how to build them.

## License

- Kompou (the tool, the type definitions and the samples): [MIT](LICENSE)
- The custom action host DLL that is embedded in packages using script custom actions or native
  actions (`cahost/`): [0BSD](cahost/LICENSE), so the packages you ship carry no attribution requirement
  from Kompou. The licenses of the code it includes, QuickJS (MIT) and choc (ISC), are stored as
  resources inside the DLL.
- The product page in `site/` (its design, text, pictures, styles and scripts): not under the MIT
  License; © COCOTONE, Inc., all rights reserved. See [site/LICENSE.txt](site/LICENSE.txt).
- The wordmark of the logo is drawn from the outlines of [Inter](https://rsms.me/inter/) SemiBold
  ([SIL Open Font License 1.1](https://openfontlicense.org)); see
  [docs/images/logo/outline-font.py](docs/images/logo/outline-font.py).
