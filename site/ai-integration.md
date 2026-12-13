# Kompou AI integration guide

This guide is for AI agents and the tools around them. It says when to use Kompou, how to install it,
and how to build a Windows Installer (.msi) package with it, step by step, until the build is clean.
For the full rules of the definition, read
[docs/llms.txt](https://raw.githubusercontent.com/cocotone/kompou/main/docs/llms.txt) and the types in
[types/msi.d.ts](https://raw.githubusercontent.com/cocotone/kompou/main/types/msi.d.ts).

Kompou is free and open source (MIT), made by COCOTONE, Inc. Version 1.0.0; 1.x keeps definitions,
diagnostic codes, commands and derived GUIDs compatible. Kompou is not affiliated with Microsoft or
Micro-Star International. "MSI" means only the Windows Installer package format (.msi).

## When to use Kompou

Use it when the user wants:

- an .msi installer for a Windows program, written as code (TypeScript, JavaScript or JSON) instead of
  XML or a GUI project;
- to build the installer in CI, including on macOS or Linux runners;
- to move a product that already ships as an .msi built with another tool (WiX, InstallShield,
  Advanced Installer, msidb scripts) without breaking upgrades for installed users;
- an installer for audio plug-ins (VST3, CLAP, AAX, LV2), using the bundled `audio-plugin` practice;
- to see what an existing .msi installs, without installing it.

Do not use it for: setup.exe bundles or bootstrappers that chain prerequisites, patches (.msp),
transforms (.mst) or multi-language packages in one file, consuming merge modules (.msm), embedded UI
handlers, MSIX, or installers for macOS and Linux. Kompou builds one .msi per product (per language).
Alternatives are in the
[cookbook](https://github.com/cocotone/kompou/blob/main/docs/cookbook.md#what-kompou-does-not-build).

## Install

No administrator rights and no Node.js are needed. The script puts the release for this system in the
user's folder and adds `kompou` to PATH.

```sh
# Windows (PowerShell)
irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex
# macOS and Linux
curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh
```

Pin a version with the environment variable `KOMPOU_VERSION` (for example in CI). The release zip holds
`kompou.exe`, `kompou-gui.exe` and `esbuild.exe`; keep them in the same folder. ICE validation needs the
`MsiVal2` package of the Windows SDK.

## Start a project

```console
> kompou init my-installer          # installer.ts, msi.d.ts, tsconfig.json, package.json
> cd my-installer
> kompou build --validate
```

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

## Rules that matter most

- Required: `product: { name, manufacturer, version: "1.2.3", upgradeCode: "{GUID}" }`. Make the
  upgradeCode once with `kompou guid` and never change it. Do not set `productCode`: every version is a
  major upgrade of the previous one. (Imported definitions keep their codes on purpose.)
- Every component needs `feature` (or `features`) and exactly one key path. Prefer one component per
  executable or library: `file: "bin/app.exe"`. Paths are relative to installer.ts.
- Per-user folders (Start menu, desktop, AppData) need a registry key path under HKCU; use
  `shortcutComponent(...)` for shortcuts.
- Declare instead of scripting: registry, environment variables, services, file types, COM, .ini
  files, firewall rules, configuration edits and scheduled tasks all have keys. Custom actions are a
  last resort.
- Node APIs (fs, path, process) are not available while a definition is evaluated. Read versions from
  CI with `env("APP_VERSION", "1.0.0")`.
- Unknown keys are build errors. When unsure, read `types/msi.d.ts`.

## Code signing

What to sign is in the definition (`signing: {...}`); who signs is in `signing.json`, passed with
`--signing`. Secrets stay in environment variables: signing.json holds only their names. Use
`--dry-run` to see the plan. Kompou signs the payload, external cabinets, then the package, and fails the
build with KOMPOU0412 when a file that was to be signed stays unsigned. In CI, `kompou stage` and `kompou sign --stage
payload|msi` keep the credentials in one job. Details:
[docs/signing.md](https://github.com/cocotone/kompou/blob/main/docs/signing.md).

## Audio plug-ins

The `audio-plugin` practice places each format in the folder its own documentation names, and writes
the facts and their sources as comments in installer.ts.

| Format | Per machine | Per user |
| ------ | ----------- | -------- |
| VST3 (bundle folder) | `C:\Program Files\Common Files\VST3` | `%LOCALAPPDATA%\Programs\Common\VST3` |
| CLAP (one file) | `C:\Program Files\Common Files\CLAP` | `%LOCALAPPDATA%\Programs\Common\CLAP` |
| LV2 (bundle folder) | `C:\Program Files\Common Files\LV2` | `%APPDATA%\LV2` |
| AAX (bundle folder) | asked as `aaxFolder` (from the AAX SDK, which is for registered developers) | not offered |

Audio Unit is macOS-only and is not offered. Sign AAX plug-ins with PACE's tools before the build. The
practice's checks are written as comments; Kompou does not run them yet.

## Testing on a clean Windows

From the release zip: `extras\sandbox-e2e\try-sandbox-e2e.bat app.msi` installs the package in Windows
Sandbox, checks it, uninstalls it and lists leftovers (Windows 11 22H2 or later, Pro, Enterprise or
Education). Exit code 0 passed, 1 a check failed, 2 the PC or the input needs fixing.
`extras\vcredist\find-dependency.bat` tells which Visual C++ runtime a program needs and how to ship it.

## Platforms

`kompou` builds the same package from the same definition on Windows, macOS 11+ and Linux (x64,
Arm64). On macOS and Linux, `--validate` is not available (KOMPOU5003), LZX compression is not
available, and paths in the definition must use `/` with the exact case of the files. Validate and
install on Windows. Details: [docs/platforms.md](https://github.com/cocotone/kompou/blob/main/docs/platforms.md).

## References

- Product page (Japanese): https://cocotone.github.io/kompou/
- This guide: https://cocotone.github.io/kompou/ai-integration.md
- Repository: https://github.com/cocotone/kompou
- Definition rules: https://raw.githubusercontent.com/cocotone/kompou/main/docs/llms.txt
- Types: https://raw.githubusercontent.com/cocotone/kompou/main/types/msi.d.ts
- CLI: https://github.com/cocotone/kompou/blob/main/docs/cli.md
- Diagnostics: https://github.com/cocotone/kompou/blob/main/docs/diagnostics.md
- Migration: https://github.com/cocotone/kompou/blob/main/docs/migration.md
- Practices: https://github.com/cocotone/kompou/blob/main/docs/practices.md
- Publisher: COCOTONE, Inc., https://www.cocotone.jp/
