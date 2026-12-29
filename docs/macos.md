# macOS installer packages (pkg, dmg)

Kompou also builds the macOS installer package (`.pkg`) of a product, and the disk image that carries it (`.dmg`), from the
definition of its `.msi`. This page describes the folders and the `macos` section of such a definition, what a `.pkg` does differently
from an `.msi`, how a product is uninstalled, and what is inside the two files.

- `kompou build --target pkg` writes an installer package and its uninstaller.
- `kompou build --target dmg` writes a disk image with both.
- With `--signing` they are signed and notarized ([signing.md](signing.md#macos-packages)).

The packages work on [macOS 13 and later](#supported-versions-of-macos), and every platform that `kompou` runs on can build them.
Kompou's tests read them back, and a workflow installs them on macOS ([How the packages are checked](#how-the-packages-are-checked)).

The releases have the macOS targets from v1.3.0, and [compatibility.md](compatibility.md) says what stays the same in 1.x. A kompou
[built without them](#a-kompou-without-the-macos-targets) refuses `--target pkg` and `--target dmg` (`KOMPOU0005`).

Reading such files back, with `kompou import` and `kompou diff`, is [experimental](#importing-a-pkg-or-a-dmg), and the releases are built without it.

[install.md](install.md) has the ways to install a release. On a Mac, [Homebrew](install.md#homebrew) installs `kompou` and
`kompou-gui` with one command: `brew install --cask cocotone/tap/kompou`.

- [Building for macOS](#building-for-macos)
- [One definition, three targets](#one-definition-three-targets)
- [The macos section](#the-macos-section)
- [Folders](#folders)
- [Pages and pictures](#pages-and-pictures)
- [Several languages](#several-languages)
- [Features, components and files](#features-components-and-files)
- [What a macOS package cannot install](#what-a-macos-package-cannot-install)
- [Deployment with a management tool](#deployment-with-a-management-tool)
- [Uninstalling](#uninstalling)
- [Inside a .pkg](#inside-a-pkg)
- [Inside a .dmg](#inside-a-dmg)
  - [How the packages are checked](#how-the-packages-are-checked)
- [Importing a .pkg or a .dmg](#importing-a-pkg-or-a-dmg)
- [A kompou without the macOS targets](#a-kompou-without-the-macos-targets)
- [Working on the macOS targets](#working-on-the-macos-targets)
- [Diagnostics](#diagnostics)

## Building for macOS

```console
kompou build installer.ts --target pkg      # installer.pkg and "Uninstall installer.pkg" next to installer.ts
kompou build installer.ts --target dmg      # installer.dmg, with the .pkg and its uninstaller inside
```

`--target` is `msi` (the default), `pkg` or `dmg`. Without `-o` the output is named after the entry
with the extension of the target. `--culture` works as for `.msi` builds.

The options that belong to Windows Installer packages are refused with `pkg` and `dmg`
(`KOMPOU0004`): `--validate`, `--cub`, `--baseline`, `--dump-tables` and `--cahost`. The signing
options `--signing`, `--staging`, `--payload` and `--dry-run` work with both
([Code signing: macOS packages](signing.md#macos-packages)):

```console
kompou build installer.ts --target pkg --signing signing.json   # signed, notarized when signing.json says so
kompou build installer.ts --target dmg --signing signing.json   # the signed packages in a signed, notarized .dmg
kompou build installer.ts --target pkg --signing signing.json --dry-run   # what would be signed
```

The `kompou` of every platform takes `--target`: a `.pkg` can be checked on Windows and Linux too. `kompou-gui` builds all three
as well ([gui.md](gui.md)).

## One definition, three targets

`target()` returns what the build writes: `"msi"`, `"pkg"` or `"dmg"`, or `"deb"` or `"rpm"` for a [Linux package](linux.md). Use it where
Windows and macOS differ, usually the folders and the Windows-only declarations:

```ts
import { defineProduct, target } from "kompou";

const mac = target() === "pkg" || target() === "dmg";

export default defineProduct({
  product: { name: "Example Synth", manufacturer: "Example", version: "1.0.0",
             upgradeCode: "{7C1F7E8B-3D3A-4E4B-9F11-2C5D0A6B8E21}" },
  directories: {
    INSTALLFOLDER: { parent: mac ? "MacApplicationSupportFolder" : "ProgramFiles64Folder", name: "Example Synth" },
  },
  features: { Main: { title: "Example Synth" } },
  components: {
    Presets: {
      directory: "INSTALLFOLDER", feature: "Main",
      files: [{ source: "presets/factory.xml", keyPath: true }],
      registry: mac ? undefined
        : [{ root: "HKMU", key: "Software\\Example\\Synth", name: "Presets", value: "[INSTALLFOLDER]" }],
    },
  },
  macos: { pkg: { identifier: "com.example.synth", minimumSystemVersion: "13.0" } },
});
```

Up to v1.4, this page had `const mac = target() !== "msi"`. That still works for `msi`, `pkg` and `dmg`, but it takes a Linux build for
one for macOS ([linux.md](linux.md#one-definition-for-every-system)).

A Windows Installer build reads the `macos` section and ignores it, and a macOS build ignores the
settings that only `.msi` files have (`media`, `arp`, the dialog sets of `ui`, the GUIDs and codes of the
product). Of `majorUpgrade` it uses what says whether [an older package may replace a newer one](#an-older-package-over-a-newer-one).

`kompou init` writes such a definition; `kompou init --target pkg` (or `dmg`) one for macOS alone
([cli.md](cli.md#init)).

When the platforms have different folders or features, not only different values, give
`directories` and `features` as maps typed `{ [id: string]: DirectorySpec<string> }` and
`{ [id: string]: FeatureSpec<string, string> }`: an object literal must have the same keys on both
sides of a `?:`. [examples/audio-plugin](../examples/audio-plugin/installer.ts) does so for an audio
plug-in (VST3 and CLAP on Windows; VST3, Audio Unit and CLAP on macOS; VST3, CLAP and LV2 on Linux).
[examples/desktop-app](../examples/desktop-app/installer.ts) is a simpler one: a Windows program with a
Start menu shortcut, an `.app`, or a Linux program with a menu entry. For a new audio plug-in,
`kompou init --practice audio-plugin-macos` writes a definition for macOS from the folders that the
formats document ([practices.md](practices.md#audio-plug-ins-for-macos)).

## The macos section

```ts
macos: {
  pkg: { identifier, version, hostArchitectures, minimumSystemVersion, cultures,
         welcome, readme, license, conclusion, background, preinstall, postinstall, installLocations,
         previousFeatures, packageIdentifiers, uninstaller: { script } },
  dmg: { volumeName, background, window: { width, height }, iconSize },
}
```

Paths are relative to installer.ts, like every path of the definition.

### macos.pkg

| Key | |
| --- | - |
| `identifier` | **required for `pkg` and `dmg`.** The reverse-DNS prefix of the package identifiers, e.g. `"com.example.synth"` (two or more parts of letters, digits and `-`). The package of a feature is `<identifier>.<feature id in lowercase>`. Never change it after a release: macOS keeps the receipts of installed packages under it. |
| `version` | the version of the packages: one to four numbers separated by `.` (`KOMPOU1716`), which an upgrade compares to refuse [an older package](#an-older-package-over-a-newer-one). Default: `product.version` |
| `hostArchitectures` | `["arm64", "x86_64"]` or one of them: the processors the product runs on. Default: both |
| `minimumSystemVersion` | the oldest macOS the product installs on, `major[.minor[.patch]]`, e.g. `"13.0"`. Default: not checked. The packages are made for [macOS 13 and later](#supported-versions-of-macos) |
| `cultures` | the languages of the installer, e.g. `["en-US", "ja-JP"]`: [one package with all of them](#several-languages). Default: the culture of the build |
| `welcome`, `readme`, `conclusion` | pages of the installer: `.txt` (UTF-8), `.rtf` or `.html` files, or `.rtfd` folders for [pages with pictures](#pages-and-pictures) |
| `license` | the license the user accepts, a file of the same types. Default: `ui.license`; Installer shows a `.md` file as plain text |
| `background` | a picture shown behind the pages of the installer, or `{ file, dark, alignment, scaling }` ([Pages and pictures](#pages-and-pictures)) |
| `preinstall`, `postinstall` | scripts run before and after the files are installed. The file must be executable (mode 755) |
| `installLocations` | replaces the path of a [macOS folder](#folders): `{ MacVST3Folder: "/Library/Audio/Plug-Ins/VST3" }`. Keys are MacFolder ids, values absolute paths |
| `previousFeatures` | the features that only earlier releases had, and what became of them: `{ Presets: ["Sounds"], Legacy: [] }` ([Renamed and removed features](#renamed-and-removed-features)) |
| `packageIdentifiers` | the identifiers of the packages of features, instead of `<identifier>.<feature id in lowercase>`: `{ VST3: "com.example.synth.VST3.pkg" }`, for a product whose earlier packages [another tool](#packages-of-another-tool) built |
| `uninstaller` | the [uninstaller](#uninstalling) that the build writes next to the package, or into the disk image: written by default; `false` for none, or `{ script }`, an executable file that runs before the files are deleted |

### macos.dmg

| Key | |
| --- | - |
| `volumeName` | the name of the volume. Default: `product.name` |
| `background` | the picture of the Finder window (PNG, or any picture the Finder shows) |
| `window` | `{ width, height }`: the size of the Finder window in points, both from 100 to 10000. Default: the size of a PNG `background` in pixels, else 640 × 400 |
| `iconSize` | the size of the icons in the Finder window in points, from 16 to 512. Default: 128 |

The disk image holds the installer package, `<product.name>.pkg`, and the [uninstaller](#uninstalling),
`Uninstall <product.name>.pkg` ([Inside a .dmg](#inside-a-dmg)). The icon of the package is in the middle of the left half of the
window, and that of the uninstaller in the middle of the right half: leave room for both in a `background`. With
`uninstaller: false` the package is alone, in the middle of the window. Its files are checked only for `--target dmg`. Names on
the volume have at most 255 UTF-16 code units (`KOMPOU4106`).

### Supported versions of macOS

The packages, their upgrades and the uninstaller work on macOS 13 and later. They may work on older versions, but nobody checks
that, so Kompou accepts a lower `minimumSystemVersion` without promising anything for it. This is about the Macs that the product is
installed on; [platforms.md](platforms.md) says where `kompou` itself runs.

## Folders

A directory of a macOS build has a macOS folder as its root, the way an `.msi` directory has a
standard folder of Windows such as `ProgramFiles64Folder`. The folders are named `Mac...` so that
they cannot be taken for Windows folders:

| Folder | Path |
| ------ | ---- |
| `MacApplicationsFolder` | `/Applications` |
| `MacUtilitiesFolder` | `/Applications/Utilities` |
| `MacLibraryFolder` | `/Library` |
| `MacApplicationSupportFolder` | `/Library/Application Support` |
| `MacAudioPlugInsFolder` | `/Library/Audio/Plug-Ins` |
| `MacComponentsFolder` | `/Library/Audio/Plug-Ins/Components` (Audio Units) |
| `MacVST3Folder` | `/Library/Audio/Plug-Ins/VST3` |
| `MacVSTFolder` | `/Library/Audio/Plug-Ins/VST` |
| `MacCLAPFolder` | `/Library/Audio/Plug-Ins/CLAP` |
| `MacAAXFolder` | `/Library/Application Support/Avid/Audio/Plug-Ins` |
| `MacAudioPresetsFolder` | `/Library/Audio/Presets` |
| `MacFontsFolder` | `/Library/Fonts` |
| `MacFrameworksFolder` | `/Library/Frameworks` |
| `MacPreferencesFolder` | `/Library/Preferences` |
| `MacLaunchAgentsFolder` | `/Library/LaunchAgents` |
| `MacLaunchDaemonsFolder` | `/Library/LaunchDaemons` (per-machine packages only) |
| `MacUsrLocalBinFolder` | `/usr/local/bin` (per-machine packages only) |

The audio plug-in folders are the ones the hosts look in (Apple's Audio Unit documentation,
Steinberg's VST 3 plug-in locations, the CLAP and AAX SDKs).

`product.scope` says where a package can be installed: `"perMachine"` (the default) for the whole
computer, `"perUser"` below the user's home folder (`MacLibraryFolder` is then `~/Library`), and
`"perUserOrMachine"` for either, chosen in the installer. `MacLaunchDaemonsFolder` and
`MacUsrLocalBinFolder` exist for the whole computer only, so a package that can be installed for one
user cannot use them (`KOMPOU1708`).

`directories`, `components[].directory` and `createFolders` take these folders; a folder of Windows
there is an error (`KOMPOU1704`). A directory named `"."` is its parent folder itself.

A framework in `MacFrameworksFolder`, outside a bundle, is not signed as a whole with `--signing`, only its Mach-O files. Sign it
before the build ([signing.md](signing.md#macos-packages)). A framework inside a bundle is signed with the bundle.

## Pages and pictures

A page with pictures is an `.rtfd`: a folder with the text, `TXT.rtf`, and the pictures. TextEdit makes one: choose Format, Make
Rich Text, drag the pictures into the text and save. Every platform can put it into a package.

Installer does not show the pictures of an `.html` page, neither files next to it nor `data:` URLs (seen on macOS 26), so the
build warns about an `<img>` (`KOMPOU1720`). In the dark appearance, the text of an `.html` page needs a color of its own:

```html
<style>@media (prefers-color-scheme: dark) { body { color: #fff; } }</style>
```

`background` is a picture behind all pages:

```ts
background: { file: "pages/background.png", dark: "pages/background-dark.png", alignment: "bottomleft", scaling: "none" },
```

| Key | |
| --- | - |
| `file` | the picture. `background: "pages/background.png"` is short for this key alone |
| `dark` | the picture in the dark appearance. Without it, Installer shows none there |
| `alignment` | `center`, `left`, `right`, `top`, `bottom`, `topleft`, `topright`, `bottomleft` (the default) or `bottomright` |
| `scaling` | `none`: the size of the picture. `proportional` (the default): as large as fits into the window. `tofit`: stretched to it |

The window is about 620 × 418 points. The steps on its left leave some 170 × 130 points free below them, for a picture with
`scaling: "none"`. A PNG with twice the pixels and 144 dpi is sharp on a Retina display.

## Several languages

An `.msi` has one language. A `.pkg` can have several, and Installer shows the one that the Mac prefers:

```ts
product: { name: loc("ProductName"), /* ... */ },
macos: {
  pkg: {
    identifier: "com.example.synth",
    cultures: ["en-US", "ja-JP", "de-DE"],
    welcome: loc("Welcome"),   // "pages/ja/welcome.rtfd" in strings/ja-JP.json
  },
},
```

![The same package on a Mac in Japanese and, in the dark appearance, on one in English](images/macos-languages.png)

The texts are those of [`loc()`](localization.md#loc) in `strings/<culture>.json`, as for an `.msi`. The build reads the definition
once for each culture. These can differ between the languages:

- `product.name`, the title of the installer;
- `title` and `description` of the features, which Customize shows;
- `majorUpgrade.downgradeErrorMessage`;
- the files of `welcome`, `readme`, `license`, `conclusion` and `background`. Each page is of the same type in every language, and
  there in all or in none (`KOMPOU1719`). With a license per language, Installer lets the user choose one of them.

What is installed is the same for all: a `loc()` that gives a directory, a component, an identifier or a script another value in
another language is an error (`KOMPOU1718`). Install the files of every language under names of their own, or build a package per
language.

- A Mac with none of the languages gets English when the package has it, else one of the others, whatever the order in `cultures`
  (seen on macOS 26). Include English in a package for everybody.
- The first culture names what the build writes: the volume of a disk image, and the packages in it.
- `--culture ja-JP` builds a package in this language alone, and `--culture en-US,ja-JP` one for each.
- The [uninstaller](#uninstalling) has the same languages. Its own texts are Japanese in Japanese, and English in the others.

[examples/localized-pkg](../examples/localized-pkg/installer.ts) is a package in three languages with a picture in a page and a
background.

## Features, components and files

| Definition | macOS package |
| ---------- | ------------- |
| a feature | a component package `<identifier>.<feature id in lowercase>` (or its [`packageIdentifiers`](#packages-of-another-tool)) and a choice of the installer |
| a component | its files, installed into its directory; a component of several features is in each of their packages |
| `files` | the files, owned by root:wheel: mode 755 for Mach-O files and scripts that start with `#!`, 644 for the others |
| `createFolders` | empty folders |
| `product.scope` | the domains the installer offers: `perMachine` the computer, `perUser` the home folder, `perUserOrMachine` either |

Features nest as choices do. A choice is selected when its feature has `level: 1` (the default) and
not selected with a higher level; `level: 0` and `allowAbsent: false` make it a choice the user
cannot change, `display: "hidden"` hides it. The installer lets the user customize only when there is
more than one visible choice. A feature with files and features below it is installed whenever one of those is,
as in an `.msi`; its own files do not depend on them.

Over another release, the installer selects the features that are installed instead of those with `level: 1`, so
that an upgrade without any choice neither leaves an optional feature at the old release nor adds one that the user
left out. It reads the receipts of the Mac to find them, and the user can still change the choices. This means for a
new release:

- A new feature is not selected in an upgrade, whatever its `level`: the user selects it under Customize. Give it
  `allowAbsent: false` when the product does not work without it. A feature with a new id is new too, unless
  [`previousFeatures`](#renamed-and-removed-features) says what it was.
- Features the user cannot change or see (`level: 0`, `allowAbsent: false`, `display: "hidden"`) are selected as in a
  first installation.
- With `product.scope: "perUserOrMachine"`, a feature counts as installed when it is installed for the computer or
  in the home folder of the user: with both, an upgrade of the home folder selects the features of both.

A feature that is installed is removed when the user clears its check box, in an upgrade or with the package of the same
release: its files that no other package has, the folders that are empty then, and the receipt, as the
[uninstaller](#uninstalling) does it. The [jobs of launchd](#jobs-of-launchd) whose `.plist` is deleted are stopped. This is
before the new files are installed, so a file that another selected feature has too is there afterwards.
`installer -applyChoiceChangesXML` with `selected` 0 does the same. With `perUserOrMachine`, only the feature at the destination is
removed, not one for the computer when the user installs into the home folder. The log has it in lines with `upgrade:`.

A feature id is letters, digits, `_` and `.` (`KOMPOU1020`), and two ids must differ in more than case, `.` and `_`
(`KOMPOU1710`): the installer names JavaScript functions after the choices.

The folders above the files are in the package too (`./Library/Audio/Plug-Ins/VST3/...`). Folders
that exist keep their owner and permissions; the ones the installer makes get 0755 root:wheel
(`/Applications` 0775 root:admin).

A bundle (`.app`, `.vst3`, `.component`) is a folder of files: import it with `importDirectory()` into a
directory named after it.

Symbolic links are packaged as links, with the target that they have: the ones that `importDirectory()` finds,
such as `Versions/Current` of a framework in `Contents/Frameworks`, and a file whose `source` is a link. `exclude`
and `include` apply to them as to files, and a link to a folder is one entry. These are errors (`KOMPOU1711`):

- a link to something that the package of its feature does not install, such as a file that `exclude` leaves out, or
  that does not exist, or whose name differs from the target in upper and lower case;
- a link with an absolute path, and one to a folder that it is in itself;
- a file in the place of the link `Versions/Current` of a framework. Git checks links out as text files when
  `core.symlinks` is off, the default on Windows without the developer mode. Build a package with links on macOS or Linux,
  or turn on the developer mode and `core.symlinks` before the checkout.

Other files in the place of links are a warning (`KOMPOU1715`): a `.dylib` or `.so`, or a file in a framework, that is a text with the
name of another file, as Git writes it; and a folder `Versions/Current` in a framework. Some programs that copy or unpack
files write what a link points to instead of the link: such a framework has its files twice, and its signature does not hold.

The disk of a Mac does not tell upper and lower case apart by default, nor `é` as one character from `e` with an accent. Two
entries of a package with names that are the same in this way are an error (`KOMPOU4102`). Two features that install different
files to one path, or to two such names, are a warning (`KOMPOU4107`): with both, the one that is installed last stays.

`importDirectory()` takes the files and links of a folder, and nothing else:

- folders without files are left out, as for an `.msi`: name one that a bundle needs in `createFolders`;
- with `include`, a link to a folder is left out when no pattern matches the link itself;
- the mode of a file on the disk does not count (755 or 644 comes from its content, see above), nor do extended attributes.

Files of 8 GiB or more (`KOMPOU4101`) cannot be packaged: the archive format of a `.pkg` has no room for their size. (Apple's
`pkgbuild` has another format for them, `--large-payload`, which only macOS 12 and later install.)

### Renamed and removed features

[Upgrades of a .pkg](macos-upgrades.md) explains with pictures how this works, and compares it with `.msi` and `.deb`.

A feature is a package of its own for macOS. When a new release does not have it any more, macOS knows nothing about the
package: an upgrade would leave its files, and a feature with a new id would not be selected. Say in
`previousFeatures` what became of each feature that an earlier release had:

```ts
macos: {
  pkg: {
    identifier: "com.example.synth",
    previousFeatures: {
      Presets: ["Sounds"],      // renamed
      Formats: ["VST3", "AU"],  // split into two
      Legacy: [],               // removed
    },
  },
},
```

An upgrade then

- selects the new features when the old one is installed, and does not when the user left it out;
- deletes the files of the old feature that this release does not have, the folders that are empty then, and the receipt.
  Files of the user and of other products stay. The [jobs of launchd](#jobs-of-launchd) whose `.plist` is deleted are
  stopped first. This is after the new files are installed and before `postinstall` runs.

When the user clears a feature that an old one became, the old one goes too, with the files that the features still selected
do not have. It is then removed before the new files are installed.

- Keep an entry as long as someone may upgrade from a release with that feature. A Mac with files that an earlier
  release left is cleaned up too.
- When a file of a removed feature is in another feature now, name that feature: `Legacy: ["Extras"]`. With `[]`, the file
  stays at the old release if the user does not have `Extras`.
- A feature without components has no package, and cannot be on the right side. Name the features below it
  (`KOMPOU1714`).
- A user who had only features that were removed gets those of a first installation.
- When the old files cannot be removed, or a job does not stop within 30 seconds, the installation goes on, and the next
  upgrade tries again. What happened is in `/var/log/install.log`, in lines with `upgrade:`.

### Packages of another tool

A product that you shipped as a `.pkg` of another tool (`pkgbuild`, Packages, ...) can go on as one of Kompou. macOS knows its
packages by their identifiers. With others, the first release of Kompou is a first installation: the old receipts and the files
that are gone stay, and the features that the user left out come back. The experimental `kompou import` of a `.pkg` writes a definition
with the identifiers of the old package ([below](#importing-a-pkg-of-another-tool)); `pkgutil --pkgs` lists those on a Mac with the product. In a definition of your own, give them to
the features that have the same files now:

```ts
macos: {
  pkg: {
    identifier: "com.example.synth",
    previousFeatures: { Presets: ["Sounds"] },    // a package that is no feature of its own any more
    packageIdentifiers: {
      VST3: "com.example.synth.VST3.pkg",
      AU: "com.example.synth.Audio_Unit.pkg",
      Presets: "Synth Presets",                   // that package
    },
  },
},
```

An upgrade then selects the features whose packages are installed, refuses to replace a newer version, and removes what is not in
the new release. The uninstaller removes both releases. The folder that the other tool installed a package to need not be `/`.

- Without an entry, a package has the default identifier. A new feature needs none.
- Keep the entries in all later releases, as `identifier`: the receipts are under them. To give a feature that was released another
  identifier, name its earlier package in `previousFeatures` under an id that is free: `previousFeatures: { OldVST3: ["VST3"] }` with
  `packageIdentifiers: { OldVST3: "com.example.synth.VST3.pkg" }`.
- An identifier has up to 200 letters, digits, spaces, `.`, `_`, `-` and `+`, and starts with a letter or digit (`KOMPOU1721`). Two
  packages cannot have the same one, and upper and lower case are the same (`KOMPOU1710`).
- [The choices](#the-ids-of-the-choices) keep the ids of Kompou.
- What scripts of the old packages did, such as files that they wrote, is in no receipt: undo it in `preinstall` or `postinstall`.

### Jobs of launchd

A `.plist` in `MacLaunchDaemonsFolder` or `MacLaunchAgentsFolder` is installed like any other file: macOS starts the job at
the next restart or login. `postinstall` can start it at once.

An upgrade does not stop a job whose `.plist` the new release has too, also when its feature has a new id in
`previousFeatures`. The program of the old release then goes on running, so `postinstall` stops it first:

```sh
#!/bin/sh
job=com.example.synth.helper                  # the Label in the .plist
plist=/Library/LaunchDaemons/com.example.synth.helper.plist
[ -e "$plist" ] || exit 0                     # its feature is not installed
launchctl bootout "system/$job" 2> /dev/null
while launchctl print "system/$job" > /dev/null 2>&1; do sleep 0.5; done
launchctl bootstrap system "$plist"
```

An agent runs in `gui/<uid>` instead of `system`, with the uid of a user who is logged in, and in `user/<uid>` when its
`.plist` has the `LimitLoadToSessionType` `Background`. The uninstaller and `previousFeatures` stop the jobs in all of these.

With `perUserOrMachine` the product can be in the home folder and on the computer, and launchd runs one job for a label in a
domain. An upgrade or the uninstaller at one destination leaves a job alone that was started from the `.plist` of the other.

## What a macOS package cannot install

A `.pkg` installs files and runs its two scripts. The declarations that only Windows Installer
carries out are errors for `pkg` and `dmg` (`KOMPOU1705`), so that a package does not silently
install less than its `.msi`:

- `registry`, `removeRegistry`, `environment`, `services`, `iniFiles`, `extensions`, `classes`,
  `typeLibs`, `shortcuts`, `removeFiles`, `moveFiles`;
- `permissions` and `font` of files, `permissions` of `createFolders`;
- the conditions of features and components, `launchConditions`, `searches`;
- `customActions`, `closeApplications`, `firewall`, `configEdits`, `scheduledTasks`;
- `binaries`, `tables`, `sequences`, `ui.pages`.

Leave them out of the macOS build with `target()`, e.g.
`registry: target() === "msi" ? [...] : undefined`. What a macOS product needs at install time goes
into `macos.pkg.preinstall` and `postinstall`.

`duplicateFiles` and the `configurableDirectory` of features are not supported for macOS yet
(`KOMPOU1706`).

`preinstall`, `postinstall` and `uninstaller.script` run with the shell of macOS, so they need LF line endings
(`KOMPOU1712`). A Git checkout on Windows turns LF into CR LF unless `.gitattributes` says otherwise,
for example `macos/scripts/* text eol=lf`. They run as root (as the user for a package installed
into the home folder); `preinstall` before any file is installed, `postinstall` after all of them.
When `preinstall` fails, nothing is changed; when `postinstall` fails, the new files stay
([When something fails](macos-upgrades.md#when-something-fails)).

## Deployment with a management tool

An MDM, or another tool that runs as root, installs a package with `installer -pkg <package> -target /`, or the same way:

- Use `product.scope: "perMachine"`. A first installation gets the features that are selected by default, an upgrade those that are
  installed. `installer -applyChoiceChangesXML` changes [the choices](#the-ids-of-the-choices).
- `perUserOrMachine` is installed for the computer. Features in the home folder of a user are another installation of the product
  and stay as they are: root does not see their receipts, so they do not count in the choices either.
  The installer looks in the home folder that `HOME` names, and `sudo` on macOS keeps that of the user: with plain `sudo installer`
  the features in your home folder do count. Test with `sudo -H installer`, which sets `HOME` to that of root.
- Do not use `perUser`. `installer -target /` does not refuse such a package: it installs the files into `/Library`, with
  receipts for the computer, and root has no session to install into a home folder from (seen on macOS 26).

### The ids of the choices

The choice of a feature has the id `<identifier>.<feature id in lowercase>`, as its package unless
[`packageIdentifiers`](#packages-of-another-tool) gives that another one. This file selects the feature
`Presets` of `com.example.synth`; 0 clears it:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<array>
  <dict>
    <key>choiceIdentifier</key><string>com.example.synth.presets</string>
    <key>choiceAttribute</key><string>selected</string>
    <key>attributeSetting</key><integer>1</integer>
  </dict>
</array>
</plist>
```

`installer -showChoicesXML -pkg <package> -target /` lists the choices without installing anything. It also shows choices that Kompou
makes for itself, with a `$` in the id (`...$files`, `...leftout$1`, `...previous$1`). Do not set those: their ids can change in
any version.

## Uninstalling

macOS does not uninstall a `.pkg` ([uninstall.md](uninstall.md) compares the formats of Windows, macOS and
Linux). It only keeps a receipt per component package, with its version and the paths it installed. So
`kompou build --target pkg` writes an uninstaller next to the package, and `--target dmg` writes one into the disk image:

```text
Example Synth.pkg
Uninstall Example Synth.pkg     "Uninstall " and the name of the package
```

The uninstaller is a package without files, whose script removes the product. A disk image brings it along. Ship the one of
a `.pkg` with the product, or offer it as a download: the user opens it like any other package, or runs
`sudo installer -pkg "Uninstall Example Synth.pkg" -target /`
(`-target CurrentUserHomeDirectory` without `sudo` for `product.scope: "perUser"`). Installer calls what it
does an installation; the title and the pages of the package say that it uninstalls.

With `product.scope: "perUserOrMachine"` the user chooses the destination, as for the product, and the uninstaller removes
the product from there. A package cannot choose the destination itself, so the uninstaller says first when the product is in the
home folder of the user, only or too. When the product is not at the destination but at the other one, it stops with an error.

It reads the receipts on the Mac, not the list of files of the build, so it also removes another release of
the product (with the same package ids, also one that another tool built), or an installation with some of the
features. In this order, it

1. stops the [jobs of the product](#jobs-of-launchd) in `MacLaunchDaemonsFolder` and `MacLaunchAgentsFolder`, those of
   agents for every user, except a job started from the other destination of `perUserOrMachine`;
2. runs `macos.pkg.uninstaller.script`;
3. deletes the files in the receipts of the product, except those that the receipt of another product has
   too;
4. deletes the folders that are empty then, except those of macOS, such as
   `/Library/Audio/Plug-Ins/VST3`, and those that the receipt of another product has too. A folder with files
   of the user stays;
5. deletes the receipts.

When a job does not stop within 30 seconds, the script of the product fails or a file cannot be deleted, the
uninstaller stops with an error and the receipts stay, so that it can run again. What it did is in
`/var/log/install.log`, in lines with `uninstall:`. The uninstaller itself leaves nothing behind.

As root, it does not follow a symbolic link that a user can have made. Below a folder that users can change, such as
`/Users/Shared` or a folder that belongs to a user, a link could lead it to a file of another product or of macOS. A file
behind such a link stays, the log says `kept, a user can change where its folder leads`, and the uninstallation goes on. So
when a user moved a folder of the product from there to another disk, and put a link in its place, the moved files stay.
A link in a folder that only administrators can change, such as `/Library/Audio/Plug-Ins`, is followed. The same holds for
the scripts that remove a feature in an upgrade.

It also stops, before it changes anything, when it cannot read the receipt of another package on the Mac: that
package may have some of the same files. The log names the package. Install that package again, or delete its
damaged receipt with `sudo pkgutil --forget <package id>`, and run the uninstaller again.

`pkgutil` does not list a package whose receipt has lost its `.bom` file (in `/private/var/db/receipts`), so the uninstaller
does not know that package: it deletes a file that both have. Installing that package again brings the file back.

```ts
uninstaller: {
  script: "macos/scripts/uninstall",   // undoes what postinstall and the product did
},
```

- No receipt says what `postinstall` or the product itself wrote. `script` deletes it: it runs as root (as the
  user for a package in the home folder), with the arguments of `postinstall`, before any file is deleted. A
  build with a `postinstall` and no `script` warns (`KOMPOU1713`). Settings and presets in the user's
  `~/Library` are the user's: keep them.
- It also removes the [features of earlier releases](#renamed-and-removed-features) in `macos.pkg.previousFeatures`.
- `uninstaller: false` writes no uninstaller.

An upgrade needs no uninstaller: install the new `.pkg` over the old one, with the same `identifier`. It selects
[the features that are installed](#features-components-and-files), and removes those that the release or the user dropped
([macos-upgrades.md](macos-upgrades.md)).

To look at the receipts (`--volume "$HOME"` for those of the home folder):

```console
pkgutil --pkgs | grep '^com\.example\.synth\.'    # the packages of the product
pkgutil --files com.example.synth.main            # the files and folders of one, relative to /
```

`pkgutil --only-files` leaves out some files whose names are not ASCII (seen on macOS 26.6 with `é` and
`プ`), also for packages of Apple's `pkgbuild`: do not delete files by that list.

### An older package over a newer one

macOS itself installs an older `.pkg` over a newer one without a warning. A package of Kompou refuses that, as its `.msi`
does: when a feature of the package is installed in a newer version, Installer shows `majorUpgrade.downgradeErrorMessage`
(with `[ProductName]`, `[ProductVersion]` and `[Manufacturer]` filled in) and ends, and the command `installer` fails with
it. The same version installs again.

- `majorUpgrade: { allowDowngrades: true }` lets an older package replace a newer one, and the files that only the newer
  release has are deleted then. So do `majorUpgrade: false` and an empty `downgradeErrorMessage`.
- The version is that of the packages (`macos.pkg.version`, else `product.version`), compared number by number. When an
  earlier installer of the product, made with another tool, has the same package ids and higher numbers, allow downgrades
  in the release that replaces it.
- With `product.scope: "perUserOrMachine"`, a newer version for the computer or in the home folder of the user stops the
  installation into either: the check comes before the user chooses.
- A newer release whose features all have other ids is not found.

## Inside a .pkg

A `.pkg` is a product archive (xar), the format of Apple's `productbuild`:

```text
Distribution                the title, pages, choices and packages (installer-gui-script)
Resources/                  welcome, readme, license, conclusion and background, renamed after their key
Resources/<language>.lproj/ with several cultures: the pages that differ, and the texts (Localizable.strings)
<Feature>.pkg/PackageInfo   the identifier, version and install location ("/") of a component package
<Feature>.pkg/Bom           the files of the package, with modes, sizes and checksums
<Feature>.pkg/Payload       the files (cpio, gzip)
preinstall.pkg/Scripts      macos.pkg.preinstall, in a package of its own that installs first
<Feature>-leftout.pkg/Scripts
                            the script that removes a feature that the user cleared, before the files are installed
<Old>-previous.pkg/Scripts  the script that removes a feature of macos.pkg.previousFeatures, after the files are installed
postinstall.pkg/Scripts     macos.pkg.postinstall, in a package that installs last
```

The [uninstaller](#uninstalling) is a `.pkg` with one package, `uninstaller.pkg`, that has only a PackageInfo
and Scripts: `postinstall`, which Kompou writes, and `uninstall`, the script of the product.

The same definition and files give the same `.pkg`, byte for byte, on Windows, macOS and Linux,
except for the time written into it: the time of the build, or `SOURCE_DATE_EPOCH` (seconds since
1970) when it is set. Set it, for example to the time of the release commit
(`git log -1 --format=%ct`), to reproduce a package exactly. The version of Kompou is written into
each PackageInfo (`generator-version`).

## Inside a .dmg

A `.dmg` is a compressed disk image (UDIF, zlib: the "UDZO" format of `hdiutil`) of one Mac OS
Extended volume:

```text
<volumeName>/
  <product.name>.pkg         the installer package, as --target pkg writes it (signed with --signing)
  Uninstall <product.name>.pkg
                             the uninstaller, the same way, unless macos.pkg.uninstaller is false
  .background/<picture>      macos.dmg.background (hidden)
  .DS_Store                  the Finder window: its size, the icon view and size, the picture, the
                             places of the icons of the packages (hidden)
```

When the disk image is opened, the Finder shows the window of the volume. The volume is "Mac OS
Extended (Case-sensitive)" (HFSX) without a journal: it is read-only in a UDZO image, and the
case-sensitive form keeps the order of names simple, so that every platform writes the same bytes.
Its files belong to "unknown" (the user who mounts it sees them as their own). As for a `.pkg`, the
same definition gives the same `.dmg` on Windows, macOS and Linux, and every date in it is the time of
the build or `SOURCE_DATE_EPOCH`.

Kompou writes the volume (HFS+, Apple's Technical Note TN1150), the `.DS_Store` and the image itself
on its own, so a `.dmg` can be built on Windows and Linux; `hdiutil` is not needed.

### How the packages are checked

To test a package of your own, [extras/tart-e2e](../extras/tart-e2e/README.md) installs, checks and uninstalls it in a
disposable macOS VM. The rest of this section is about Kompou's own test packages.

The tests of every build (`ctest -R macos`) build test packages and disk images twice, compare them, and read them back: the packages
with libarchive (`bsdtar`), the disk images with 7-Zip where it is installed (the image's checksums, its volume, and the `.pkg` on it,
which must be the `.pkg` of `--target pkg`).

The workflow [macos-pkg.yml](../.github/workflows/macos-pkg.yml) goes further. It is started by hand, and is a part of
[test.yml](../.github/workflows/test.yml) at the level `full`, there without the signing with the Developer ID.

![macos-pkg.yml: the packages built by every kompou, compared, read and installed on macOS, then signed with the Developer ID](images/macos-pkg.svg)

[tests/macos/ci/build-pkgs.sh](../tests/macos/ci/build-pkgs.sh) builds its packages:

- the key test, with pages, scripts and one file;
- an audio plug-in in three formats, and six products for upgrades, one of them a bundle with a framework: each in two releases;
- a package for one user;
- a product whose earlier release another tool built, with `packageIdentifiers`;
- two products with a file in common, for the uninstaller;
- a package in three languages;
- the disk images of the key test and of the plug-in.

What the workflow does with them:

- **The same bytes.** The `kompou` of every release build makes them: Windows x64, x86 and ARM64, macOS arm64 and x86_64, and Linux x64
  and arm64, each with glibc and with musl. All must be the same
  ([compare-pkgs.sh](../tests/macos/ci/compare-pkgs.sh)). The x86 and the x64 `kompou.exe` also build packages with a file of more
  than 4 GiB and with 100,000 files ([large-pkgs.sh](../tests/macos/ci/large-pkgs.sh)).
- **Other readers, on Linux.** [tests/macos/pkg-reader](../tests/macos/pkg-reader/src/main.rs) reads the Distribution, each PackageInfo
  and Payload with the Rust crate `apple-flat-package`, and the `lsbom` of stuckliste lists each Bom, which must name what its Payload
  holds. stuckliste is GPL-3.0: the workflow installs and runs it, and Kompou neither contains nor links its code.
- **Installations, on macOS** ([install-check.sh](../tests/macos/ci/install-check.sh)). Apple's `pkgutil` expands the packages, its
  `lsbom` lists the Boms, and `installer` installs them, for the whole computer and into the home folder. This checks
  - where the files go, their modes and owners, the choices selected by default and changed, the scripts before and after the files,
    and the receipts;
  - an upgrade: it must install the features that were installed, with the files of a feature above another one, remove those that are
    cleared, and remove, rename and split the features of `previousFeatures` and stop their jobs of launchd;
  - a release over an older one, and the older one over it, which is refused unless the definition allows it. The files of the other
    release must be gone, in folders and in bundles, and a file of the user's kept. In a bundle with a framework, the links, files and
    folders must be those of the release;
  - a product with `packageIdentifiers`, over a release that `pkgbuild` built
    ([identifiers-check.sh](../tests/macos/ci/identifiers-check.sh));
  - the languages: the title, the names of the features and the message of an older package must be in the user's.
- **The uninstallers, on macOS** ([uninstall-check.sh](../tests/macos/ci/uninstall-check.sh)): what goes and what stays (files of the
  user and of other products, the folders of macOS), daemons and agents, the home folder, a product for either destination, symbolic
  links, the receipts, a script or a deletion that fails, a release that `pkgbuild` built, and a damaged receipt of another package.
  `macos.uninstall-script`, a test of the builds for macOS and Linux, runs the script of an uninstaller with a stand-in for `pkgutil`
  ([UninstallScript.cmake](../tests/macos/UninstallScript.cmake)).
- **The disk images.** On macOS, `hdiutil` verifies and mounts them, the Python packages `ds_store` and `mac_alias` read the `.DS_Store`
  (the window, the icons, the picture), and `installer` installs the package from the mounted volume and removes it with the
  uninstaller there ([dmg-check.sh](../tests/macos/ci/dmg-check.sh)). On Linux, 7-Zip tests them and unpacks their volumes, and
  `fsck.hfsplus` of hfsprogs checks the volumes ([check-dmgs.sh](../tests/macos/ci/check-dmgs.sh)). 7-Zip, hfsprogs and the Python
  packages are run by the workflow only.

#### Signing

The tests of a build (`ctest -R sign.pkg`) sign with throwaway certificates or ad hoc:

- `sign.pkg-e2e` signs the plug-in package with [rcodesign](signing.md#macos-packages), in one build and step by step, and reads the
  signatures back.
- `sign.pkg-nested` signs a bundle with a framework, helpers and an app inside with rcodesign, and looks for the hardened runtime in
  each ([SignNested.cmake](../tests/macos/SignNested.cmake)). Both need rcodesign, which CI downloads.
- `sign.pkg-apple`, on macOS only, signs such a bundle ad hoc with Apple's `codesign`, which then verifies what is in the package, and
  expects the app to keep its entitlements ([SignApple.cmake](../tests/macos/SignApple.cmake)).

In the workflow, [sign-pkgs.sh](../tests/macos/ci/sign-pkgs.sh) builds the plug-in package, its disk image, and a bundle with a
framework and an app with an entitlement. The windows and linux jobs sign them with self-signed certificates, and ad hoc. Started from
main, the workflow then waits for an approval and signs them again with the Developer ID certificates of the environment
`signing-macos`: on Windows with rcodesign, on macOS with Apple's tools (`"signer": "apple"`), and on Linux with rcodesign. With the
input `only-signing` it does only this part, on any branch that the environment allows
([releasing.md](releasing.md#the-signing-environments)).

They are notarized when the environment has the secrets for it. Without them the job passes with a warning, and its packages are not
notarized.

| Secrets | Used by |
| ------- | ------- |
| App Store Connect API key: `KOMPOU_NOTARY_KEY`, `KOMPOU_NOTARY_KEY_ID`, `KOMPOU_NOTARY_ISSUER` | rcodesign and Apple's tools |
| Apple ID: `KOMPOU_NOTARY_APPLE_ID`, `KOMPOU_NOTARY_TEAM_ID`, `KOMPOU_NOTARY_PASSWORD` | Apple's tools only |

[signature-check.sh](../tests/macos/ci/signature-check.sh) then checks the signed files on macOS:

- the `.pkg` and its uninstaller with `pkgutil --check-signature` and `spctl` (Gatekeeper accepts only a notarized one);
- the bundles that `installer` installs with `codesign`: the hardened runtime, the certificate or the ad hoc signature, and the
  framework inside a bundle. The uninstaller has to remove them;
- the app in the bundle: it has to keep its entitlement and to run. It is in the repository, signed ad hoc
  ([make-entitled-app.sh](../tests/macos/tools/make-entitled-app.sh) makes it);
- the `.dmg` with `codesign`, `spctl` and `stapler`.

#### What has passed

| Checked | On |
| ------- | -- |
| the checks on macOS, with the command `installer` in a VM | macOS 26.6 and 13.7 on arm64 |
| the workflow, on 2026-12-20 | the newest macOS of GitHub, and macOS 15 on arm64 and on Intel |
| packages with files of more than 4 GiB, and one with 300,000 files | macOS 26.6 |
| the packages signed with Developer ID certificates and notarized by Apple, on 2026-12-20 | macOS 26 on arm64, macOS 15 on arm64 and on Intel |

macOS 14 was not checked, nor anything older than 13.

- On macOS 26.6, the pages of Installer were looked at too: the destination (the computer or the home folder), the check boxes of an
  upgrade in the home folder, a feature that is cleared, and an older package that is refused.
- The notarized files were the plug-in package, its uninstaller, its disk image, and the bundle with a framework, symbolic links and an
  app, signed by rcodesign on Windows and on Linux, and by Apple's tools on macOS. Gatekeeper accepted them with the ticket stapled,
  `codesign --verify --deep --strict` accepted the bundle after the installation, and the app kept its entitlement and ran.
- A whole product passed on 2026-12-20, in VMs with macOS 26.6.2: Kompou Tremolo, an audio effect made up for this with JUCE (VST3, Audio
  Unit, a standalone app that uses the microphone, and presets, each a feature; not in the repository). Signed ad hoc, it was installed,
  upgraded, refused when older, and uninstalled. Signed with the Developer ID by `"signer": "apple"` and notarized, its `.dmg` was
  downloaded with Safari and used by hand: Gatekeeper accepted the image and the app, the app kept its entitlement on arm64 and x86_64,
  `auval` validated the Audio Unit, and the uninstaller kept the user's presets and settings.

#### The checks in a VM

The linux and macos jobs also run without GitHub Actions, on a Mac with Apple silicon:
[tests/macos/local/run.sh](../tests/macos/local/run.sh) runs the steps of the linux job in Docker (`linux.sh`), then those of the macos
job in a fresh macOS VM of [Tart](https://tart.run) (`macos.sh`, which deletes the VM at the end), and writes the logs and
`install.log` to `build/macos-local`. Docker and Tart may be on two machines: `linux.sh` on one, `macos.sh` on the Mac with what it
wrote. The windows job has no local counterpart.

In such a VM:

- `auval` finds an Audio Unit only in the session of the screen, not over SSH: `sudo launchctl asuser <uid> sudo -u <user> auval ...`.
- The image has Gatekeeper off, and `spctl --global-enable` turns it on for the App Store only (`spctl --status --verbose`: "developer id
  disabled"): it then rejects notarized software too. Choose "App Store & Known Developers" in System Settings, Privacy & Security, the
  default of a Mac. `macos.sh` uses the command only, which is enough for its self-signed packages.

## Importing a .pkg or a .dmg

> **Status: experimental.** `kompou import` of a `.pkg` or `.dmg`, and `kompou diff` of two `.pkg` files, are built only into a kompou
> configured with the CMake option `KOMPOU_MACOS_IMPORT` ([Enabling the import](#enabling-the-import)). The released kompou is built
> without it, and refuses these files (`KOMPOU0005`). A minor version may change them ([compatibility.md](compatibility.md#experimental)).

`kompou import` turns a `.pkg` or `.dmg` that Kompou built back into a definition, with the files it installs
([cli.md](cli.md#a-pkg-or-a-dmg)); one of another tool is [below](#importing-a-pkg-of-another-tool). Built again by the same version of Kompou with the time of the original (the import prints
it; set the environment variable `SOURCE_DATE_EPOCH` to it), the definition gives the same bytes: the package, its uninstaller
and the disk image. A product whose definition is lost can be built again from its release this way.

```console
$ kompou import "Unit Synth.dmg" -o imported/installer.ts
$ SOURCE_DATE_EPOCH=1700000000 kompou build imported/installer.ts --target dmg -o rebuilt.dmg
$ cmp "Unit Synth.dmg" rebuilt.dmg
```

When the bytes of two `.pkg` files differ, `kompou diff` says where ([cli.md](cli.md#two-pkg-files)).

### Enabling the import

The readers of `.pkg` and `.dmg` files are compiled only with `-DKOMPOU_MACOS_IMPORT=ON`:

```console
cmake --preset x64 -DKOMPOU_MACOS_IMPORT=ON                                       # Windows
cmake --preset macos-rust -S porting/macos/rust -DKOMPOU_MACOS_IMPORT=ON          # macOS
cmake --preset linux-rust -S porting/linux/rust -DKOMPOU_MACOS_IMPORT=ON          # Linux
```

It needs the [macOS targets](#a-kompou-without-the-macos-targets), which are on by default: `KOMPOU_MACOS_TARGETS=OFF` with
`KOMPOU_MACOS_IMPORT=ON` stops the configure step.

Without the option (the default, and the release presets `*-all-hosts`), `kompou import` of a `.pkg` or `.dmg` and `kompou diff` with one
stop with `KOMPOU0005`. Everything else is the same either way:

- the `.msi`, `.pkg` and `.dmg` files that kompou builds and signs, byte for byte;
- `kompou import` and `kompou diff` of `.msi` files;
- definitions: also `macos.pkg.packageIdentifiers`, which the import writes, works in every kompou with the macOS targets.

### What comes back

| From | To |
| ---- | -- |
| the title of the Distribution, the version and the identifiers of the packages | `product.name`, `product.version` (a `macos.pkg.version` becomes it), `macos.pkg.identifier` |
| the choices: their ids, titles, descriptions, and whether they are selected and can be cleared | `features` with `title`, `description`, `level` and `allowAbsent`, and their tree |
| the Payload of each feature's package | its files, below `files/<Feature>/` with their paths on the Mac; `directories` below the [macOS folders](#folders) |
| the scripts packages | `macos.pkg.preinstall` and `postinstall`, in `macos/` |
| `Resources/` | `welcome`, `readme`, `license`, `conclusion` and `background` (with `dark`, `alignment` and `scaling`), in `macos/`; an `.rtfd` page is a folder there |
| the languages of a package with [several](#several-languages), `Resources/<language>.lproj/` | `macos.pkg.cultures`; the texts in `strings/<culture>.json`, for [`loc()`](localization.md#loc); the pages and pictures that differ in `macos/<language>/` |
| the packages of earlier features | `macos.pkg.previousFeatures` |
| identifiers of packages that are not the default ones | `macos.pkg.packageIdentifiers` |
| the folders of the uninstaller's script | `macos.pkg.installLocations` |
| the checks of the Distribution | `product.scope`, `hostArchitectures`, `minimumSystemVersion`, `majorUpgrade` (its message, or `allowDowngrades`) |
| the uninstaller next to the `.pkg` (`--uninstaller` for another file) | `macos.pkg.uninstaller`: its script in `macos/uninstall`, or `false` when a `.dmg` has none; its language sets `product.language` |
| the volume of a `.dmg`, its `.background/` and `.DS_Store` | `macos.dmg`: `volumeName`, `background` (in `macos/dmg/`), `window` and `iconSize` |

What a package does not hold is made up, and listed at the top of `installer.ts`:

- `product.manufacturer` (the second part of the identifier) and `product.upgradeCode` (made from the identifier). Give them
  the values of the product's `.msi` when it has one.
- The components: one per folder of a feature, named after the folder. A `.pkg` has no components, and they do not change it.
- The regions of the languages: a package has `en` or `ja`, and `macos.pkg.cultures` gets the usual culture, `en-US` or `ja-JP`
  (another one when the package has that too). It gives the same package.
- The ids of the texts in `strings/`: `ProductName`, `MainTitle` for the title of the feature `Main`, and so on.
- The ids of the directories, and of the macOS folders of `installLocations`: any id gives the same package.

What is not kept:

- The signature of the package. Build with `--signing` to sign the rebuilt one ([signing.md](signing.md#macos-packages)).
- What another version of Kompou writes differently. The version that built the package is in its PackageInfo
  (`generator-version`), and the import names it when it is not the running one.

Packages that are not read:

- Packages whose Payload is not compressed with gzip (`KOMPOU8001`): those of `pkgbuild --compression latest`, and Apple's own.
  `--compression legacy` writes one that is read.
- Packages with hard links whose data the archive has only once (`KOMPOU8001`): those with a Payload in the `newc` format of cpio.
  `pkgbuild` stores the data with each name, and its packages are read.
- Packages that install no files (`KOMPOU8005`), as those that only run a script.
- The uninstaller itself (`KOMPOU8008`): import the installer package next to it.
- Disk images with an application to drag into a folder instead of a `.pkg` (`KOMPOU8006`), with an APFS volume, compressed
  with something other than zlib (bzip2, LZFSE, LZMA), or encrypted (`KOMPOU8010`). `hdiutil convert <image> -format UDZO -o
  <new image>` gives one that is read, if it has a Mac OS Extended volume; or copy the `.pkg` out of the image and import it.

The import runs nothing of the package, but the definition builds a package with its scripts: read them, in `macos/`, before you
install one that you made from a package of someone else.

### Importing a .pkg of another tool

A `.pkg` of `pkgbuild` and `productbuild`, or of a program that writes the same format, gives a definition too. A package built from
it installs the same files, and macOS takes it as an upgrade of the old one, because its packages have the same identifiers. It is
not the same package: build it and look at what differs.

```console
$ kompou import "Demo Suite.pkg" -o imported/installer.ts
$ kompou build imported/installer.ts --target pkg -o rebuilt.pkg
$ kompou diff "Demo Suite.pkg" rebuilt.pkg
```

| From | To |
| ---- | -- |
| each component package with files | a feature, named after the package (`Main` for a component package alone), with its identifier in `macos.pkg.packageIdentifiers` |
| the install-location of the package | part of the paths: `./Demo.app` for `/Applications` is `/Applications/Demo.app` |
| a folder that is under no [macOS folder](#folders), as `/usr/local/lib` | `macos.pkg.installLocations` |
| choices with a title | features with `title`, `description`, `level` and `allowAbsent`; a choice with several packages is a feature with one below it for each |
| choices without a title or that are not shown, `customize="never"` | hidden features, or none when they have no package |
| the version of the packages | `product.version`, one for all: the highest one when they differ |
| the `<product>` id | `macos.pkg.identifier`; made from the identifiers of the packages when there is none |
| `Resources/`, also with folders such as `Japanese.lproj` | the pages, `background`, `macos.pkg.cultures` and `strings/` |

The import lists what the definition does not have, and warns about what the product may need:

- Scripts (`KOMPOU8011`). Each component package can have its own, and a package of Kompou has one `preinstall` and one `postinstall` for
  the whole product. They are in `macos/scripts/<package>/`; write those of the definition ([macos.pkg](#macospkg)) from what is still needed.
- Special files, files at the root of the disk, and links to something that is not in the same package (`KOMPOU8012`): a `postinstall`
  can make them.
- Packages that the Distribution takes from another file or address (`KOMPOU8013`).
- Versions (`KOMPOU8014`). The packages in one `.pkg` can have versions of their own; a definition has one for all of them, and the import
  takes the highest. A version such as `1.2b3` becomes `1.2`. The files are the same, but the receipts on the Mac get that version.
  Give the next release one that is higher than all versions of the old package.
- Modes and owners. Kompou writes files as `root:wheel` with 0644, programs and scripts with 0755 ([Features, components and files](#features-components-and-files)). The
  import names the files that had others, those with a set-user-ID bit first.
- Rules for bundles: a package of `pkgbuild` can follow an application that the user moved, and keep a newer one. One of Kompou
  always writes its files to their folder.
- JavaScript of the Distribution, such as checks before the installation. The Distribution is in `macos/scripts/Distribution.xml`.
- A restart at the end, applications to close, a folder that the user chooses, other conditions on the Mac.

The definition has the [uninstaller](#uninstalling) that Kompou writes by default, which the old product may not have had. For a
product that goes on with Kompou, see also [Packages of another tool](#packages-of-another-tool).

The tests `import.pkg-*` and `import.dmg-*` build test definitions, import them, build them again and compare the bytes
([tests/macos/ImportRoundtrip.cmake](../tests/macos/ImportRoundtrip.cmake)); `import.pkg-other-tools` does it with packages of Apple's tools, on a Mac,
and `kompou diff`; `macos.readers` imports crafted ones. They are in a build with `KOMPOU_MACOS_IMPORT`; one without it has
`macos.not-built-import`, `macos.not-built-import-dmg` and `macos.not-built-diff`, which check the refusal. `macos.import-separation`, in every build, keeps the readers apart from the
rest of Kompou: only `src/cli/Commands.cpp` calls them, inside `#if KOMPOU_MACOS_IMPORT`, and a kompou without the option has none of
their code. [macos-import.yml](../.github/workflows/macos-import.yml), started by hand, runs all of them on Windows, macOS and Linux.

## A kompou without the macOS targets

kompou has the macOS targets by default. The CMake option `KOMPOU_MACOS_TARGETS` leaves them out:

```console
cmake --preset x64 -DKOMPOU_MACOS_TARGETS=OFF                                     # Windows
cmake --preset macos-rust -S porting/macos/rust -DKOMPOU_MACOS_TARGETS=OFF        # macOS
cmake --preset linux-rust -S porting/linux/rust -DKOMPOU_MACOS_TARGETS=OFF        # Linux
```

With `OFF`, kompou contains neither the writers of `.pkg` and `.dmg` files nor the signing of them, and has no table from the
Unicode Character Database (src/dmg/HfsUnicodeTable.inc, src/pkg/NameTable.inc). It does not link miniz either, unless it has the
[Linux targets](linux.md#enabling-the-linux-targets). Its license texts and SBOM do not list what is left out. `kompou build --target pkg|dmg`, `kompou stage --target pkg` and `kompou sign --stage pkg` stop with
`KOMPOU0005`, and so do `kompou import` and `kompou diff` of a `.pkg` or `.dmg`, which need [an option of their own](#enabling-the-import) as well. `--target` still knows the names, `kompou targets`
lists them as `not in this build`, `target()` in a definition works, and `kompou init --practice audio-plugin-macos` writes its definition.
Windows Installer packages are the same either way.

A build with the targets has their tests (`macos.*`, `sign.pkg-*`, `sign.dmg-dry-run`, `init.practice-macos`); one without them
has `macos.not-built-*`, which check the refusal. [test.yml](../.github/workflows/test.yml) (level `full`, job `windows-no-macos`) builds the x64
kompou without them and without the Linux targets, and runs those tests, so that the option keeps working. The releases have the targets (the test `release.targets`).

Until v1.2.0 the option was `KOMPOU_EXPERIMENTAL_MACOS`, `OFF` by default. The old name stops the configure step.

## Working on the macOS targets

`install-check.sh`, `uninstall-check.sh`, `dmg-check.sh` and `signature-check.sh` of `tests/macos/ci` install into `/Library` with
`sudo`, and the last one makes the computer trust a certificate. Do not run them on a Mac that is in use: run them in a VM that is
deleted afterwards, as `tests/macos/local/run.sh` does. Builds and `ctest` install nothing.

| What | Where |
| ---- | ----- |
| reading the `macos` section; its types | `src/ir/FromJson.cpp`, `src/ir/Model.h`; `types/msi.d.ts` |
| errors and warnings about the definition | `src/pkg/Check.cpp` |
| the identifiers of the packages | `src/pkg/Identifiers.cpp` |
| from the definition to packages, choices and payloads | `src/pkg/Lower.cpp` |
| the Distribution and its JavaScript | `src/pkg/Distribution.cpp` |
| the languages of a package; reading them back | `src/pkg/Languages.cpp`; `src/pkg/LanguagesReader.cpp` |
| the uninstaller, the removal of features, and their shell script | `src/pkg/Uninstaller.cpp` |
| signing | `src/sign/Signer.cpp`, `src/sign/MacStage.cpp` |
| reading a `.pkg`: xar, cpio, the archive | `src/pkg/XarReader.cpp`, `src/core/CpioReader.cpp`, `src/pkg/Read.cpp` |
| reading a `.dmg`: UDIF, HFS+, `.DS_Store` | `src/dmg/Read.cpp` |
| `kompou import` of a `.pkg` or `.dmg`; what it takes from one of another tool | `src/pkg/Import.cpp`; `src/pkg/OtherTools.cpp` |
| `kompou diff` of two `.pkg` files | `src/pkg/Compare.cpp`, `src/core/PackageDiff.cpp` |
| the packages for the checks; the checks | `tests/macos/ci/build-pkgs.sh`; `tests/macos/ci/*-check.sh` |

The files that read are compiled with `KOMPOU_MACOS_IMPORT` only ([Enabling the import](#enabling-the-import)). The writers must not use them.

What is easy to get wrong:

- The same definition must give the same bytes on Windows, macOS and Linux.
- A package has to upgrade one that an earlier 1.x of Kompou built, and the uninstaller of one has to remove what the other
  installed. Both find it by the ids of the packages (unit test `mac_package_ids_are_frozen`). The checks build both releases with
  one `kompou`. After a change of `Lower.cpp`, `Distribution.cpp` or `Uninstaller.cpp`, build the packages of the last release
  too: run the `build-pkgs.sh` in a checkout of its tag, with its `kompou` (which does not know newer keys of the definitions here).
  Then run `install-check.sh` and `uninstall-check.sh` on a folder with its `*-1.0.pkg` and the new `*-1.1.pkg`.
- The installer makes JavaScript names of choice ids. `.`, `-` and `_` are the same there, and most other characters (`:` for one)
  break the script; `$` works.
- `packageUpgradeAction` knows the receipts of the computer only. For the home folder the script looks for the `.bom`.
- A package without a payload leaves no receipt, and the installer writes the receipts after all scripts: a `postinstall` sees
  those of the release before.
- `pkgutil --files` ends with 0 when it cannot read a receipt, and `--only-files` leaves out some names that are not ASCII.
- When a file is replaced by one whose name differs only in case, the disk keeps the old name. Compare files on a Mac by inode,
  not by name.
- `src/frontend/Frontend.cpp` has a counterpart in `porting/common/src/frontend/`. After a change of a root file that `porting/`
  replaces, change its counterpart and the hash in `porting/common/cmake/RootSources.cmake`, or `porting.check-root` fails.

## Diagnostics

The checks of the macOS targets use the codes `KOMPOU1700`–`1799` (the definition) and
`KOMPOU4100`–`4199` (writing the package and the disk image), and the codes of `.msi` builds where the mistake is the
same (a parent that does not exist, a component without a feature, a missing source file): see
[diagnostics.md](diagnostics.md#macos-packages-kompou17001799).
