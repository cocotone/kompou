# Kompou AI integration guide

Kompou is Installer as Code: you write the installer in TypeScript (installer.ts), then review, diff
and build it in CI like any other code.

This guide is for AI agents and the tools around them. It says when to use Kompou, how to install it,
and how to build a Windows Installer (.msi) package with it, step by step, until the build is clean.
The same installer.ts also builds the product's macOS installer package (.pkg) and disk image (.dmg).
For the full rules of installer.ts, read
[docs/llms.txt](https://raw.githubusercontent.com/cocotone/kompou/main/docs/llms.txt) and the types in
[types/msi.d.ts](https://raw.githubusercontent.com/cocotone/kompou/main/types/msi.d.ts).

Kompou is free and open source (MIT), made by COCOTONE, Inc. Version 1.4.3; 1.x keeps installer.ts files,
diagnostic codes, commands and derived GUIDs compatible. Kompou is not affiliated with Microsoft or
Micro-Star International. "MSI" means only the Windows Installer package format (.msi).

## When to use Kompou

Use it when the user wants:

- an .msi installer for a Windows program, written as code in TypeScript (JavaScript and JSON also work);
- to build the installer in CI, including on macOS or Linux runners;
- to move a product that already ships as an .msi built with another tool (WiX, InstallShield,
  Advanced Installer, msidb scripts) without breaking upgrades for installed users;
- a macOS installer package (.pkg) or disk image (.dmg) for the same product, from the same installer.ts,
  signed and notarized through a third-party signing tool (with rcodesign, also in a Windows or Linux
  CI job; see [Code signing](#code-signing));
- an installer for audio plug-ins (VST3, CLAP, AAX, LV2), using the bundled `audio-plugin` practice, or for
  macOS (VST3, Audio Unit, CLAP, AAX, LV2) with `audio-plugin-macos`;
- to see what an existing .msi installs, without installing it.

Do not use it for: setup.exe bundles or bootstrappers that chain prerequisites, patches (.msp),
transforms (.mst) or multi-language packages in one file, consuming merge modules (.msm), embedded UI
handlers, MSIX, or Linux packages. Kompou builds one .msi per product (per language).
Alternatives are in the
[cookbook](https://github.com/cocotone/kompou/blob/main/docs/cookbook.md#what-kompou-does-not-build).

## Install

No Node.js is needed, and the scripts need no administrator rights. The script puts the release for this system in the
user's folder and adds `kompou` to PATH.

```sh
# Windows (PowerShell)
irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex
# macOS and Linux
curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh
# or with winget, on Windows (with kompou-gui)
winget install --id COCOTONE.Kompou
# or with Homebrew, on macOS (with kompou-gui) and Linux (the command only)
brew install --cask cocotone/tap/kompou
```

Pin a version with the environment variable `KOMPOU_VERSION` for the scripts, or `--version 1.4.3` for winget (for
example in CI). winget reviews each version first, so a new release can reach it later than the scripts. The release zip holds
`kompou.exe`, `kompou-gui.exe` and `esbuild.exe`; keep them in the same folder. ICE validation needs the
`MsiVal2` package of Microsoft's Windows SDK, installed separately.

## Start a project

```console
> kompou init my-installer          # installer.ts, msi.d.ts, tsconfig.json, README.txt, package.json
> cd my-installer
> kompou build --validate          # --validate works on Windows only
> kompou build --target pkg        # the macOS package, from the same installer.ts
```

This installer.ts builds as every target (`msi`, `pkg`, `dmg`); `--target msi|pkg|dmg` on `init` writes one for a
single target. `kompou <command> --help` lists the options of a command.

From a practice (audio plug-ins):

```console
> kompou init my-plugin --practice audio-plugin --set "vendor=My Company" --set "plugin=My Plug-in" --set formats=vst3,clap,lv2 --set scope=perUser
```

When an answer is missing, `init` writes nothing, exits with code 2 and lists every parameter.

From a released package (migration):

```console
> kompou import "Example App 2.3.0.msi" -o installer/installer.ts
> kompou build installer/installer.ts -o rebuilt.msi
> kompou diff "Example App 2.3.0.msi" rebuilt.msi --no-upgrade-check
```

## The authoring loop

1. Write or change `installer.ts`. It ends in `export default defineProduct({...})` with
   `import { defineProduct } from "kompou"`.
2. Build with machine-readable diagnostics:
   `kompou build installer.ts --json-diagnostics`
3. Read each JSON line on stderr and apply its `fix`:
   ```json
   {"severity":"error","code":"KOMPOU0102","where":"definition.componets","message":"unknown key 'componets'","fix":"Did you mean 'components'?"}
   ```
   Errors stop the build (exit code 1). Warnings never fail a command, but read them: some say that a
   custom action does what a table can do, and how to declare it instead.
4. Repeat until there are no errors, then run the ICE rules on Windows: `kompou build --validate`.
5. Check the result instead of guessing:
   - `--dump-tables` writes every table of the package as JSON;
   - `kompou inspect app.msi -o report.json` describes what the package installs on this PC (resolved
     folders, registry, shortcuts, services, custom actions, what is left after uninstall), format
     `kompou-inspect/1`;
   - `kompou preview app.msi -o preview` draws every dialog as SVG.
6. Before a release, compare with the previous one: `kompou build --baseline previous.msi`.

## macOS packages (.pkg, .dmg)

Since 1.3.0, `kompou build --target pkg` writes a macOS installer package (a package and a choice per
feature) and `Uninstall <name>.pkg` next to it; `--target dmg` writes a disk image with both. The
default target is `msi`. Branch where the platforms differ with `target()`:

```ts
import { defineProduct, target } from "kompou";
const mac = target() !== "msi";
// directories: { INSTALLFOLDER: { parent: mac ? "MacApplicationSupportFolder" : "ProgramFiles64Folder", name: "My App" } }
// macos: { pkg: { identifier: "com.example.myapp", minimumSystemVersion: "13.0" } }
```

- `macos.pkg.identifier` is required for `pkg` and `dmg` (KOMPOU1700); never change it after a release.
- Windows folders and Windows-only declarations are errors in a macOS build (KOMPOU1704, KOMPOU1705);
  use the Mac... folders (MacApplicationsFolder, MacVST3Folder, ...).
- `--validate`, `--cub`, `--baseline`, `--dump-tables` and `--cahost` are for .msi only (KOMPOU0004).
- `--signing` has the signing tool named in signing.json sign the code, the .pkg and the .dmg with a
  Developer ID, and sends them to Apple's notary service when signing.json has `notarization`. With
  the `rcodesign` signer (a third-party tool, see [Code signing](#code-signing)) this works on Windows
  and Linux too.
- The packages are made for macOS 13 and later. Details:
  [docs/macos.md](https://github.com/cocotone/kompou/blob/main/docs/macos.md).

## Rules that matter most

- Required: `product: { name, manufacturer, version: "1.2.3", upgradeCode: "{GUID}" }`. Make the
  upgradeCode once with `kompou guid` and never change it. Do not set `productCode`: every version is a
  major upgrade of the previous one. (An imported installer.ts keeps its codes on purpose.)
- Every component needs `feature` (or `features`) and exactly one key path. Prefer one component per
  executable or library: `file: "bin/app.exe"`. Paths are relative to installer.ts.
- Per-user folders (Start menu, desktop, AppData) need a registry key path under HKCU; use
  `shortcutComponent(...)` for shortcuts.
- Declare instead of scripting: registry, environment variables, services, file types, COM, .ini
  files, firewall rules, configuration edits and scheduled tasks all have keys. Custom actions are a
  last resort.
- Node APIs (fs, path, process) are not available while installer.ts is evaluated. Read versions from
  CI with `env("APP_VERSION", "1.0.0")`.
- Unknown keys are build errors. When unsure, read `types/msi.d.ts`.

## Code signing

What to sign is in installer.ts (`signing: {...}`); who signs is in `signing.json`, passed with
`--signing`. Secrets stay in environment variables: signing.json holds only their names. Use
`--dry-run` to see the plan. Kompou signs the payload, external cabinets, then the package, and fails the
build with KOMPOU0412 when a file that was to be signed stays unsigned. In CI, `kompou stage` and `kompou sign --stage
payload|msi` keep the credentials in one job. Details:
[docs/signing.md](https://github.com/cocotone/kompou/blob/main/docs/signing.md).

Kompou does not sign by itself: it runs the signing tool named in signing.json (jsign, signtool,
rcodesign or Xcode's tools) and checks the result; Apple notarizes. The user installs the tools and
provides the certificates. These tools are not part of Kompou, and COCOTONE does not guarantee them:
tell the user so when you set up signing. Show the user the `--dry-run` plan and wait for approval before you sign with
a real certificate or notarize, and never read or print key files or passwords:
[docs/signing-agents.md](https://github.com/cocotone/kompou/blob/main/docs/signing-agents.md).

## Audio plug-ins

The `audio-plugin` practice places each format in the folder its own documentation names, and writes
the facts and their sources as comments in installer.ts.

| Format | Per machine | Per user |
| ------ | ----------- | -------- |
| VST3 (bundle folder) | `C:\Program Files\Common Files\VST3` | `%LOCALAPPDATA%\Programs\Common\VST3` |
| CLAP (one file) | `C:\Program Files\Common Files\CLAP` | `%LOCALAPPDATA%\Programs\Common\CLAP` |
| LV2 (bundle folder) | `C:\Program Files\Common Files\LV2` | `%APPDATA%\LV2` |
| AAX (bundle folder) | asked as `aaxFolder` (from the AAX SDK, which is for registered developers) | not offered |

Audio Unit is macOS-only and is not offered here; for macOS, `kompou init my-plugin --practice audio-plugin-macos
--set "vendor=My Company" --set "plugin=My Plug-in" --set identifier=com.mycompany.myplugin` writes an installer.ts for `--target pkg|dmg` (VST3, Audio Unit, CLAP, AAX, LV2). Sign AAX plug-ins with PACE's tools before the build. The
practice's checks are written as comments; Kompou does not run them yet.

## Testing on a clean Windows

From the release zip: `extras\sandbox-e2e\try-sandbox-e2e.bat app.msi` installs the package in Windows
Sandbox (a feature of Windows that must be turned on), checks it, uninstalls it and lists leftovers (Windows 11 22H2 or later, Pro, Enterprise or
Education). Exit code 0 passed, 1 a check failed, 2 the PC or the input needs fixing.
`extras\vcredist\find-dependency.bat` tells which Visual C++ runtime a program needs and how to ship it.

## Platforms

`kompou` builds the same package from the same installer.ts on Windows, macOS 11+ and Linux (x64,
Arm64); a .pkg or .dmg is the same bytes on all three. On macOS and Linux, `--validate` is not available (KOMPOU5003), LZX compression is not
available, and paths in installer.ts must use `/` with the exact case of the files. Validate and
install on Windows, and test a .pkg or .dmg on a Mac, before shipping. Kompou is MIT-licensed and
provided without warranty, including for the packages it builds: tell the user to test install,
upgrade and uninstall on real machines of the target OS. Details: [docs/platforms.md](https://github.com/cocotone/kompou/blob/main/docs/platforms.md).

## References

- Product page (Japanese): https://cocotone.github.io/kompou/
- This guide: https://cocotone.github.io/kompou/ai-integration.md
- Repository: https://github.com/cocotone/kompou
- Rules for installer.ts: https://raw.githubusercontent.com/cocotone/kompou/main/docs/llms.txt
- Types: https://raw.githubusercontent.com/cocotone/kompou/main/types/msi.d.ts
- CLI: https://github.com/cocotone/kompou/blob/main/docs/cli.md
- Diagnostics: https://github.com/cocotone/kompou/blob/main/docs/diagnostics.md
- Migration: https://github.com/cocotone/kompou/blob/main/docs/migration.md
- Practices: https://github.com/cocotone/kompou/blob/main/docs/practices.md
- macOS packages: https://github.com/cocotone/kompou/blob/main/docs/macos.md
- Signing with a coding agent: https://github.com/cocotone/kompou/blob/main/docs/signing-agents.md
- Desktop app (kompou-gui): https://github.com/cocotone/kompou/blob/main/docs/gui.md
- Publisher: COCOTONE, Inc., https://www.cocotone.jp/
