# Examples

Complete projects to build, read and copy from. Each folder holds an `installer.ts`, its
`tsconfig.json` and the files it installs. The first lines of each `installer.ts` say what it
shows and how to build it.

![The examples and what each one shows](../docs/images/examples-catalog.svg)

| Example | What it shows | Scope | Targets |
| ------- | ------------- | ----- | ------- |
| [hello](hello/installer.ts) | the smallest useful package: one file into Program Files, into `/Library/Application Support` on macOS, or into `/opt` on Linux | per machine | `msi`, `pkg`, `dmg`, `deb`, `rpm` |
| [full](full/installer.ts) | most features: nested folders, multi-file components, registry, environment variables, a Start menu shortcut, major upgrades, raw table rows, JavaScript custom actions | per user | `msi` |
| [start-menu](start-menu/installer.ts) | a Start menu folder with two shortcuts, to the program and to its README | per machine | `msi` |
| [multi-folder](multi-folder/installer.ts) | one package, three folders (Program Files, Common Files, ProgramData) recorded in HKLM | per machine | `msi` |
| [desktop-app](desktop-app/installer.ts) | one definition for Windows, macOS and Linux: a program in Program Files with a Start menu shortcut, an `.app` in `/Applications`, or a program in `/opt` with an entry in the menu and a command; major upgrades | per machine | `msi`, `pkg`, `dmg`, `deb`, `rpm` |
| [localized-msi](localized-msi/installer.ts) | one `.msi` per language from `strings/<culture>.json` and `loc()`: en-US, ja-JP, de-DE | per machine | `msi` |
| [localized-pkg](localized-pkg/installer.ts) | one `.pkg` in three languages: the installer follows the language of the Mac, with a picture in a page (`.rtfd`) and a background for the light and the dark appearance | per machine | `pkg`, `dmg` |
| [ui-showcase](ui-showcase/README.md) | eight packages, one per dialog set and three customisations, to compare the installer dialogs | various | `msi` |
| [audio-plugin](audio-plugin/installer.ts) | one definition for Windows, macOS and Linux: an audio plug-in as a `.msi` (VST3, CLAP), a `.pkg` and a `.dmg` (VST3, Audio Unit, CLAP), a `.deb` and an `.rpm` (VST3, CLAP, LV2), with `target()` choosing the folders | per machine | `msi`, `pkg`, `dmg`, `deb`, `rpm` |

**Targets** are the values of `--target` that the example builds with:

- The ones with `msi` alone install into Windows folders, and most show features that only Windows Installer has. With
  another `--target` they stop with an error.
- `localized-pkg` is for macOS alone. It stops without `--target pkg` or `dmg` (in kompou-gui, choose `.pkg` or `.dmg`
  next to **Build**).

Languages have an example per format, because the formats differ: an `.msi` has one language, so there is one for each, and
its files and folders can differ too; a `.pkg` has all of them and installs the same in each.

## Build them

From the repository (after `npm ci` at its root, for esbuild) or from the release zip's folder:

```console
> kompou build examples/hello/installer.ts --validate
> kompou build examples/localized-msi/installer.ts --culture en-US,ja-JP,de-DE
> kompou build examples/ui-showcase/setup-type.ts -o out/setup-type.msi
> kompou preview out/setup-type.msi -o out/setup-type-preview
> kompou build examples/hello/installer.ts --target pkg
> kompou build examples/desktop-app/installer.ts --target dmg
> kompou build examples/desktop-app/installer.ts --target deb
> kompou build examples/desktop-app/installer.ts --target rpm
> kompou build examples/localized-pkg/installer.ts --target pkg
```

`--target pkg` and `--target dmg` build the macOS installer package and disk image of a definition written for
macOS too ([macos.md](../docs/macos.md)), here `hello`, `desktop-app`, `audio-plugin` and `localized-pkg`. They
work on Windows, macOS and Linux. `--target deb` and `--target rpm` build the packages for Linux, here `hello`, `desktop-app` and
`audio-plugin`: they are experimental and need a kompou
[built with the Linux targets](../docs/linux.md#enabling-the-linux-targets), which the released one is not. The scripts below leave
these packages out without them.

All at once:

| Where | Command | Packages go to |
| ----- | ------- | -------------- |
| the release zip | `examples\build-all.bat [--validate]` | `examples\out\` |
| the macOS and Linux packages | `examples/build-all.sh` | `examples/out/`, or the folder in `OUT` |
| the repository, on Windows | `scripts\build-examples.bat` (always with `--validate`) | `.out\examples\<platform>\`, those for macOS and Linux in `.out\examples\macos\` and `.out\examples\linux\` |

The examples are read-only in the macOS disk image and in the `.deb` and `.rpm`: give another folder, as in
`OUT=~/kompou-examples examples/build-all.sh`. In the repository on macOS and Linux, `KOMPOU` says which `kompou` to
use: `KOMPOU=build/macos-rust/kompou OUT=.out/examples examples/build-all.sh`.

`--validate` runs the ICE rules on each package and needs the Windows SDK (its `MsiVal2` package).
ICE validation and installing an `.msi` need Windows ([platforms.md](../docs/platforms.md)).

## Open them in kompou-gui

The **Examples** menu in the top bar, and the Editor's start page, list these examples. Opening one
copies its folder to `Documents\Kompou Examples\<name>`, with the `msi.d.ts` of this version next to
it, and opens the copy. The copy is yours to edit and build; the folder of the release can be read-only
and stays as it was shipped. When you open an example a second time, the app asks whether to open your
copy or to make a new one (`hello 2`, …).

![kompou-gui: opening an example copies it to Documents\Kompou Examples first](../docs/images/examples-workspace.svg)

## Start your own

- `kompou init my-installer` writes a project like `hello`, for Windows and macOS
  ([getting-started.md](../docs/getting-started.md)).
- `kompou init my-plugin --practice audio-plugin --set …` writes one for a kind of product, from a
  practice ([practices.md](../docs/practices.md)); `--practice audio-plugin-macos` one for macOS, and
  `--practice audio-plugin-linux` one for Linux (experimental).
- Short samples of single features are in [docs/samples](../docs/samples/).
