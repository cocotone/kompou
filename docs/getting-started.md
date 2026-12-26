# Getting started

This guide builds a per-machine package that installs one program and a Start menu shortcut, then
upgrades it.

![Your first package, step by step: create, describe, build, check, install, ship](images/getting-started.svg)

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

Kompou compiles `installer.ts` with esbuild. The release zip has `esbuild.exe` next to `kompou.exe`,
so you do not need Node.js. `msi.d.ts` declares the `"kompou"` module, so editors such as VS Code
check your definition without any install.

The `installer.ts` of init builds as a `.msi` and as a macOS package (`--target pkg`, `--target dmg`);
`kompou init my-installer --target msi` writes one for Windows alone, as in this guide. On macOS and
Linux the next step that init prints is another: ICE validation (`--validate`) needs Windows
([platforms.md](platforms.md)).

Node.js is optional. With it, `npm install` installs the esbuild version that `package.json` pins
(the version Kompou is tested with) into the project, so every machine and CI compiles
`installer.ts` with the same esbuild, and `npm run typecheck` runs `tsc`. Kompou finds esbuild in
`node_modules` (from the folder of `installer.ts` up to the project's folder) before the copy next to `kompou.exe`; see
[cli.md](cli.md#build) for the full order.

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
built installer.msi (2 components, 1 files)
ICE validation: 0 error(s), 0 warning(s)
```

- `--validate` runs the ICE rules (`darice.cub` from the Windows SDK). Errors fail the build.
- `--dump-tables` writes `installer.msi.tables.json`, every table as JSON. Diff it between builds or
  read it to check exactly what was generated.

## 4. Install, inspect, uninstall

```console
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
