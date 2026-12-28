# Practices

A practice says how one kind of product is installed on Windows, macOS or Linux. It covers where each part goes,
what the code depends on and what a build should be checked for, with the source of every fact.
Each practice is one JSON file in the format `kompou-practice/1`
([practice.schema.json](practice.schema.json)). This page is the format; how to use practices is in
[docs/practices.md](../docs/practices.md).

| Practice | For |
| -------- | --- |
| [audio-plugin.json](audio-plugin.json) | audio plug-ins: VST3, CLAP, AAX and LV2 on Windows (Audio Unit is described as macOS-only) |
| [audio-plugin-macos.json](audio-plugin-macos.json) | audio plug-ins: VST3, Audio Unit, CLAP, AAX and LV2 on macOS, built as a `.pkg` or `.dmg` |
| [audio-plugin-linux.json](audio-plugin-linux.json) | audio plug-ins: VST3, CLAP and LV2 on Linux, built as a `.deb` or `.rpm` |

Kompou turns a practice and the user's answers to its `parameters` into a definition
(`installer.ts`): `kompou init --practice <id>` ([docs/cli.md](../docs/cli.md#init-from-a-practice))
and **New installer…** in the **Practices** dialog of kompou-gui. Checking a build against the
practice's `checks` is not built yet: the definition lists them as comments. `kompou practices` and
the **Practices** dialog list the practices.

![A practice and your answers make an installer.ts; kompou build makes the package](../docs/images/practices-overview.svg)

![Where each audio plug-in format goes on Windows, per machine and per user](../docs/images/audio-plugin-folders.svg)

## Kompou's practices and yours

Kompou's own practices (this folder) come with every release as files next to the program. They are not
built into it, so they can be read, and corrected between releases:

| Release | Folder |
| ------- | ------ |
| Windows zip | `practices\` at the package's root |
| macOS | `kompou-gui.app/Contents/Resources/practices` (and `practices/` at the disk image's root for `bin/kompou`) |
| Linux `tar.gz` | `practices/` at the package's root |
| `.deb` and `.rpm` | `/usr/share/kompou/practices` |
| a build of the source tree | `practices/` of the source tree |

`KOMPOU_PRACTICES_DIRECTORY` names another folder for them.

Your own practices are read before Kompou's. A practice of yours with the same `id` as one of
Kompou's is used instead of it (`kompou practices` lists the one that is not used, and why). Kompou
reads, in this order:

1. the paths given with `kompou practices --path <file|folder>`;
2. `KOMPOU_PRACTICE_PATH`: paths separated by `;` on Windows and `:` on macOS and Linux;
3. the paths added with `kompou practices add <file|folder>` or with **Add a practice…** and **Add a
   folder…** in kompou-gui; both programs keep them in the same file, `kompou\practices.json` in the
   folder for your settings (`%APPDATA%`, `~/Library/Application Support`, `$XDG_CONFIG_HOME` or
   `~/.config`);
4. `Kompou Practices` in your Documents folder;
5. Kompou's practices.

![Where Kompou finds practices, in order](../docs/images/practices-search.svg)

A path is a practice file or a folder of them: its `*.json` files, without those of its subfolders
and without `*.schema.json`. Name each file after its `id` (`<id>.json`). Kompou reads only files in
the format `kompou-practice/1` with an `id` and an English `title`; it lists any other file as not
read and gives the reason. `node tools/check-practices.mjs` checks the whole format, but only for the
files of this folder.

## What a practice holds

![The parts of a practice: sources, facts, and what refers to them](../docs/images/practices-anatomy.svg)

| Key | What it is |
| --- | ---------- |
| `sources` | the documentation the facts come from, each with the date it was last read (`checkedOn`). Only the owner of the format or of the platform is a source: its SDK documentation and developer pages, not other companies' pages. `public` documentation can be read by anyone. `restricted` is an SDK whose documentation is for registered developers only. Its `note` says how to get it, and every fact from it tells the reader to look the fact up in the SDK. |
| `facts` | one statement each, in English and Japanese, with its source. Everything else in the file refers to facts by id, so every rule can be traced to a page. |
| `parameters` | what the user answers: names (used in folder names, made safe with `folderNames`), one choice, several choices, or a `folder`. A `folder` is a folder that only a restricted SDK documents. The user looks it up there and enters it, as a path of the practice's platform (`C:\Program Files\Common Files\...`, `/Library/Application Support/...`, `/usr/lib/...`). It has no default and no example, so the practice never gives a folder without a source. A parameter with `target` is asked only when that target is chosen. A `note` (en and ja) is shown with the question: what to know before answering, such as a value with a limit. |
| `scopes` | facts about installing per machine or per user. |
| `targets` | the kinds of artifacts. Each has its `platform`, the artifact's shape (a `bundle` folder installed as a whole, or one `file`), the architecture folders inside a bundle, and where it goes for each scope. That is a standard folder of `msi.d.ts` (a `StandardDirectory`, a `MacFolder` for macOS or a `LinuxFolder` for Linux) and the folders below it, or a `folder` parameter (`{ "parameter": "aaxFolder" }`). The supported targets of a practice are all for one platform, which is the practice's: `windows` makes a definition for a `.msi`, `macos` one for `--target pkg` and `dmg`, `linux` one for `--target deb` and `rpm`. A target with `"supported": false` is described but cannot be installed by the package of that platform (Audio Unit in a practice for Windows). |
| `content` | data that goes with the targets, such as presets, and where an installer puts it. |
| `dependencies` | runtimes the code needs. A practice names a knowledge file (for example [extras/vcredist](../extras/vcredist/knowledge/vcredist.json)) and the strategies from it that suit this kind of product and those that do not. |
| `product` | the name and the manufacturer of a definition made from the practice, with placeholders of name parameters (`"${plugin}"`). Optional: without it, the definition says `My Product` and `My Company`. A practice for macOS also gives `identifier`, the definition's `macos.pkg.identifier` (`"${identifier}"`, a name parameter the user answers with a reverse-DNS name). A practice for Linux gives `packageName`, `maintainer` and `license`, those of the definition's `linux` section, in the same way. |
| `checks` | what a build is checked for. Each check has a kind from a fixed set (`bundleLayout`, `singleFile`, `fileAt`, `fileNotAt`, `peMachine`, `peImports`) or is `manual`, a reminder that cannot be checked from the files. |

A parameter's values say what it is for: a choice or choices among the `targets` chooses the targets
(the others are not installed), a choice among the `scopes` the scope, choices among the
architectures of `archFolders` the architectures. A Linux package is for one processor, so a practice for Linux
asks for it with a `choice`, whose values are those of `product.platform` (`x64`, `arm64`).

Placeholders such as `${plugin}` stand for a name parameter. `${archFolder}` stands for the folder of
each architecture in a bundle.

## Keeping it right

`node tools/check-practices.mjs` checks every practice against the schema. It also checks what the
schema cannot:

- every fact, source and target that the file refers to exists, and each one is used;
- every placeholder names a parameter;
- the supported targets are for one platform, `windows`, `macos` or `linux`; a practice for macOS gives
  `product.identifier`, and one for Linux `product.packageName`, `maintainer` and `license`;
- every parent folder is a `StandardDirectory` of `types/msi.d.ts`, or in a practice for macOS a
  `MacFolder` (and not one for packages per machine only in a location per user), and in one for Linux a
  `LinuxFolder`, with no location per user;
- a folder given by a parameter is a `folder` parameter of that target, whose source is restricted and
  whose title says to look the folder up in the SDK;
- the strategies of a dependency exist in its knowledge file;
- every fact from a `restricted` source says, in English and in Japanese, to look it up in the SDK.

The tests `practices.check` (Windows) and `practices.check` (porting, macOS and Linux) run it.

Read every source again before a release, correct the facts that changed, and update the source's
`checkedOn` and the practice's `checkedOn`. In `audio-plugin.json` and `audio-plugin-macos.json`, the AAX folder is `restricted`.
Avid documents it in the AAX SDK, which only registered developers can read. The practice gives no
folder: the user enters it (`aaxFolder`) after looking it up in the SDK.
