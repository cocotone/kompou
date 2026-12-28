# Practices

A practice says how one kind of product is installed on Windows, macOS or Linux: where each part goes,
what the code depends on, and what to check before a release. Every fact in it comes with its source.
Kompou ships with the practices for audio plug-ins on Windows (`audio-plugin`: VST3, CLAP, AAX and
LV2), on macOS (`audio-plugin-macos`: VST3, Audio Unit, CLAP, AAX and LV2) and on Linux (`audio-plugin-linux`: VST3,
CLAP and LV2), and you can add your own.

From a practice and a few answers, Kompou writes the `installer.ts` of your product. It is an ordinary
definition: you build it with `kompou build` (`--target pkg` or `dmg` for macOS, `deb` or `rpm` for Linux) and change it as you
like.

![A practice and your answers make an installer.ts; kompou build makes the package](images/practices-overview.svg)

- [What is in a practice](#what-is-in-a-practice)
- [Make an installer.ts from a practice](#make-an-installerts-from-a-practice): on the command line, in kompou-gui
- [The installer.ts it writes](#the-installerts-it-writes)
- [Audio plug-ins](#audio-plug-ins)
- [Audio plug-ins for macOS](#audio-plug-ins-for-macos)
- [Audio plug-ins for Linux](#audio-plug-ins-for-linux)
- [Where Kompou finds practices](#where-kompou-finds-practices)
- [Your own practices](#your-own-practices)
- [Not done yet](#not-done-yet)

## What is in a practice

A practice is one JSON file in the format `kompou-practice/1`. Its `facts` are short statements in
English and Japanese, each with the source it comes from. Everything else (the questions, the folders,
the content, the dependencies and the checks) refers to facts by id, so every rule leads back to a page
of the format's or the platform's own documentation.

![The parts of a practice: sources, facts, and what refers to them](images/practices-anatomy.svg)

A `public` source can be read by anyone. A `restricted` source is an SDK whose documentation is for
registered developers only, such as the AAX SDK. Kompou never gives a folder from a restricted source:
the practice asks you for it, and tells you where to look it up.

The format, key by key, is in [practices/README.md](../practices/README.md) and
[practice.schema.json](../practices/practice.schema.json).

## Make an installer.ts from a practice

### On the command line

`kompou practices` lists the practices Kompou finds:

```console
> kompou practices
audio-plugin        Audio plug-ins for Windows (VST3, CLAP, AAX, LV2)
                    vendor: C:\tools\kompou\practices\audio-plugin.json
audio-plugin-linux  Audio plug-ins for Linux (VST3, CLAP, LV2)
                    vendor: C:\tools\kompou\practices\audio-plugin-linux.json
audio-plugin-macos  Audio plug-ins for macOS (VST3, Audio Unit, CLAP, AAX, LV2)
                    vendor: C:\tools\kompou\practices\audio-plugin-macos.json

searched, in this order:
  documents     C:\Users\me\Documents\Kompou Practices
  vendor        C:\tools\kompou\practices
added paths are kept in C:\Users\me\AppData\Roaming\kompou\practices.json
```

`kompou init --practice <id>` makes a project from one. Give each answer with `--set`; a question with
several answers takes them separated by commas:

```console
> kompou init my-plugin --practice audio-plugin --set "vendor=My Company" --set "plugin=My Plug-in" --set formats=vst3,clap,lv2 --set scope=perUser
practice: C:\tools\kompou\practices\audio-plugin.json
create my-plugin/installer.ts
create my-plugin/msi.d.ts
create my-plugin/tsconfig.json
create my-plugin/package.json

esbuild: C:\tools\kompou\esbuild.exe
next: kompou build --validate
optional, with Node.js: npm install (pins esbuild in the project, adds npm run typecheck)
```

When an answer is missing or wrong, nothing is written. `init` exits with code 2 and lists what is
missing, then every question of the practice with its values and default:

```console
> kompou init my-plugin --practice audio-plugin --set formats=vst3,aax
kompou init: give vendor (Company, as the plug-in reports it), such as "My Company"
kompou init: give plugin (Plug-in name (the name of its files)), such as "My Plug-in"
kompou init: give aaxFolder (Folder of AAX plug-ins, as the AAX SDK documentation gives it): look it up in https://developer.avid.com/aax/; Kompou does not know it

the parameters of audio-plugin (Audio plug-ins for Windows (VST3, CLAP, AAX, LV2)):
  vendor  Company, as the plug-in reports it
      e.g. My Company
  ...
  formats  Formats
      some of: vst3, clap, aax, lv2
      default: vst3,clap
      not au: Audio Unit is for macOS only, not in a Windows Installer package
  ...
```

`--practice` also takes a practice file. `--lang ja` writes the comments in Japanese. `--force` writes
over files that are there (without it, `init` skips them). All the options: [cli.md](cli.md#init-from-a-practice).

### In kompou-gui

Open **Practices** in the top bar and choose **New installer…** on a practice. (The top bar's own **New installer…**
makes an example definition, without a practice.) The form asks the same questions. A question that belongs to one format (the AAX folder) appears only while that format is
checked, and a format of another platform, such as Audio Unit, is not offered: the form says why.

Enter the project name, choose the location and **Create**. The app makes a folder with that name in the location, writes
`installer.ts`, `msi.d.ts` and `tsconfig.json` into it and opens `installer.ts` in the Editor. A folder of that name with files in it is not used. The Editor builds a
definition from a practice for macOS into a `.pkg` (or a `.dmg`, if you choose it next to **Build**), and one from a
practice for Linux into a `.deb` (or an `.rpm`).

![kompou-gui: Practices › New installer…, the form, and the new installer.ts in the Editor](images/gui-new-installer.svg)

## The installer.ts it writes

![The parts of the installer.ts made from a practice](images/practice-installer.svg)

1. **The header** names the practice, the date its facts were last checked and your answers.
2. **What your build makes**: one constant per artifact, with the path where your build puts it,
   relative to `installer.ts` (`build/My Plug-in.vst3`). Put the files there or change the paths.
   Content such as factory presets is installed only when you set its constant to a folder.
3. **One section per format**: its folder, then each fact the section follows, with the page it comes
   from. A bundle (a folder such as `My Plug-in.vst3`) is imported as a whole with `importDirectory`.
   Files that need attributes (`desktop.ini` in a VST3 bundle) get them.
4. **Before you ship**: the practice's checks, as comments. Kompou does not run them yet.
5. **The definition**: a new `upgradeCode` (keep it for every later version), the scope, a folder and a
   feature per format. Per user, each component gets a value under `HKEY_CURRENT_USER` as its key path
   (ICE38), through the `userKeyPaths` function at the top of the file. A definition from a practice for
   macOS has the macOS folders (`MacVST3Folder`, ...) and `macos.pkg.identifier` instead, and no key paths:
   a feature is a package of the installer ([macos.md](macos.md#features-components-and-files)). One from a practice for
   Linux has the Linux folders (`LinuxVST3Folder`, ...), `product.platform` and the `linux` section, with a place for
   the packages that your code needs ([linux.md](linux.md#dependencies)).

Then:

```console
> cd my-plugin
> kompou build --validate
```

For macOS: `kompou build --target pkg`, or `--target dmg` for the package in a disk image. A definition
from a practice for macOS builds no `.msi`: its folders are macOS folders. For Linux: `kompou build --target deb` and
`--target rpm`, from the same definition, with a kompou that has the experimental
[Linux targets](linux.md#enabling-the-linux-targets); it builds no `.msi` either.

The definition is yours from here: add a license and dialogs (`ui`), shortcuts, or anything else of
[definition.md](definition.md). Running `init --practice` again skips the `installer.ts` that is there, or writes over it with
`--force`; it never merges your changes.

## Audio plug-ins

The practice `audio-plugin` covers the plug-in formats a Windows Installer package can install. Each
format goes to the folder that its own documentation names, for all users or for the user who installs it:

![Where each audio plug-in format goes on Windows, per machine and per user](images/audio-plugin-folders.svg)

| Question | Answers | Default |
| -------- | ------- | ------- |
| `vendor` | your company, as the plug-in reports it | none |
| `plugin` | the plug-in's name, which is also the name of its files | none |
| `formats` | some of `vst3`, `clap`, `aax`, `lv2` | `vst3,clap` |
| `archs` | some of `x64`, `arm64x`, `arm64ec`, `arm64`, `x86`: the architecture folders inside a VST3 bundle (per machine, 32-bit hosts do not find `x86`) | `x64` |
| `scope` | `perMachine` or `perUser` | `perMachine` |
| `aaxFolder` | only with `aax`: the folder of AAX plug-ins, from the AAX SDK | none |

- **VST3** and **LV2** are bundles: folders installed as they are, with the code for each
  architecture inside (`Contents/x86_64-win/` for x64 in a VST3 bundle).
- **CLAP** is one file.
- **AAX** is a bundle too. Sign it with PACE's tools before the build: shipping versions of Pro Tools
  load only signed plug-ins, and Kompou installs the files as they are. Avid documents
  its folder in the AAX SDK, which only registered developers can read, so the practice asks you for
  it. Enter it as a Windows path below a standard folder (`%CommonProgramFiles%\...`,
  `C:\Program Files\Common Files\...` or `CommonFiles64Folder\...`). The package finds the standard
  folder on the PC that installs it.
- **Audio Unit** is for macOS only, so it is not in a Windows Installer package. The practice says so,
  and neither `init` nor the form offers it.
- **Factory presets** are installed when you set `FACTORY_PRESETS` to a folder of them.

## Audio plug-ins for macOS

The practice `audio-plugin-macos` puts each format in the folder of `/Library` its hosts scan, or of
`~/Library` in a package for one user. Its sources are Steinberg's, Apple's, the CLAP and LV2 projects' and
Avid's pages, as for Windows.

```console
> kompou init my-plugin-mac --practice audio-plugin-macos --set "vendor=My Company" --set "plugin=My Plug-in" --set identifier=com.mycompany.myplugin --set formats=vst3,au,clap
> cd my-plugin-mac
> kompou build --target pkg
```

| Question | Answers | Default |
| -------- | ------- | ------- |
| `vendor` | your company, as the plug-in reports it | none |
| `plugin` | the plug-in's name, which is also the name of its bundles | none |
| `identifier` | the reverse-DNS prefix of the packages (`macos.pkg.identifier`), such as `com.mycompany.myplugin`. Never change it after a release | none |
| `formats` | some of `vst3`, `au`, `clap`, `aax`, `lv2` | `vst3,au,clap` |
| `scope` | `perMachine` (`/Library`) or `perUser` (`~/Library`) | `perMachine` |
| `aaxFolder` | only with `aax`: the folder of AAX plug-ins, from the AAX SDK | none |

| Format | Folder (per machine) |
| ------ | -------------------- |
| VST3 | `/Library/Audio/Plug-Ins/VST3` (`MacVST3Folder`) |
| Audio Unit | `/Library/Audio/Plug-Ins/Components` (`MacComponentsFolder`) |
| CLAP | `/Library/Audio/Plug-Ins/CLAP` (`MacCLAPFolder`) |
| LV2 | `/Library/Audio/Plug-Ins/LV2` |
| AAX | the folder you enter (`aaxFolder`), per machine only |
| factory presets (VST3) | `/Library/Audio/Presets/<vendor>/<plugin>`, per machine only |

- **Every format is a bundle**, installed as it is: the universal binary (arm64 and x86_64) in
  `Contents/MacOS` and `Info.plist` in `Contents`; an LV2 bundle has `manifest.ttl` at its top.
- **The installer** has a package and a choice per format, so the user can leave formats out
  ([macos.md](macos.md#features-components-and-files)).
- **AAX**: enter the folder from the AAX SDK as a macOS path below a folder of macOS that Kompou knows
  (`/Library/Application Support/...`, or `MacApplicationSupportFolder/...`). Sign the `.aaxplugin` with
  PACE's tools before the build.
- **Signing**: an app loads a quarantined plug-in (one downloaded from the internet) only when it is
  notarized, and software distributed with a Developer ID must be notarized. `kompou build
  --target pkg --signing signing.json` signs the bundles and the package and notarizes the package
  ([signing.md](signing.md#macos-packages)).
- **Windows, macOS and Linux**: each practice makes a definition of its own. To build every package from one, use
  `target()` where they differ ([macos.md](macos.md#one-definition-three-targets)), as
  [examples/audio-plugin](../examples/audio-plugin/installer.ts) does.

## Audio plug-ins for Linux

The Linux targets are experimental: building this definition needs a kompou
[built with them](linux.md#enabling-the-linux-targets), which the released one is not. `kompou init` writes it with any kompou.

The practice `audio-plugin-linux` puts each format in the folder for all users that its hosts scan. Its sources are
Steinberg's pages, those of the CLAP and LV2 projects, and the Debian Policy Manual.

```console
> kompou init my-plugin-linux --practice audio-plugin-linux --set "vendor=My Company" --set "plugin=My Plug-in" --set packageName=my-plugin --set "maintainer=My Company <support@example.com>" --set license=LicenseRef-Proprietary --set formats=vst3,clap,lv2
> cd my-plugin-linux
> kompou build --target deb
> kompou build --target rpm
```

| Question | Answers | Default |
| -------- | ------- | ------- |
| `vendor` | your company, as the plug-in reports it | none |
| `plugin` | the plug-in's name, which is also the name of its files | none |
| `packageName` | the name that apt and dnf know the product by (`linux.packageName`), such as `my-plugin`. Never change it after a release | none |
| `maintainer` | who users can write to: `My Company <support@example.com>`. Everyone who has the package can read it | none |
| `license` | the license as an SPDX expression, such as `MIT`; `LicenseRef-Proprietary` for one that SPDX does not list | none |
| `formats` | some of `vst3`, `clap`, `lv2` | `vst3,clap` |
| `arch` | `x64` or `arm64`: the processor of the package | `x64` |

| Format | Folder |
| ------ | ------ |
| VST3 | `/usr/lib/vst3` (`LinuxVST3Folder`) |
| CLAP | `/usr/lib/clap` (`LinuxCLAPFolder`) |
| LV2 | `/usr/lib/lv2`; `/usr/lib64/lv2` in an `.rpm` (`LinuxLV2Folder`) |
| factory presets (VST3) | `/usr/share/vst3/presets/<vendor>/<plugin>` |

- **VST3** and **LV2** are bundles, installed as they are. A VST3 bundle has its shared library in
  `Contents/x86_64-linux/<plugin>.so` (`aarch64-linux` for Arm64), and an LV2 bundle has `manifest.ttl` at its top.
- **CLAP** is one file, the shared library itself.
- **One package has every format.** Linux packages have no choice of features: make a definition per format, each with a
  `packageName` of its own, when users should be able to leave some out.
- **For all users only**: the folders of one user (`~/.vst3`, `~/.clap`, `~/.lv2`) are not for packages.
- **One package per processor**: for both, build twice, with `platform: env("PLATFORM") === "arm64" ? "arm64" : "x64"`
  ([linux.md](linux.md#building-for-linux)), and give each build its own files.
- **Libraries**: name the packages that your code needs in `linux.deb.depends`. In an `.rpm` Kompou does it
  ([linux.md](linux.md#dependencies)).
- **Audio Unit** is for macOS only, so neither `init` nor the form offers it.

## Where Kompou finds practices

![Where Kompou finds practices, in order](images/practices-search.svg)

Yours are read first. A practice of yours with the same `id` as one of Kompou's is used instead of it;
`kompou practices` and the **Practices** dialog list the one that is not used, and why, and every file
they could not read.

Kompou's practices are files next to the program, not built into it:

| Release | Folder |
| ------- | ------ |
| Windows zip | `practices\` next to `kompou.exe` |
| macOS | `kompou-gui.app/Contents/Resources/practices`, and `practices/` at the root of the disk image for `bin/kompou` |
| Linux `tar.gz` | `practices/` at the package's root |
| `.deb` and `.rpm` | `/usr/share/kompou/practices` |
| the source tree | `practices/` |

`KOMPOU_PRACTICES_DIRECTORY` names another folder for them.

## Your own practices

1. Copy a practice, such as [audio-plugin.json](../practices/audio-plugin.json), and give it a new
   `id`. Name the file after it: `<id>.json`.
2. Write its sources, facts, questions and targets. Every fact needs a source; every folder is a
   standard folder of [msi.d.ts](../types/msi.d.ts) (a `MacFolder` in a practice for macOS, a `LinuxFolder` in one for Linux) and the
   folders below it, or a question. The targets of a practice are all for one platform, `windows`,
   `macos` or `linux`; a practice for macOS gives `product.identifier`, and one for Linux `product.packageName`,
   `maintainer` and `license`.
3. Put the file in `Documents\Kompou Practices`, or add it where it is:

   ```console
   > kompou practices add D:\work\my-practices
   > kompou practices
   ```

   In kompou-gui: **Add a practice…** or **Add a folder…** in the **Practices** dialog. Both programs
   keep the same list. `kompou practices remove <path>` takes a path off it.
4. Make an `installer.ts` from it and build it.

Kompou reads a file in the format `kompou-practice/1` with an `id` and an English `title`, and lists
any other file with the reason. For practices in this repository, `node tools/check-practices.mjs`
checks the whole format: every fact, source and placeholder that is referred to exists, every folder is
a standard folder, and every fact from a restricted source says to look it up in the SDK.

## Not done yet

- **Checks.** A practice lists what a build is checked for (`bundleLayout`, `peMachine`, …). Kompou
  does not run them on your build yet: the `installer.ts` lists them as comments, for you to check.
- **Audio plug-ins only.** The practices that come with Kompou are `audio-plugin`, `audio-plugin-macos` and
  `audio-plugin-linux`.
