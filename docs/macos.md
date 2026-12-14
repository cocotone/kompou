# macOS installer packages (pkg, dmg)

Kompou builds Windows Installer packages (`.msi`). The same definition can also describe the macOS
installer package (`.pkg`) and the disk image that carries it (`.dmg`) of a product: `kompou build
--target pkg` and `--target dmg`.

> **Status.** The macOS targets are being built in stages. `--target pkg` writes an installer
> package, and with `--signing` signs its code and the package and notarizes it
> ([signing.md](signing.md#macos-packages)). It is read back in Kompou's tests (by libarchive, on
> every system), and the workflow [macos-pkg.yml](../.github/workflows/macos-pkg.yml) reads it with
> other readers, checks its signatures and installs it with macOS Installer
> ([How the packages are checked](#how-the-packages-are-checked)). `--target dmg` checks the
> definition and stops with `KOMPOU4100`; writing disk images comes later.

- [Building for macOS](#building-for-macos)
- [One definition, three targets](#one-definition-three-targets)
- [The macos section](#the-macos-section)
- [Folders](#folders)
- [Features, components and files](#features-components-and-files)
- [What a macOS package cannot install](#what-a-macos-package-cannot-install)
- [Inside a .pkg](#inside-a-pkg)
- [Diagnostics](#diagnostics)

## Building for macOS

```console
kompou build installer.ts --target pkg      # installer.pkg next to installer.ts
kompou build installer.ts --target dmg      # installer.dmg, with the .pkg inside
```

`--target` is `msi` (the default), `pkg` or `dmg`. Without `-o` the output is named after the entry
with the extension of the target. `--culture` works as for `.msi` builds.

The options that belong to Windows Installer packages are refused with `pkg` and `dmg`
(`KOMPOU0004`): `--validate`, `--cub`, `--baseline`, `--dump-tables` and `--cahost`. The signing
options `--signing`, `--staging`, `--payload` and `--dry-run` work with `pkg`
([Code signing: macOS packages](signing.md#macos-packages)), and not yet with `dmg`:

```console
kompou build installer.ts --target pkg --signing signing.json   # signed, notarized when signing.json says so
kompou build installer.ts --target pkg --signing signing.json --dry-run   # what would be signed
```

The `kompou` of every platform takes `--target`: a `.pkg` can be checked on Windows and Linux too.

## One definition, three targets

`target()` returns what the build writes: `"msi"`, `"pkg"` or `"dmg"`. Use it where Windows and
macOS differ, usually the folders and the Windows-only declarations:

```ts
import { defineProduct, target } from "kompou";

const mac = target() !== "msi";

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
  macos: { pkg: { identifier: "com.example.synth", minimumSystemVersion: "11.0" } },
});
```

A Windows Installer build reads the `macos` section and ignores it, and a macOS build ignores the
settings that only `.msi` files have (`media`, `arp`, `majorUpgrade`, the dialog sets of `ui`, the
GUIDs and codes of the product).

## The macos section

```ts
macos: {
  pkg: { identifier, version, hostArchitectures, minimumSystemVersion,
         welcome, readme, license, conclusion, background, preinstall, postinstall, installLocations },
  dmg: { volumeName, background, window: { width, height }, iconSize },
}
```

Paths are relative to installer.ts, like every path of the definition.

### macos.pkg

| Key | |
| --- | - |
| `identifier` | **required for `pkg` and `dmg`.** The reverse-DNS prefix of the package identifiers, e.g. `"com.example.synth"` (two or more parts of letters, digits and `-`). The package of a feature is `<identifier>.<feature id in lowercase>`. Never change it after a release: macOS keeps the receipts of installed packages under it. |
| `version` | the version of the packages. Default: `product.version` |
| `hostArchitectures` | `["arm64", "x86_64"]` or one of them: the processors the product runs on. Default: both |
| `minimumSystemVersion` | the oldest macOS the product installs on, `major[.minor[.patch]]`, e.g. `"11.0"` |
| `welcome`, `readme`, `conclusion` | pages of the installer: `.txt`, `.rtf` or `.html` files |
| `license` | the license the user accepts. Default: `ui.license` |
| `background` | a picture shown behind the pages of the installer |
| `preinstall`, `postinstall` | scripts run before and after the files are installed. The file must be executable (mode 755) |
| `installLocations` | replaces the path of a [macOS folder](#folders): `{ MacVST3Folder: "/Library/Audio/Plug-Ins/VST3" }`. Keys are MacFolder ids, values absolute paths |

### macos.dmg

| Key | |
| --- | - |
| `volumeName` | the name of the volume. Default: `product.name` |
| `background` | the picture of the Finder window |
| `window` | `{ width, height }`: the size of the Finder window in points |
| `iconSize` | the size of the icons in the Finder window in points |

The disk image holds the installer package. Its files are checked only for `--target dmg`.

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

## Features, components and files

| Definition | macOS package |
| ---------- | ------------- |
| a feature | a component package `<identifier>.<feature id in lowercase>` and a choice of the installer |
| a component | its files, installed into its directory; a component of several features is in each of their packages |
| `files` | the files, owned by root:wheel: mode 755 for Mach-O files and scripts that start with `#!`, 644 for the others |
| `createFolders` | empty folders |
| `product.scope` | the domains the installer offers: `perMachine` the computer, `perUser` the home folder, `perUserOrMachine` either |

Features nest as choices do. A choice is selected when its feature has `level: 1` (the default) and
not selected with a higher level; `level: 0` and `allowAbsent: false` make it a choice the user
cannot change, `display: "hidden"` hides it. The installer lets the user customize only when there is
more than one visible choice.

The folders above the files are in the package too (`./Library/Audio/Plug-Ins/VST3/...`). Folders
that exist keep their owner and permissions; the ones the installer makes get 0755 root:wheel
(`/Applications` 0775 root:admin).

Symbolic links (`KOMPOU1711`) and files of 4 GiB or more (`KOMPOU4101`) cannot be packaged yet. A
bundle (`.app`, `.vst3`, `.component`) is a folder of files: import it with `importDirectory()` into a
directory named after it.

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

`preinstall` and `postinstall` run with the shell of macOS, so they need LF line endings
(`KOMPOU1712`). A Git checkout on Windows turns LF into CR LF unless `.gitattributes` says otherwise,
for example `macos/scripts/* text eol=lf`. They run as root (as the user for a package installed
into the home folder); `preinstall` before any file is installed, `postinstall` after all of them.

## Inside a .pkg

A `.pkg` is a product archive (xar), the format of Apple's `productbuild`:

```text
Distribution                the title, pages, choices and packages (installer-gui-script)
Resources/                  welcome, readme, license, conclusion and background, renamed after their key
<Feature>.pkg/PackageInfo   the identifier, version and install location ("/") of a component package
<Feature>.pkg/Bom           the files of the package, with modes, sizes and checksums
<Feature>.pkg/Payload       the files (cpio, gzip)
preinstall.pkg/Scripts      macos.pkg.preinstall, in a package of its own that installs first
postinstall.pkg/Scripts     macos.pkg.postinstall, in a package that installs last
```

The same definition and files give the same `.pkg`, byte for byte, on Windows, macOS and Linux,
except for the time written into it: the time of the build, or `SOURCE_DATE_EPOCH` (seconds since
1970) when it is set. Set it, for example to the time of the release commit
(`git log -1 --format=%ct`), to reproduce a package exactly. The version of Kompou is written into
each PackageInfo (`generator-version`).

### How the packages are checked

The tests of every build (`ctest -R macos`) build test packages twice, compare them, and read them
back with libarchive (`bsdtar`). The workflow
[.github/workflows/macos-pkg.yml](../.github/workflows/macos-pkg.yml), started by hand, goes
further with the packages of [tests/macos/ci/build-pkgs.sh](../tests/macos/ci/build-pkgs.sh) (the
key test, an audio plug-in in three formats, a package for one user):

- Windows and Linux build them, and they must be the same bytes.
- On Linux, [tests/macos/pkg-reader](../tests/macos/pkg-reader/src/main.rs) reads the Distribution,
  each PackageInfo and Payload with the Rust crate `apple-flat-package`, and the `lsbom` of
  stuckliste lists each Bom, which must name what its Payload holds. stuckliste is GPL-3.0: the
  workflow installs and runs it, and Kompou neither contains nor links its code.
- On macOS, Apple's `pkgutil` expands them and Apple's `lsbom` lists the Boms, and `installer`
  installs them, for the whole computer and into the home folder
  ([tests/macos/ci/install-check.sh](../tests/macos/ci/install-check.sh)): where the files go, their
  modes and owners, the choices selected by default and changed, the scripts before and after the
  files, and the receipts.

Signing is checked the same way. `ctest -R sign.pkg` signs the plug-in package with
[rcodesign](signing.md#macos-packages) and throwaway certificates, in one build and step by step, and
reads the signatures back (when rcodesign is installed: CI downloads it). In the workflow, Linux
builds the plug-in package signed ([tests/macos/ci/sign-pkgs.sh](../tests/macos/ci/sign-pkgs.sh)):
with the Developer ID certificates of the repository's secrets, notarized when the notary key is
there too, else with self-signed certificates; and ad hoc. On macOS, `pkgutil --check-signature`
and `spctl` check the `.pkg` (Gatekeeper accepts only a notarized one), and `codesign` checks the
bundles that `installer` installs: the hardened runtime, and the certificate or the ad hoc signature
([tests/macos/ci/signature-check.sh](../tests/macos/ci/signature-check.sh)).

## Diagnostics

The checks of the macOS targets use the codes `KOMPOU1700`–`1799` (the definition) and
`KOMPOU4100`–`4199` (writing the package), and the codes of `.msi` builds where the mistake is the
same (a parent that does not exist, a component without a feature, a missing source file): see
[diagnostics.md](diagnostics.md#macos-packages-kompou17001799).
