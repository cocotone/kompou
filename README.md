<h1><img src="docs/images/logo/kompou-banner.svg" width="100%" alt="Kompou"></h1>

**English** | [日本語](README.ja.md) | [简体中文](README.zh-CN.md)

Kompou builds the installers of your product from one TypeScript file: a `.msi` for Windows, a `.pkg` and a `.dmg`
for macOS. It is a command-line tool with an optional desktop app, `kompou-gui`, and it runs on Windows, macOS and Linux.
Packages for Linux, a `.deb` and an `.rpm`, are [experimental](docs/linux.md): the releases do not build them.

## Quick start

**1. Install Kompou.** The script puts it into your user folder, without administrator rights, sudo or Node.js.

Windows (PowerShell):

```powershell
irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex
```

macOS and Linux:

```sh
curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh
```

Or with a package manager. On Windows, winget:

```powershell
winget install --id COCOTONE.Kompou
```

On macOS (with `kompou-gui`) and Linux (the command only), [Homebrew](https://brew.sh/):

```sh
brew install --cask cocotone/tap/kompou
```

**2. Open a new terminal and build a package.**

```sh
kompou init my-installer
cd my-installer
kompou build                # installer.msi, for Windows
kompou build --target pkg   # installer.pkg and its uninstaller, for macOS
```

Every build works on all three systems. The package installs one text file: open `installer.ts` and put your own
product in its place. [Getting started](docs/getting-started.md) goes on from here, up to the second release.

[docs/install.md](docs/install.md) says what the scripts do, and how to pin a version in CI, update and uninstall.
It also covers installing without them: winget, Homebrew, the `.zip`, `.dmg` and `.tar.gz` files, and the `.deb` and
`.rpm` packages.

## Installer as Code

Of the programs you ship, the installer is the first one a user runs. Yet only a few people on a team know how it works. Few can
review a change to it, and few can fix it when it breaks. Its mistakes tend to show up late, when an upgrade fails on a
user's computer.

We believe an installer is part of the product's code. It should be written, reviewed, tested and built in CI like the
rest. That is why we make Kompou.

Our aim is that whoever writes the product can write its installer too: without being an expert in Windows Installer,
alone, in a team or with a coding agent.

This is what we hold to while making it:

- **Nothing is hidden.** Open `installer.ts` to see what is installed where. It lives in Git next to the product's source
  code, and `kompou-gui` edits that same file. Every table of the finished `.msi` can be read as JSON.
- **Describe the result, not the steps.** You write what gets installed on the user's computer, and the system's own
  installer does the work. Scripts are there for what it cannot do.
- **Find mistakes before users do.** Kompou checks the definition, the package and the upgrade from the last release.
  Every error says what is wrong and how to fix it.
- **Do not leave installed users behind.** The ids that upgrades depend on stay the same from version to version. A
  `.msi` made with another tool keeps its ids when it moves to Kompou, so Kompou can deliver the next version.
- **Share the know-how.** Where a plug-in belongs, or how a runtime is delivered, is written down with its sources, in a
  form that people and coding agents can both use.

## How it works

![One installer.ts and your files go into kompou build, which writes a .msi, a .pkg and a .dmg, and as an experiment a .deb and an .rpm](docs/images/overview.svg)

You describe what to install, and Kompou writes the package. This definition installs one program into Program Files:

```ts
// installer.ts
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "My App",
    manufacturer: "My Company",
    version: "1.0.0",
    upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}", // from `kompou guid`; never change it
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

- **The keys are the tables of Windows Installer.** `directories` fills Directory, `components` fills Component,
  `registry` fills Registry. What you know from the Windows Installer reference applies, and
  `product.table("AnyTable")` reaches the tables that have no key of their own.
- **Upgrades work without extra settings.** Component GUIDs stay the same from version to version, and a new version
  replaces the old one.
- **One definition can serve every system.** `target()` tells which package is being built, so that folders and files
  can differ: [examples/desktop-app](examples/desktop-app/installer.ts) installs a program with a Start menu
  shortcut on Windows, an `.app` on macOS, and a program with an entry in the menu on Linux.

## What do you want to do?

| | With | Read |
| --- | --- | --- |
| **Describe the product** | | |
| Install files, registry keys, shortcuts, services, file types | `defineProduct()` | [definition.md](docs/definition.md), [cookbook.md](docs/cookbook.md) |
| Build for macOS | `--target pkg`, `--target dmg` | [macos.md](docs/macos.md) |
| Build for Linux (experimental) | `--target deb`, `--target rpm`, in a `kompou` you build with `KOMPOU_LINUX_TARGETS` | [linux.md](docs/linux.md) |
| Show installer dialogs | `ui: { dialogs: "setupType" }` | [ui.md](docs/ui.md) |
| Ship in several languages | `--culture ja-JP,en-US` | [localization.md](docs/localization.md) |
| Run your own code during the installation | JavaScript custom actions | [custom-actions.md](docs/custom-actions.md) |
| **Start from something that exists** | | |
| Copy a complete project | nine examples | [examples/](examples/README.md) |
| Package an audio plug-in (VST3, CLAP, AAX, LV2, Audio Unit) | `kompou init --practice` | [practices.md](docs/practices.md) |
| Move a released `.msi` from another tool | `kompou import` | [migration.md](docs/migration.md) |
| **Check and release** | | |
| Run the ICE rules of the Windows SDK | `kompou build --validate` | [diagnostics.md](docs/diagnostics.md) |
| Find a broken upgrade before your users do | `kompou build --baseline old.msi` | [cli.md](docs/cli.md#build) |
| See what a `.msi` does to a PC, without installing it | `kompou inspect`, `kompou-gui` | [gui.md](docs/gui.md) |
| Sign the files and the package (`.msi`, `.pkg`, `.dmg`), notarize for macOS | `kompou build --signing signing.json` | [signing.md](docs/signing.md) |
| Install and uninstall it in a clean Windows or macOS | `extras/` | [extras/](extras/README.md) |
| **Automate** | | |
| Let a coding agent write the definition | `llms.txt`, `--json-diagnostics` | [llms.txt](docs/llms.txt) |

[docs/README.md](docs/README.md) lists every page. The types in [types/msi.d.ts](types/msi.d.ts) describe the whole API.

Kompou does not build bundles (bootstrappers), merge modules, patches, transforms or embedded UI handlers. The cookbook
says [what to do instead](docs/cookbook.md#what-kompou-does-not-build).

## Installer dialogs

One line, `ui: { dialogs: "setupType" }`, adds a wizard from the welcome page to repair and removal, in English or
Japanese. Texts and bitmaps can be yours, and so can whole pages. `kompou preview` draws the pages as SVG, as here,
without installing anything.

<p align="center">
<img src="docs/images/ui/setup-type/SetupTypeDlg.svg" width="380" alt="Setup type page of the setupType dialog set">
<img src="docs/images/ui/scope/ScopeDlg.svg" width="380" alt="Scope page of the scope dialog set">
</p>

## Where it runs

Every system builds every package. What needs Windows Installer itself stays on Windows.

| | Windows 10, 11 | macOS 11 or later | Linux |
| --- | --- | --- | --- |
| CPU | x64, x86, Arm64 | Apple silicon, Intel | x64, Arm64 |
| Build `.msi`, `.pkg` and `.dmg` | yes | yes | yes |
| Build `.deb` and `.rpm` (experimental) | in a build from source | in a build from source | in a build from source |
| ICE validation (`--validate`) | yes, with the Windows SDK | no | no |
| Desktop app, `kompou-gui` | included | included | in the `-gui`, `.deb` and `.rpm` packages |

[docs/platforms.md](docs/platforms.md) lists the other differences.

## Building from source

On Windows, with Visual Studio 2022 (C++ desktop workload), CMake 3.25 or later and Node.js:

```console
> npm ci
> cmake --preset x64
> cmake --build --preset x64-release
> ctest --preset x64-release
```

On macOS and Linux, `sh porting/build.sh` builds and tests Kompou.
[docs/build.md](docs/build.md#building-from-source) has the other CPUs, the release files and the tests;
[docs/architecture.md](docs/architecture.md) explains how Kompou works inside.

To report a vulnerability, see [SECURITY.md](SECURITY.md).

## License

- Kompou (the tool, the type definitions and the samples): [MIT](LICENSE).
- The custom action host (`cahost/`): [0BSD](cahost/LICENSE). Kompou embeds this DLL in packages that use script custom
  actions or native actions, so the packages you ship carry no attribution requirement from Kompou. The DLL holds the
  licenses of the code it includes, QuickJS (MIT) and choc (ISC), as resources.
- The product page in `site/` (its design, text, pictures, styles and scripts): not under the MIT License;
  © COCOTONE, Inc., all rights reserved. See [site/LICENSE.txt](site/LICENSE.txt).
- The wordmark of the logo is drawn from the outlines of [Inter](https://rsms.me/inter/) SemiBold
  ([SIL Open Font License 1.1](https://openfontlicense.org)); see
  [docs/images/logo/outline-font.py](docs/images/logo/outline-font.py).

> **Disclaimer:** Kompou is an independent open-source project. It is not affiliated with,
> endorsed by, or sponsored by Microsoft Corporation or Micro-Star International Co., Ltd.
> "MSI" here refers only to the Windows Installer package file format (`.msi`).
>
> 本プロジェクトは独立したオープンソースプロジェクトであり、Microsoft Corporation および
> Micro-Star International Co., Ltd. とは一切関係ありません。
