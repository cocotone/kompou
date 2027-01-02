# Getting started

This guide builds a `.msi` that installs one program and a Start menu shortcut, then upgrades it.
For a macOS package, do steps 1 and 3 and go on with [macos.md](macos.md); for an experimental Linux one, with [linux.md](linux.md).

![Your first package, step by step: install Kompou, create, describe, build, install, add dialogs, ship](images/getting-started.svg)

Install Kompou first. Windows (PowerShell):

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

Open a new terminal, and `kompou --version` prints the version. [install.md](install.md) has the options
and the other ways to install.

## 1. Create a project

```console
> kompou init my-installer
create my-installer\installer.ts
create my-installer\msi.d.ts
create my-installer\tsconfig.json
create my-installer\README.txt
create my-installer\package.json

esbuild: C:\tools\kompou\esbuild.exe
next: kompou build --validate
also: kompou build --target pkg (the macOS package, from the same installer.ts)
optional, with Node.js: npm install (pins esbuild in the project, adds npm run typecheck)
> cd my-installer
```

`installer.ts` is the definition. `msi.d.ts` declares the `"kompou"` module, so editors such as VS Code
check it without any install.

- **Targets.** This `installer.ts` builds as a `.msi` and as a macOS package (`--target pkg`,
  `--target dmg`). Packages for Linux are experimental, and the released kompou does not build them
  ([linux.md](linux.md#enabling-the-linux-targets)). `kompou init my-installer --target msi` writes one for Windows alone, as in this guide.
- **In kompou-gui**, **New installer…** makes the same project without the command line, except `package.json`
  ([gui.md](gui.md#the-window)).
- **The next step it prints** depends on the system: ICE validation (`--validate`) needs Windows, so macOS and
  Linux get another command ([platforms.md](platforms.md)).
- **Node.js is optional.** Kompou compiles `installer.ts` with the esbuild next to it. With Node.js,
  `npm install` puts the esbuild version that `package.json` pins (the one Kompou is tested with) into the
  project, so every machine and CI compiles with the same one, and `npm run typecheck` runs `tsc`.
  Kompou uses an esbuild in `node_modules` before its own; [cli.md](cli.md#build) has the full order.

## 2. Describe the product

```ts
import { defineProduct, shortcutComponent } from "kompou";

export default defineProduct({
  product: {
    name: "Hello Tool",
    manufacturer: "Example Corp",
    version: "1.0.0",
    upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}", // from `kompou guid`; never change it
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Hello Tool" },
    MenuFolder: { parent: "ProgramMenuFolder", name: "Hello Tool" },
  },
  features: {
    Main: { title: "Hello Tool" },
  },
  components: {
    Exe: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "dist/hello.exe", id: "HelloExe" } },
    Menu: shortcutComponent({
      directory: "MenuFolder",
      feature: "Main",
      registryKey: "Software\\Example Corp\\Hello Tool",
      shortcuts: [{ name: "Hello Tool", target: { file: "HelloExe" } }],
    }),
  },
});
```

How the definition maps to the package:

| Definition       | MSI table                   | Notes                                             |
| ---------------- | --------------------------- | ------------------------------------------------- |
| `product`        | Property, Summary Information | ProductCode is derived from upgradeCode+version |
| `directories`    | Directory                   | `parent` is one of your ids or a standard folder  |
| `features`       | Feature                     | what the user installs (one is enough)            |
| `components`     | Component, FeatureComponents | the unit Windows Installer tracks               |
| `file`/`files`   | File (+ embedded cabinet)   | paths are relative to `installer.ts`              |
| `shortcuts`      | Shortcut                    |                                                   |

## 3. Build and validate

```console
> kompou build --validate --dump-tables
built C:\work\my-installer\installer.msi (2 components, 1 files)
ICE validation: 0 error(s), 0 warning(s)
```

- `--validate` runs the ICE rules (`darice.cub` from the Windows SDK). Errors fail the build.
  On macOS and Linux, build without it.
- `--dump-tables` writes `installer.msi.tables.json`, every table as JSON. Diff it between builds or
  read it to check exactly what was generated.

For macOS, build the project of step 1 as it was, or a definition with macOS folders:

```console
$ kompou build --target pkg         # installer.pkg and "Uninstall installer.pkg"
```

## 4. Install, inspect, uninstall

```console
> kompou inspect installer.msi -o report.json      # what it would do to this PC, without installing it
> msiexec /i installer.msi /l*v install.log
> msiexec /x installer.msi /l*v uninstall.log
```

Per-machine packages need an elevated prompt (or they show a UAC prompt). Set
`product.scope: "perUser"` to install into `%LOCALAPPDATA%\Programs` without elevation.

## 5. Add installer dialogs (optional)

The package above installs with a progress bar only. Add `ui` for a full wizard:

```ts
ui: { dialogs: "folder", license: "LICENSE.rtf" },
```

```console
> kompou build --validate
> kompou preview installer.msi        # look at every page as SVG without installing
```

<img src="images/ui/folder/FolderDlg.svg" width="420" alt="Destination folder page">

[ui.md](ui.md) lists the five dialog sets and the branding options, and the
[UI showcase](../examples/ui-showcase/README.md) shows every page of every set.

## 6. Ship a new version

Change `product.version` (the first three fields matter) and rebuild. Kompou gives every version a
new ProductCode and keeps component GUIDs stable, so installing 1.1.0 removes 1.0.0 (major
upgrade). Installing 1.0.0 over 1.1.0 stops with the `majorUpgrade.downgradeErrorMessage`.

Keep the released package, and compare the new one with it: `--baseline` reports changes that would break the
upgrade.

```console
> kompou build --baseline releases/installer-1.0.0.msi
```

A version from CI:

```ts
import { defineProduct, env, type ProductVersion } from "kompou";
// ...
version: env("APP_VERSION", "0.0.1") as ProductVersion,
```

## Next

- [examples/](../examples/README.md): complete projects to build and copy from
- [practices.md](practices.md): an `installer.ts` for a kind of product, such as an audio plug-in, from a few answers
- [definition.md](definition.md): all keys
- [ui.md](ui.md): installer dialogs
- [samples/](samples/): registry, environment variables, importing folders, raw tables, custom actions
- [diagnostics.md](diagnostics.md): what each error code means
