# Command line

`kompou` makes a project, builds its definition into a package, and reads, compares and signs packages. This page has
every command with its options and exit code.

[init](#init) · [build](#build) · [stage](#stage) · [sign](#sign) · [strings](#strings) · [validate](#validate) ·
[dump](#dump) · [diff](#diff) · [preview](#preview) · [inspect](#inspect) · [import](#import) ·
[practices](#practices) · [targets](#targets) · [guid](#guid)

```
kompou init [dir] [--target msi|pkg|dmg|deb|rpm] [--force] [--types-only]
kompou init [dir] --practice <id|file> [--set <parameter>=<value>]... [--lang en|ja] [--force]
kompou build [installer.ts] [-o out.msi] [options]
kompou stage [installer.ts] -o <staging dir> [--target msi|pkg]
kompou sign --stage payload <staging dir> --signing <signing.json> [--dry-run]
kompou sign --stage msi <package.msi> --signing <signing.json> [--payload <staging dir>] [--dry-run]
kompou sign --stage pkg <package.pkg> --signing <signing.json> [--dry-run]
kompou sign --stage rpm <package.rpm> --signing <signing.json> [--dry-run]
kompou strings <culture> [-o strings/<culture>.json]
kompou validate <package.msi> [--cub darice.cub] [--verbose]
kompou dump <package.msi> [-o tables.json] [--all]
kompou diff <old.msi> <new.msi> [--all] [--no-upgrade-check]
kompou diff <old.pkg> <new.pkg>
kompou diff <old.deb> <new.deb>
kompou preview <package.msi> [-o dir] [--dialog Name]... [--state State] [--set Property=Value]... [--dpi N]
kompou inspect <package.msi> [-o report.json] [--scope machine|user] [--set Property=Value]...
kompou import <package.msi|package.pkg|image.dmg|package.deb|package.rpm> [-o installer.ts] [--force] [--uninstaller <file>]
kompou practices [add|remove <path>] [--path <file|folder>]... [--json]
kompou targets [--json]
kompou guid [count]
kompou <command> --help
kompou --version
```

| Exit code | When |
| --------- | ---- |
| `0` | success; warnings do not fail a command, except in `kompou practices` ([below](#practices)) |
| `1` | there are errors |
| `2` | the command line is wrong: an unknown command, a missing argument, or an option or argument that the command does not take |

`kompou <command> --help` (or `-h`, or `kompou help <command>`) prints the usage and the options of a command and does
nothing else; `kompou --help` prints those of all commands.

An option takes its value after a space or `=` (`--out app.msi`, `--out=app.msi`); a value that starts with `-` needs the
`=`. A command stops at the first option it does not know, before it writes anything, names the closest one and prints its
usage:

```console
> kompou build --validat
kompou build: unknown option '--validat', did you mean '--validate'?
...
```

`build`, `stage`, `sign`, `strings`, `validate`, `dump`, `diff` and `import` also take `--json-diagnostics`: each
diagnostic is one JSON object on a line of stderr ([diagnostics.md](diagnostics.md)).

Before v1.4.0, most commands ignored what they did not know: `--validat` built without the validation, `--validate=false`
validated, and `kompou init --help` wrote a project.

![The kompou commands and what they read and write](images/commands.svg)

On macOS and Linux, `validate` and `build --validate` stop with `KOMPOU5003` (ICE validation needs Windows
Installer), `inspect` takes `--target`, and a few other things differ: see [platforms.md](platforms.md).

## init

Creates `installer.ts` (with a fresh upgradeCode), `msi.d.ts`, `tsconfig.json`, a `README.txt`
payload and `package.json` in `dir` (default: the current directory). Existing files are kept
unless you pass `--force`, except `msi.d.ts`, which is always refreshed. `--types-only` writes only
`msi.d.ts`, which is how you update the types after upgrading kompou.

The `installer.ts` builds as `msi`, `pkg` and `dmg`: it chooses the folder with `target()` and has a `macos` section
([macos.md](macos.md#one-definition-three-targets)). Replace the example `macos.pkg.identifier` with your own before the first
release of such a package. A kompou that has the experimental [Linux targets](linux.md#enabling-the-linux-targets) writes one that
also builds as `deb` and `rpm`, with a `linux` section ([linux.md](linux.md#one-definition-for-every-system)) whose `packageName`,
`maintainer` and `rpm.license` are yours to replace too. `--target` writes an
`installer.ts` for one target instead, without the parts of the others; `pkg` and `dmg` differ only in
the comments that say how to build. An unknown target is `KOMPOU0003`. With `--practice` there is no
`--target`: the practice says what it is for.

init then looks for esbuild the way `build` does. When it finds one, such as the `esbuild.exe`
next to `kompou.exe` from the release zip, it prints its path and the command to build with as the
next step: `kompou build --validate` on Windows, `kompou build --target pkg` on macOS and `kompou build`
on Linux, or the one for `--target`. When it keeps an `installer.ts` that was there, the next step is
that of a `.msi`. When no esbuild is found, init says so and prints the npm command as the next step.

`package.json` is for projects that use Node.js: it lists esbuild (pinned to the version Kompou is
tested with) and TypeScript as devDependencies, so `npm install` puts that esbuild in the project and
`npm run typecheck` runs `tsc`. An existing `package.json` is kept as it is, and init prints the
`npm install --save-dev` command that adds esbuild to it.

### init from a practice

```
kompou init [dir] --practice <id|file> [--set <parameter>=<value>]... [--lang en|ja] [--force]
```

Writes an `installer.ts` that installs your product as a practice says
([practices.md](practices.md)), instead of the example one, with the same
`msi.d.ts`, `tsconfig.json` and `package.json` (no `README.txt`). `--practice` takes the id of a
practice Kompou finds (`kompou practices` lists them) or a practice file. Each `--set` answers one
of the practice's parameters; a parameter with several values takes them separated by commas. A
parameter that is not given takes its default; names and folders have none. When an answer is
missing or wrong, init writes nothing, exits with code 2, and lists what is missing and every
parameter with its values and default. A practice that Kompou does not find is exit code 1.

```
kompou init my-plugin --practice audio-plugin --set "vendor=My Company" --set "plugin=My Plug-in" \
    --set formats=vst3,clap,lv2 --set scope=perUser
```

The `installer.ts` has, at its top, one constant per artifact for the path where your build puts it
(`build/My Plug-in.vst3`, relative to the file). Put the files there, or change the paths, then
`kompou build`. Each folder comes with the practice's facts as comments, with their sources, in
English or in Japanese (`--lang ja`). Content such as factory presets is installed only when you set
its constant to a folder. A per-user package gives each component in the user's profile a value under
`HKEY_CURRENT_USER` as its key path (ICE38). A folder that the practice leaves to the user, such as
AAX's, is entered as a Windows path below a standard folder: `%CommonProgramFiles%\...`,
`C:\Program Files\Common Files\...` or `CommonFiles64Folder\...`. The package resolves the
standard folder on the PC that installs it. The definition does not check your build against the
practice's checks: they are listed at the end as comments.

A practice for macOS, such as `audio-plugin-macos`, writes a definition for `kompou build --target pkg`
(or `dmg`): macOS folders, `macos.pkg.identifier` from the `identifier` answer, and no key paths in
`HKEY_CURRENT_USER`. Its folder answers are macOS paths below a folder of macOS that Kompou knows
(`/Library/Application Support/...`; [macos.md](macos.md#folders)).

```
kompou init my-plugin-mac --practice audio-plugin-macos --set "vendor=My Company" --set "plugin=My Plug-in" \
    --set identifier=com.mycompany.myplugin --set formats=vst3,au,clap
```

A practice for Linux, such as `audio-plugin-linux`, writes a definition for `kompou build --target deb` and `rpm`: Linux folders,
the processor of the package and the `linux` section, from the answers. Building it needs a kompou with the experimental
[Linux targets](linux.md#enabling-the-linux-targets). Its folder answers are Linux paths below a folder that
Kompou knows ([linux.md](linux.md#folders)).

```
kompou init my-plugin-linux --practice audio-plugin-linux --set "vendor=My Company" --set "plugin=My Plug-in" \
    --set packageName=my-plugin --set "maintainer=My Company <support@example.com>" --set license=MIT --set formats=vst3,clap,lv2
```

## build

| Option | Meaning |
| ------ | ------- |
| `installer.ts` | entry file: `.ts`, `.js` (CommonJS or ESM) or `.json`; default `installer.ts` |
| `-o, --out <file>` | output package; default `<entry name>.msi` (`.pkg`, `.dmg`, `.deb`, `.rpm` with `--target`) next to the entry |
| `--target msi\|pkg\|dmg\|deb\|rpm` | what to build: a Windows Installer package (`msi`, the default), a macOS installer package (`pkg`), a macOS disk image with it (`dmg`; see [below](#macos-targets)), a package for Debian and Ubuntu (`deb`) or one for Fedora, RHEL and openSUSE (`rpm`; see [below](#linux-targets)) |
| `--culture <name>[,...]` | build for this culture (`ja-JP`), or once per culture (`en-US,ja-JP,de-DE`); default: from `product.language`, else `en-US` (see [localization.md](localization.md)) |
| `--strings <dir>` | folder of the strings files `<culture>.json`; default `strings` next to the entry |
| `--validate` | run ICE validation afterwards; ICE errors fail the build |
| `--cub <file>` | ICE rules file for `--validate` |
| `--dump-tables[=<file>]` | write all tables as JSON (default `<out>.tables.json`, e.g. `installer.msi.tables.json`) |
| `--dump-ir[=<file>]` | write the evaluated definition as JSON (default `<entry name>.ir.json` next to the entry) |
| `--esbuild <exe>` | esbuild executable |
| `--cahost <dll>` | custom action host DLL to embed instead of the built-in one (from the same Kompou version, `KOMPOU0212`) |
| `--baseline <old.msi>` | check that the new package upgrades the previous release cleanly (see [diff](#diff)) |
| `--signing <file>` | code-sign with this `signing.json`: the files of the package, then the external cabinets, then the package ([signing.md](signing.md)) |
| `--staging <dir>` | with `--signing`: keep the signed copies of the files in this folder (default: a temporary folder) |
| `--payload <dir>` | build from a staging folder that `kompou sign --stage payload` signed (see [stage](#stage) and [sign](#sign)) |
| `--dry-run` | print which files would be signed and why the others are not; builds nothing |
| `--json-diagnostics` | one JSON object per diagnostic on stderr |

The file of `--dump-tables` and `--dump-ir` can also follow after a space when its name ends in `.json`; any other
argument there is taken as the entry file, not as the output.

The build runs these steps:

1. esbuild bundles the entry (`--bundle --format=cjs --platform=neutral --target=es2020`). The
   `"kompou"` import is provided by kompou.
2. QuickJS evaluates the bundle, and the default export becomes the definition.
3. Custom action scripts are bundled separately and checked by the lint rules. The code of the
   deferred, rollback and commit actions is embedded in a private copy of the custom action host
   DLL.

   With `--signing`, the definition is checked first (nothing is signed for a package that cannot
   be built); then copies of the files to sign, the private custom action host among them, are
   signed in a staging folder and take the place of the originals. The input files are not changed.
4. The middle layer turns the definition into tables. It derives GUIDs, key paths, sequence
   numbers and short names, then checks every row against `_Validation`.
5. Kompou builds the cabinets in `File.Sequence` order, then writes the tables, `_Streams` and the
   summary information. External cabinets and uncompressed files (`media.layout`) are written
   next to the package; with `--signing` they are signed before the database is written, and
   their signer certificate is recorded in `MsiDigitalSignature`.
6. Optionally, it compares the package with `--baseline` and runs the ICE rules.
7. With `--signing`, the package is signed last, and every signature is checked: a file that
   should be signed but is not fails the build (`KOMPOU0412`).

**Signing:** the definition's `signing` says what is signed; `signing.json` says who signs (jsign,
signtool or any command, the key, the timestamp servers). Secrets stay in environment variables.
See [signing.md](signing.md).

```console
> kompou build --signing signing.json --dry-run
signing plan for My App 1.2.0:
  sign  pe      bin/app.exe
  sign  pe      bin/core.dll
  skip  pe      vendor/thirdparty.dll                already signed (alreadySigned: "skip")
  skip  -       README.txt                           not a PE file or script
  sign  pe      [custom action host] cahost.dll      changed by Kompou; replaces any signature
  3 file(s) to sign, 0 copied from a signed file, 2 skipped
  then: the package C:\work\out\installer.msi (msi)
> kompou build --signing signing.json
```

**Finding esbuild:** `.ts` definitions need esbuild; plain CommonJS `.js` and `.json` definitions do not. Kompou takes
the first one of:

1. `--esbuild`;
2. `KOMPOU_ESBUILD`;
3. `node_modules/@esbuild/win32-*/esbuild.exe` (macOS: `darwin-*/bin/esbuild`, Linux: `linux-*/bin/esbuild`) in the
   entry's folder or a parent, up to the project's folder;
4. `esbuild.exe` in the folder of `kompou.exe`;
5. `node_modules` in that folder or a parent, by the same rule;
6. `PATH`.

The project's folder is the nearest one with a `.git`, else the nearest one with a `package.json`; without
either, only the entry's folder is searched. Kompou does not look above it, nor in folders where every
user can make files (`/tmp`, `/Users/Shared`): an esbuild there could be another user's.

The project's own esbuild comes before the one next to `kompou.exe` because its `package-lock.json` pins the
version, so every machine and CI bundle with the same esbuild. The release zip has `esbuild.exe` next to
`kompou.exe`, and `scripts/build-cli.bat`, `scripts/build-gui.bat` and `scripts/build-release.bat` put it there
too, so projects without `node_modules` (and machines without Node.js) compile with it.

**Environment:** `env("NAME")` in a definition reads the build environment.

**Cultures:** `{culture}` in `--out`, `--dump-tables`, `--dump-ir` and `--baseline` is replaced by
the culture of the build (`-o out/{culture}/app.msi`). When `--culture` names several cultures and
the path of an output (`--out`, `--dump-tables`, `--dump-ir`) has no `{culture}`, `-<culture>` is added
before its extension: `-o app.msi --culture en-US,de-DE` writes `app-en-US.msi` and `app-de-DE.msi`. The path
of `--baseline` is used as it is, so give it a `{culture}`. Each culture is a complete build.

### macOS targets

With `--target pkg` or `dmg`, the definition is checked for macOS and sees the target through `target()`
([macos.md](macos.md)):

- `pkg` writes an installer package, with its uninstaller (`Uninstall <output>`,
  [macos.md](macos.md#uninstalling)) next to it; `dmg` writes a disk image with both in it.
- `--signing` signs and notarizes them ([signing.md](signing.md#macos-packages)).
- `SOURCE_DATE_EPOCH` sets the time written into them.
- The options of Windows Installer packages (`--validate`, `--cub`, `--baseline`, `--dump-tables`, `--cahost`) are
  refused (`KOMPOU0004`).
- A kompou built without `pkg` and `dmg` ([how](macos.md#a-kompou-without-the-macos-targets)) refuses them
  (`KOMPOU0005`).

### Linux targets

The Linux targets are experimental: only a kompou built with them has them, and the released one refuses them (`KOMPOU0005`,
[how to enable them](linux.md#enabling-the-linux-targets)). With `--target deb` or `rpm`, the definition is checked for Linux and sees
the target through `target()` ([linux.md](linux.md)):

- `deb` writes a package for Debian and Ubuntu, and `rpm` one for Fedora, RHEL and openSUSE, for the processor of `product.platform`.
- `SOURCE_DATE_EPOCH` sets the time written into it.
- `--signing` signs an `.rpm` with `gpg` ([linux.md](linux.md#signing)).
- The options of Windows Installer packages (see above), `--staging` and `--payload` are refused (`KOMPOU0004`), and for a `.deb`
  also `--signing` and `--dry-run`.

## stage

`kompou stage [installer.ts] -o <dir>` evaluates the definition, checks it, and copies the files to
sign into the staging folder `dir`, with the plan in `dir/kompou-stage.json`. It takes the build's
`--culture`, `--strings`, `--esbuild` and `--cahost` options. The folder must be empty or an earlier staging
folder (`KOMPOU0417`).

With `--target pkg` it stages the bundles and Mach-O files of the macOS
package instead ([signing.md](signing.md#macos-packages)); the staging folder then serves only
`kompou build --target pkg --payload` (`KOMPOU0418`).

Use it with [sign](#sign) when the signing credentials live in a separate CI job: that job then runs
nothing but Kompou's signing steps on the staging folder and the package.

```console
> kompou stage installer.ts -o staging
> kompou sign --stage payload staging --signing signing.json      (the job with the credentials)
> kompou build installer.ts -o out/app.msi --payload staging
> kompou sign --stage msi out/app.msi --payload staging --signing signing.json
```

## sign

| Command | What it does |
| ------- | ------------ |
| `kompou sign --stage payload <dir> --signing <file>` | signs the staged files in place and checks their signatures; a folder that is signed already is left as it is |
| `kompou sign --stage msi <package.msi> --signing <file> [--payload <dir>]` | signs the external cabinets next to the package (recording them in `MsiDigitalSignature`), then the package, then checks everything; with `--payload`, also that every file of the package is the signed one |
| `kompou sign --stage pkg <package.pkg> --signing <file>` | signs a macOS installer package with the Developer ID Installer certificate, then notarizes it and staples the ticket when signing.json has `notarization`; a `.pkg` that is signed already is refused (`KOMPOU0421`) |
| `kompou sign --stage rpm <package.rpm> --signing <file>` | signs an `.rpm` with `gpg` ([linux.md](linux.md#signing)); one that is signed already is refused (`KOMPOU0421`) |

`--dry-run` prints what would be signed. A package built with `--payload` before the payload was
signed fails with `KOMPOU0419`; a definition or file that changed after staging, with `KOMPOU0418`.
See [signing.md](signing.md).

## strings

Writes the strings file of a culture with every dialog text id (see
[localization.md](localization.md#dialog-texts)): the built-in texts for English and Japanese,
the English texts to translate for other languages. Without `-o` it prints the file. When the
file exists, its texts are kept and only missing ids are added, so running it after a Kompou
update shows what is new.

```console
> kompou strings fr-FR -o strings/fr-FR.json
wrote strings/fr-FR.json (155 text(s) added, to translate)
```

## validate

Runs the ICE rules from `darice.cub` against a package. Without `--cub`, Kompou looks in:

1. the `KOMPOU_CUB` environment variable,
2. `%LOCALAPPDATA%\kompou\darice.cub` (cache),
3. the Windows SDK: `Windows Kits\10\bin\<version>\x86\MsiVal2*.msi`. It extracts `darice.cub` from
   the installer package without installing it, then caches the file.

Each ICE message is printed with an explanation and a fix when Kompou knows the rule. `--verbose`
also prints informational ICE messages. Set `KOMPOU_ICE_DEBUG=1` to print the raw messages that
msi.dll returns.

The ICE rules are custom actions: Windows Installer runs those of the `.cub` file on this PC. A package that
brings actions of its own for this step is refused (`KOMPOU5004`), so validating a package does not run its
code. A `.cub` file does run: use only one that you trust.

## dump

Writes every table as JSON, sorted by primary key. Binary cells are shown as `{ bytes, sha1 }`; a PE image (a DLL or
EXE, such as the custom action host) also has `pe`: its sections other than the resources, its data directories and
its resources (type, name, language, size, SHA-1), which do not depend on how the resource section is laid out.
Without `--all`, `_Validation` and fields that change on every build (PackageCode, timestamps) are
left out, so two dumps can be diffed.

## diff

Compares two packages table by table (`+` added row, `-` removed row, `~` changed cells), then
checks the upgrade from the old package to the new one:

| Code | Severity | Problem |
| ---- | -------- | ------- |
| `KOMPOU6001` | warning | UpgradeCode changed: the new package does not upgrade the old one |
| `KOMPOU6002` | warning | ProductVersion is lower than the old one (blocked as a downgrade) |
| `KOMPOU6003` | warning | same ProductVersion (first three fields) and ProductCode |
| `KOMPOU6004` | warning | ProductCode unchanged although the version changed |
| `KOMPOU6010` | error | a component GUID now describes a different key path (component rule violation) |
| `KOMPOU6011` | warning | a key path got a new component GUID |
| `KOMPOU6012` | warning | a versioned file's version went down |

Key paths are compared by what they point at (folder path, file name, registry key/value, 32/64-bit),
not by table keys, so renamed ids do not count as changes. `kompou build --baseline old.msi` runs the
same checks right after building. Keep the previous release's `.msi` (or download it in CI) and pass
it on every release build. `--all` also compares `_Validation` and the fields that change on every
build; `--no-upgrade-check` only prints the differences. The exit code is 1 when there is an
error (`KOMPOU6010`).

### Two .pkg files

This comparison is experimental: only a kompou built with `KOMPOU_MACOS_IMPORT` has it, and the released one refuses `.pkg` files
(`KOMPOU0005`, [macos.md](macos.md#enabling-the-import)).

Two macOS packages, of Kompou or another tool, are compared by what they install and show. The output has a section for each
part that differs:

- whether the package is signed, and the certificate of the signer (the signature itself is not checked);
- the Distribution and each PackageInfo, as XML with one element per line and the attributes sorted;
- `Resources/`: texts line by line, other files by their bytes;
- each path of a Payload and of the scripts: its kind, mode, owner and size, and its content or the target of a link; the scripts
  also line by line;
- the other files of the archive, by their bytes.

Component packages are compared by the names of their folders. Two whose names differ are still compared with each other when
they have the same identifier. When their install-locations differ, the paths are those on the Mac: `./a` of a package for
`/Library` is `./Library/a`.

```console
> kompou diff "1.0/Unit Synth.pkg" "1.1/Unit Synth.pkg"
Distribution
  -                     if (!receipt || system.compareVersions(receipt.PackageVersion, "1.0.0") <= 0) continue;
  +                     if (!receipt || system.compareVersions(receipt.PackageVersion, "1.1.0") <= 0) continue;
...
  -   <product id="com.example.kompou.unitsynth" version="1.0.0"/>
...
  +   <product id="com.example.kompou.unitsynth" version="1.1.0"/>
AU-leftout.pkg/PackageInfo
...
```

The times and the Bom (the list of the Payload) are not compared. So two builds of one definition at different times give `no
differences`; to know whether two files are the same, compare their bytes. There are no upgrade checks for a `.pkg`, and `--all`
and `--no-upgrade-check` change nothing. The exit code is 1 only when the packages cannot be compared:

| Code | Severity | Problem |
| ---- | -------- | ------- |
| `KOMPOU6020` | error | a `.pkg` cannot be read: it is damaged, or its Payload is compressed with something other than gzip (`pkgbuild --compression latest`). Two `.dmg` files are not compared: copy the `.pkg` files out of them |
| `KOMPOU6021` | error | the files are not packages of the same kind, a `.msi` and a `.pkg` for one |

### Two .deb or two .rpm files

This comparison is experimental too: only a kompou built with `KOMPOU_LINUX_TARGETS` has it, and the released one refuses `.deb` and `.rpm`
files (`KOMPOU0005`, [linux.md](linux.md#enabling-the-linux-targets)).

Two Linux packages of one format, of Kompou or another tool, are compared by what they say and install. The output has a section for
each part that differs:

- how the files and the control archive are compressed; the names of the parts of a `.deb` that dpkg does not read, such as the signature
  `_gpgorigin`; and whether an `.rpm` is signed (not by whom, and no signature is checked);
- the fields of the control file (`.deb`) or the header (`.rpm`). The relations to other packages, the configuration files of a `.deb`
  and the triggers are lists whose order does not count. `trigger-1(in): bash` is a `%triggerin` on `bash` that runs the script
  `trigger-1`. A description is compared line by line;
- the scripts, line by line; of an `.rpm` also the program that runs them, their flags (`expand` for `%pre -e`), and the priority of a
  file trigger;
- each path: its kind, mode, owner and size, and its content or the target of a link, or that it is another name of a file (a hard
  link); of an `.rpm` also the flags, such as `config` and `ghost`, and the capabilities.

```console
> kompou diff unit-synth-1.0.deb unit-synth-1.1.deb
control
  ~ Version: 1.0 -> 1.1
  - Depends: libc6 (>= 2.34)
  + Depends: libc6 (>= 2.35)
script postinst
  + chmod 0600 /etc/unit-synth/secret.conf
files
  ~ /etc/unit-synth/secret.conf  mode 0644 -> 0600
  ~ /opt/unit-synth/unit-synth  size 81920 bytes -> 86016 bytes
  + /opt/unit-synth/presets/warm.json  file 0644 root:root, 312 bytes
```

The times, the list of MD5 sums and the contents of the parts that dpkg does not read in a `.deb`, and what an `.rpm` says of its build are
not compared. So two builds of one definition at
different times give `no differences`; to know whether two files are the same, compare their bytes. In the `Provides` and `Requires` of
an `.rpm`, `= the version of the package` stands for the version that rpm packages repeat with their own name, which differs in every
release.

There are no upgrade checks, and `--all` and `--no-upgrade-check` change nothing. The exit code is 1 only when the packages cannot be
compared:

| Code | Severity | Problem |
| ---- | -------- | ------- |
| `KOMPOU6020` | error | a package cannot be read: it is damaged, or compressed with something other than gzip, xz or zstd |
| `KOMPOU6021` | error | the files are not packages of the same kind, a `.deb` and an `.rpm` for one |

## preview

Draws the installer dialogs of a package as SVG files, one per dialog, plus an `index.html` that
shows them all. Nothing is installed: Kompou reads the Dialog, Control, ControlCondition,
RadioButton, TextStyle, Binary and related tables and evaluates the conditions against the
package's properties.

| Option | Meaning |
| ------ | ------- |
| `-o, --out <dir>` | output folder; default `<package>-preview` next to the package |
| `--dialog <name>` | render only this dialog (repeatable), e.g. `--dialog LicenseDlg` |
| `--state <state>` | `install` (default), `change`, `repair`, `remove` or `resume`: sets `Installed`, `KompouUIMode`, `REMOVE`, `RESUME` |
| `--set <Property=Value>` | override a property, e.g. `--set LicenseAccepted=1` (repeatable) |
| `--dpi <n>` | lay the dialogs out for a display scale: `96` (100 %, default), `120`, `144` or `192` (200 %); any number from 72 to 480 works |

```console
> kompou preview out/app.msi -o out/app-preview
kompou preview: 22 dialog(s) -> out/app-preview/index.html
```

Directories are resolved like a fresh install on a typical machine (per-user folders for per-user
packages). Progress and feature-tree texts are sample values. Text is measured with the
Windows fonts, so line breaks and sizes match the real dialogs; anti-aliasing differs. See
[ui.md](ui.md#previewing-dialogs).

`KOMPOU7001` means the package has no dialogs, `KOMPOU7004` that a file cannot be written or that a
dialog has a name that leads out of the output folder. Files are not written through links.

## inspect

Reports what a package does to the system, without installing it. The report is a JSON document
(`"format": "kompou-inspect/1"`). The Previewer of [kompou-gui](gui.md) shows the same report. It
works on any `.msi`, not only on packages built by Kompou.

| Option | Meaning |
| ------ | ------- |
| `-o, --out <file>` | write the report to a file; default: stdout |
| `--scope <machine\|user>` | resolve paths for a per-machine or per-user installation; default: what the package asks for (`ALLUSERS`, `MSIINSTALLPERUSER`) |
| `--set <Property=Value>` | set a property, like `msiexec PROPERTY=value` (repeatable), e.g. `--set INSTALLFOLDER=D:\Apps\Example\` |
| `--target <name>` | macOS and Linux only: the Windows to resolve for, `win11-x64` (default) or `win11-arm64` ([platforms.md](platforms.md#differences-from-windows)) |

The report has these top-level fields:

| Field | Contents |
| ----- | -------- |
| `package`, `scope`, `properties` | product information, the package scope and the scope used, and the property values the report was evaluated with |
| `overrides`, `installLevel` | the properties given with `--set`, and the `INSTALLLEVEL` that selects the features |
| `directories` | every Directory row and the path it resolves to on this PC (`origin`: standard folder, property, table) |
| `features`, `components` | the feature tree with the default selection, and every component with its condition, attributes and features |
| `files`, `duplicateFiles`, `moveFiles`, `fonts`, `createFolders`, `removeFiles`, `permissions` | files and folders with their target paths, and the permissions set on them |
| `registry`, `removeRegistry` | registry values with the actual key (including WOW6432Node), type, resolved data and key actions |
| `shortcuts`, `environment`, `services`, `fileAssociations`, `comClasses`, `typeLibraries`, `iniFiles` | the other changes to the system, resolved |
| `customActions`, `sequences` | every custom action (kind, execution, SYSTEM or not, script, where it is scheduled) and the UI and execute sequences, each with `onInstall` and `onUninstall` |
| `launchConditions`, `searches`, `upgrade`, `arp` | launch conditions (`passesHere`), AppSearch, upgrade rules, the Programs and Features entry |
| `uninstall` | what stays on the system after uninstallation |
| `tables` | every table, its row count and whether the report covers it |

Directories are resolved with this PC's known folders. A dual-purpose package installed per-user
goes to `%LOCALAPPDATA%\Programs`. Type 51 and type 35 custom actions that run before CostFinalize
are applied. Conditions are evaluated with this PC's properties (`VersionNT`, `VersionNT64`, …).
Properties found by AppSearch are unknown.

A reference to an environment variable (`[%NAME]`) is
resolved only when it names a folder of Windows or of the user, such as `[%ProgramFiles]`: the report can be
passed on, and a package does not get to put other variables into it. A value that grows to more than 64 KB
when its properties are filled in is cut, and ends with `[...]`.

```console
> kompou inspect out/app.msi --scope machine -o app-report.json
kompou inspect: wrote app-report.json
```

## import

Turns a package into a definition: `installer.ts`, plus the files the package installs and the
contents of its Binary and Icon tables in folders next to it. It works on any `.msi`, so a product
built with another tool can move to Kompou ([migration.md](migration.md)). It reads a `.pkg` or `.dmg`
too, and a `.deb` or `.rpm`: see [A .pkg or a .dmg](#a-pkg-or-a-dmg) and
[A .deb or an .rpm](#a-deb-or-an-rpm) below.

| Option | Meaning |
| ------ | ------- |
| `-o, --out <file>` | the definition to write; default: `<package name>/installer.ts` |
| `--force` | overwrite an existing definition (`KOMPOU8002` otherwise) |

| Next to the definition | Contents |
| ---------------------- | -------- |
| `files/<Directory>/` | the installed files, from the package's cabinets (embedded or next to it) or its uncompressed source folders |
| `binary/`, `icons/` | the rows of the Binary and Icon tables |
| `streams/` | binary cells of other tables |

The product, directories, features, components (files, registry values, shortcuts, removed files,
created folders, environment variables, services), properties, launch conditions, icons, binaries
and the media layout become declarations. The identities stay as they were: `productCode`,
`upgradeCode`, the scope, an explicit `guid` on every component, and every table key. Actions that
are not standard actions Kompou schedules go into `sequences` with their sequence numbers. Rows
without a declarative form, or that a declaration cannot reproduce exactly, go into `tables`
unchanged. The command prints what it made and the notes on what is not carried over exactly; the
notes are also at the top of `installer.ts`.

Build the definition again and compare it with the original:

```console
> kompou import out/app.msi -o imported/installer.ts
imported out/app.msi -> imported/installer.ts
  2 directories, 1 features, 3 components, 3 files
next: compare a rebuild with the original:
  kompou build "imported/installer.ts" -o rebuilt.msi
  kompou diff "out/app.msi" rebuilt.msi
> kompou build imported/installer.ts -o rebuilt.msi
> kompou diff out/app.msi rebuilt.msi --no-upgrade-check
no differences
```

A package built by Kompou comes back without differences (the tests check every sample). For
packages from other tools, [migration.md](migration.md#2-compare-a-rebuild-with-the-original)
lists the differences that remain and why.

| Code | Severity | Problem |
| ---- | -------- | ------- |
| `KOMPOU8001` | error | the file is not a package, or it is damaged |
| `KOMPOU8002` | error | the definition already exists (pass `--force`) |
| `KOMPOU8003` | warning | files could not be extracted; the definition is written, with each `source` where the file should be |
| `KOMPOU8004` | error | a file cannot be written, or would go outside of the output folder |

`KOMPOU8003` has one of these causes:

- there is no cabinet next to the package, or it is a cached package from `C:\Windows\Installer`;
- the package names files outside of its own folder, or links: they are not read;
- the files take more than 1 GB and more than 200 times the size of the package: the rest is left out.

A file would go outside of the output folder (`KOMPOU8004`) when its name in the package has `..`, when a link in that
folder leads elsewhere, or, on Windows, when the name is a path (`\`, `:`) or a device (`NUL`, `con.txt`).
The import of a `.pkg`, `.dmg`, `.deb` or `.rpm` on Windows also refuses names with `"`, `<`, `>`, `|`, `?` or `*`.

### A .pkg or a .dmg

This import is experimental: only a kompou built with `KOMPOU_MACOS_IMPORT` has it, and the released one refuses `.pkg` and `.dmg` files
(`KOMPOU0005`, [macos.md](macos.md#enabling-the-import)).

`kompou import` reads the `.pkg` and `.dmg` files that `kompou build --target pkg|dmg` writes, and gives a
definition that builds them again with the same bytes. The kind of the file is found from its content, not from its
name. What comes back and what does not is in [macos.md](macos.md#importing-a-pkg-or-a-dmg).

A `.pkg` that another tool built (`pkgbuild`, `productbuild`, Packages and others) becomes a definition that installs the same files
under the same package identifiers, not one with the same bytes ([macos.md](macos.md#importing-a-pkg-of-another-tool)). The import then ends with the
`kompou diff` that compares a rebuild with the original.

| Option | Meaning |
| ------ | ------- |
| `--uninstaller <file>` | the uninstaller of the `.pkg`; default: `Uninstall <name>.pkg` next to it. Only with a `.pkg`: a `.dmg` carries its own |

```console
> kompou import "out/Unit Synth.pkg" -o imported/installer.ts
imported out/Unit Synth.pkg -> imported/installer.ts
  10 directories, 3 features, 7 components, 10 files
  the uninstaller: out/Uninstall Unit Synth.pkg
not carried over exactly (also listed at the top of the definition):
  - product.manufacturer and product.upgradeCode are not in a .pkg: the definition has made-up values
  - the components are one per folder of a feature: a .pkg has none
next: build it again with SOURCE_DATE_EPOCH=1700000000 in the environment, the time of the original:
  kompou build "imported/installer.ts" --target pkg -o rebuilt.pkg
```

The package is read and checked as a whole before the first file is written. `KOMPOU8001`, `KOMPOU8002` and `KOMPOU8004` are
as above, and `KOMPOU8001` is also reported for files that take more than 1 GB and more than 200 times the size of the package,
and for a symbolic link that leads out of the package. `KOMPOU8004` is also reported for two files that are one on the disk of the
output folder (`A` and `a` on most Macs).

| Code | Severity | Problem |
| ---- | -------- | ------- |
| `KOMPOU8005` | error | the `.pkg` installs no files that a definition can have: it has only scripts, or names packages that are not in it |
| `KOMPOU8006` | error | the `.dmg` holds no installer package (an application to drag into a folder, for one) |
| `KOMPOU8007` | warning | the uninstaller was not found next to the `.pkg`, cannot be read or is that of another product: the definition gets the one Kompou writes by default |
| `KOMPOU8008` | error | the `.pkg` is an uninstaller: import the installer package next to it |
| `KOMPOU8009` | warning | a symbolic link cannot be made in the output folder (Windows without the right to make links) |
| `KOMPOU8010` | error | the disk image cannot be read: APFS, compressed with something other than zlib (`hdiutil convert -format UDZO`), encrypted or damaged |
| `KOMPOU8011` | warning | the scripts of a `.pkg` of another tool are in `macos/scripts/`, but the definition does not run them |
| `KOMPOU8012` | warning | items of a `.pkg` of another tool are left out: special files, files at the root of the disk, links to something that is not in the same package |
| `KOMPOU8013` | warning | the Distribution of a `.pkg` of another tool names packages that are not in the file |
| `KOMPOU8014` | warning | packages of a `.pkg` of another tool get another version in the definition, which has one for all of them |

### A .deb or an .rpm

This import is experimental: only a kompou built with `KOMPOU_LINUX_TARGETS` has it, and the released one refuses `.deb` and `.rpm` files
(`KOMPOU0005`, [linux.md](linux.md#enabling-the-linux-targets)).

`kompou import` reads the `.deb` and `.rpm` files that `kompou build --target deb|rpm` writes, and gives a definition that builds them
again with the same bytes. What comes back and what does not is in [linux.md](linux.md#importing-a-deb-or-an-rpm). One of another tool
gives a definition that installs the same files, with warnings about what it is without
([linux.md](linux.md#importing-a-package-of-another-tool)).

```console
> kompou import out/hello.deb -o imported/installer.ts
imported out/hello.deb -> imported/installer.ts
  1 directories, 1 components, 1 files, 0 links
not carried over exactly (also listed at the top of the definition):
  - product.name, product.manufacturer and product.upgradeCode are not in a .deb: the definition has made-up values
  - the components are one per folder: a .deb has none
next: build it again with SOURCE_DATE_EPOCH=1700000000 in the environment, the time of the original:
  kompou build "imported/installer.ts" --target deb -o rebuilt.deb
```

The package is read and checked as a whole before the first file is written. The codes are `KOMPOU8001`, `KOMPOU8002`, `KOMPOU8004` and
`KOMPOU8009`, with the meanings above, and for packages of other tools:

| Code | Severity | Problem |
| ---- | -------- | ------- |
| `KOMPOU8005` | error | none of the files of the package is in a folder that a definition can have |
| `KOMPOU8011` | warning | the scripts of the package are in `linux/scripts/`, but the definition does not run them |
| `KOMPOU8012` | warning | items are left out: files outside of the folders of a definition, devices, links to something that is not in the package |
| `KOMPOU8014` | warning | the name, version or processor is another one in the definition |
| `KOMPOU8015` | warning | relations and other properties without a key in a definition are left out |
| `KOMPOU8016` | warning | the owners or capabilities of files are left out |

## practices

```
kompou practices [--path <file|folder>]... [--json]
kompou practices add <file|folder>...
kompou practices remove <file|folder>...
```

Lists the practices: how a kind of product is installed, with the sources of each fact
([practices.md](practices.md); the format: [practices/README.md](../practices/README.md)). For each practice it prints its id, its title and
where it was found. Then it prints the practices that are not used, because one of yours with the same
id comes first, and the places it searched, in order. Kompou's own practices come with it. Yours
are read first:

1. the paths given with `--path`;
2. `KOMPOU_PRACTICE_PATH` (separated by `;` on Windows, `:` elsewhere);
3. the paths added with `kompou practices add`, kept in `%APPDATA%\kompou\practices.json` (macOS:
   `~/Library/Application Support/kompou`, Linux: `$XDG_CONFIG_HOME/kompou` or `~/.config/kompou`) and
   shared with kompou-gui;
4. `Documents\Kompou Practices`.

`add` takes a practice file or a folder of them. It does not copy them, so later changes to the files
are used. `remove` stops using a path and leaves the files where they are. A file that is not a
practice of this version (not JSON, another `format`, an `id` that is not its file name) is listed
as a warning, and the exit code is 1. `--json` prints the same list as JSON.

## targets

Lists what `kompou build --target` takes, and whether this kompou can build it. A kompou built without
the macOS targets ([macos.md](macos.md#a-kompou-without-the-macos-targets)) or the Linux targets
([linux.md](linux.md#enabling-the-linux-targets)) lists them as `not in this build` and refuses them with
`KOMPOU0005`. The released kompou has the macOS targets and not the Linux ones:

```
> kompou targets
msi  Windows Installer package (default)
pkg  macOS installer package
dmg  macOS disk image with the installer package
deb  package for Debian and Ubuntu (experimental, not in this build)
rpm  package for Fedora, RHEL and openSUSE (experimental, not in this build)
```

`--json` prints `{ "targets": [...] }`, with these fields for each target:

| Field | Value |
| ----- | ----- |
| `name` | the value for `--target`, also the extension of the output file |
| `description` | what it is, in English |
| `default` | `true` for the target of a build without `--target` |
| `experimental` | `true` when the target may change in a minor version. `true` for `deb` and `rpm` ([compatibility.md](compatibility.md#experimental)) |
| `available` | `true` when this kompou can build it |

The exit code is 0 whether or not the macOS and Linux targets are available.

## guid

Prints new random GUIDs in the form Windows Installer expects (`{XXXXXXXX-...}`, uppercase).
