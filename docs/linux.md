# Linux packages (deb)

Kompou also builds the package of a product for Debian, Ubuntu and the systems made from them (`.deb`), from the definition of its
`.msi`. This page describes the folders and the `linux` section of such a definition, what the package does with services, menu entries
and configuration files, and what is inside the file.

`kompou build --target deb` writes the package on Windows, macOS and Linux alike, without `dpkg-deb` or another tool. A kompou
[built without the Linux targets](#a-kompou-without-the-linux-targets) refuses it (`KOMPOU0005`).

- [Building for Linux](#building-for-linux)
- [One definition for every system](#one-definition-for-every-system)
- [The linux section](#the-linux-section)
- [Folders](#folders)
- [Features, components and files](#features-components-and-files)
- [Dependencies](#dependencies)
- [Services](#services)
- [Menu entries and file types](#menu-entries-and-file-types)
- [Configuration files](#configuration-files)
- [Scripts](#scripts)
- [What a Linux package cannot install](#what-a-linux-package-cannot-install)
- [Upgrades and removal](#upgrades-and-removal)
- [Signing](#signing)
- [Inside a .deb](#inside-a-deb)
- [A kompou without the Linux targets](#a-kompou-without-the-linux-targets)
- [Working on the Linux targets](#working-on-the-linux-targets)
- [Diagnostics](#diagnostics)

## Building for Linux

```console
kompou build installer.ts --target deb      # installer.deb next to installer.ts
sudo apt install ./installer.deb            # on Debian or Ubuntu
```

Without `-o` the output is named after the entry. `--culture` works as for `.msi` builds: a `.deb` has one language, and several
cultures give a package each.

These options are refused (`KOMPOU0004`): `--validate`, `--cub`, `--baseline`, `--dump-tables` and `--cahost`, which belong to Windows
Installer packages, and `--signing`, `--staging`, `--payload` and `--dry-run` ([Signing](#signing)). `kompou stage` does not take
`--target deb`.

The package is for one processor, that of `product.platform`: `"x64"` (the default) gives `amd64`, `"arm64"` gives `arm64` and `"x86"`
gives `i386`. Build once per processor, for example with `platform: env("PLATFORM") === "arm64" ? "arm64" : "x64"`.

## One definition for every system

`target()` returns what the build writes: `"msi"`, `"pkg"`, `"dmg"` or `"deb"`. Use it where the systems differ:

```ts
import { defineProduct, target } from "kompou";

const mac = target() === "pkg" || target() === "dmg";
const linux = target() === "deb";

export default defineProduct({
  product: { name: "Example Synth", manufacturer: "Example", version: "1.0.0",
             upgradeCode: "{7C1F7E8B-3D3A-4E4B-9F11-2C5D0A6B8E21}" },
  directories: {
    INSTALLFOLDER: {
      parent: linux ? "LinuxOptFolder" : mac ? "MacApplicationSupportFolder" : "ProgramFiles64Folder",
      name: linux ? "example-synth" : "Example Synth",
    },
  },
  features: { Main: { title: "Example Synth" } },
  components: {
    Presets: { directory: "INSTALLFOLDER", feature: "Main", file: "presets/factory.xml" },
  },
  macos: { pkg: { identifier: "com.example.synth" } },
  linux: { packageName: "example-synth", maintainer: "Example <support@example.com>" },
});
```

Ask for the targets you mean, as here. `target() !== "msi"` meant macOS as long as Kompou had no other targets; with `--target deb`
such a definition takes the macOS folders, and the build stops with `KOMPOU1804`. Change it to
`target() === "pkg" || target() === "dmg"`.

The other targets read the `linux` section and ignore it. A Linux build ignores the `macos` section and what only `.msi` files have:
`media`, `arp`, the dialog sets of `ui`, `majorUpgrade`, and the GUIDs and codes of the product.

`kompou init` writes a definition for every target, and `kompou init --target deb` one for Linux alone ([cli.md](cli.md#init)).

## The linux section

```ts
linux: {
  packageName, version, maintainer, summary, description, homepage,
  links, configFiles, preinstall, postinstall, preremove, postremove,
  deb: { depends, recommends, conflicts, replaces, section },
}
```

| Key | |
| --- | - |
| `packageName` | **required.** The name that apt and dpkg know the product by, e.g. `"example-synth"`: two or more lowercase letters, digits, `+`, `-` and `.`, with a letter or digit first. Never change it after a release: a package with another name is another product and does not replace this one |
| `version` | the version of the package: letters, digits, `.`, `+` and `~`, with a digit first. `"2.0.0~beta1"` is older than `"2.0.0"`. Default: `product.version` |
| `maintainer` | **required.** Who users can write to: `"Example, Inc. <support@example.com>"` |
| `summary` | what the product is, in one line. Default: `product.description`, else `product.name` |
| `description` | more about it, in several lines |
| `homepage` | the URL of the product's site |
| `links` | symbolic links: `{ "/usr/bin/example": "/opt/example/bin/example" }`, the path of the link and the installed path that it leads to, which the package has to have (`KOMPOU1810`) |
| `configFiles` | the installed paths of [configuration files](#configuration-files) outside `/etc` |
| `preinstall`, `postinstall`, `preremove`, `postremove` | [scripts](#scripts), relative to installer.ts |

`linux.deb` has what is written for Debian alone:

| Key | |
| --- | - |
| `depends` | the packages that the product needs ([Dependencies](#dependencies)) |
| `recommends` | packages that apt installs with it by default, but that it works without |
| `conflicts` | packages that cannot be installed at the same time |
| `replaces` | packages whose files this one takes over, such as an earlier name of the product |
| `section` | the section of the archive, e.g. `"sound"`, `"utils"` or `"devel"` |

## Folders

A directory of a Linux build has one of these folders as its root:

| Folder | Path |
| ------ | ---- |
| `LinuxOptFolder` | `/opt` |
| `LinuxUsrBinFolder` | `/usr/bin` |
| `LinuxUsrLibFolder` | `/usr/lib` |
| `LinuxUsrShareFolder` | `/usr/share` |
| `LinuxEtcFolder` | `/etc` |
| `LinuxVarLibFolder` | `/var/lib` |
| `LinuxApplicationsFolder` | `/usr/share/applications` (`.desktop` files) |
| `LinuxIconsFolder` | `/usr/share/icons/hicolor` |
| `LinuxMimePackagesFolder` | `/usr/share/mime/packages` (XML files that describe file types) |
| `LinuxFontsFolder` | `/usr/share/fonts` |
| `LinuxSystemdSystemFolder` | `/usr/lib/systemd/system` ([units](#services)) |
| `LinuxVST3Folder` | `/usr/lib/vst3` |
| `LinuxCLAPFolder` | `/usr/lib/clap` |
| `LinuxLV2Folder` | `/usr/lib/lv2` |

Put the files of the product into a folder of its own in `/opt`, named after the package, and make its commands known with `links`:

```ts
directories: { INSTALLFOLDER: { parent: "LinuxOptFolder", name: "example-synth" } },
linux: {
  packageName: "example-synth",
  maintainer: "Example <support@example.com>",
  links: { "/usr/bin/example-synth": "/opt/example-synth/example-synth" },
},
```

The Filesystem Hierarchy Standard gives `/opt` to software that does not come with the system, so its files do not meet those of a
package of Debian. A folder of Windows or macOS is an error in a Linux build (`KOMPOU1804`).

A `.deb` installs for the whole computer: `product.scope` has to be `"perMachine"` (the default) or `"perUserOrMachine"`
(`KOMPOU1807`).

## Features, components and files

| Definition | `.deb` |
| ---------- | ------ |
| a feature | nothing: the package has the files of all features. One that a `.msi` does not install by default is installed too, with a warning (`KOMPOU1813`) |
| a component | its files, installed into its directory |
| `files` | the files, owned by root: mode 755 for programs and libraries (ELF) and for scripts that start with `#!`, 644 for the others |
| `createFolders` | empty folders |

- The mode of a file on the disk does not count, so a build on Windows gives the same package.
- A symbolic link that `importDirectory()` finds, or a file whose `source` is a link, is packaged as a link. It has to lead to something
  in the package (`KOMPOU1810`).
- Two entries at one path are an error (`KOMPOU4202`), and so is a file of 8 GiB or more (`KOMPOU4201`).
- An ELF file for another processor than that of the package is a warning (`KOMPOU1814`).

## Dependencies

A program needs the libraries it was linked with, and Debian and Ubuntu have them in packages. Name those packages in `depends`:

```ts
linux: {
  deb: { depends: ["libc6 (>= 2.35)", "libgtk-3-0t64 (>= 3.24) | libgtk-3-0 (>= 3.24)"] },
}
```

One entry is one package, with a version when it matters. `|` separates alternatives, which helps where a package has another name in
another release: GTK 3 is `libgtk-3-0` up to Ubuntu 22.04 and Debian 12, and `libgtk-3-0t64` after them.

Kompou does not find the packages itself, because that needs the package lists of the system. When the programs load libraries and
`depends` is empty, the build warns and names them (`KOMPOU1815`). To find the package of a library, on the oldest system you support:

```console
$ dpkg -S libasound.so.2
libasound2:amd64: /usr/lib/x86_64-linux-gnu/libasound.so.2
```

Build the programs on that system too. A program linked with the C library of a newer one does not start on it, and no entry in
`depends` changes that.

## Services

Install the unit file of a service into `LinuxSystemdSystemFolder`, as a file:

```ts
components: {
  Service: { directory: "LinuxSystemdSystemFolder", feature: "Main", file: "linux/example-synth.service" },
}
```

The package does the rest, as Debian's own packages do, for each `.service`, `.socket`, `.timer` and `.path` file with an `[Install]`
section:

| When | What |
| ---- | ---- |
| first installation | enables it, and starts it after `postinstall` |
| upgrade | restarts it, after `postinstall`. A unit that the administrator disabled stays disabled and stopped |
| removal | stops it, before `preremove` |
| purge | forgets whether it was enabled |

- A unit without `[Install]`, and a template (`example@.service`), are only installed.
- A unit that a new release does not have any more is not stopped: do that in `preinstall`, with
  `systemctl disable --now <unit>` when the first argument is `upgrade`.
- Without a running systemd, as in most containers, nothing is started.

## Menu entries and file types

A `.desktop` file in `LinuxApplicationsFolder` is the entry of a program in the menu, and the counterpart of a Start menu shortcut. An
XML file in `LinuxMimePackagesFolder` describes a file type, and `MimeType=` in the `.desktop` file says that the program opens it:

```ts
components: {
  Menu: { directory: "LinuxApplicationsFolder", feature: "Main", file: "linux/example-synth.desktop" },
  FileType: { directory: "LinuxMimePackagesFolder", feature: "Main", file: "linux/example-synth.xml" },
}
```

Icons go below `LinuxIconsFolder`, e.g. into `256x256/apps`. The package needs no script for any of this: Debian and Ubuntu update
their databases themselves when a package changes these folders.

## Configuration files

An upgrade keeps what the user changed in a configuration file. When the new release has another version of the same file, dpkg asks which
one to use. Removing the product leaves these files, and `apt purge` deletes them.

Every file below `/etc` is a configuration file. List others in `linux.configFiles`, with their installed paths
(`KOMPOU1811` when the package has no such file).

## Scripts

`preinstall`, `postinstall`, `preremove` and `postremove` are scripts for `/bin/sh`, run as root:

| Script | Runs | First argument |
| ------ | ---- | -------------- |
| `preinstall` | before the files are installed | `install` or `upgrade` |
| `postinstall` | after the files are installed | `install` or `upgrade` |
| `preremove` | before the files are deleted | `remove` |
| `postremove` | after the files are deleted | `remove`, and again with `purge` |

```sh
#!/bin/sh
set -e
if [ "$1" = install ]; then
    useradd --system --no-create-home example-synth
fi
```

- `preremove` and `postremove` do not run in an upgrade.
- Kompou puts the scripts into those of the package. Start them with `#!/bin/sh` and save them with LF line endings
  (`KOMPOU1809`); a Git checkout on Windows keeps LF with a line such as `linux/scripts/* text eol=lf` in `.gitattributes`.
- A script that fails stops the installation or the removal. Start it with `set -e` to stop at the first command that fails.
- After a removal without `purge`, dpkg still knows the product, and installing it again gives `postinstall` the argument `upgrade`. Test
  for what the script needs, such as a user account, when that matters.
- The scripts cannot ask questions: the installation may run without a terminal.

## What a Linux package cannot install

A `.deb` installs files and runs scripts. The declarations that only Windows Installer carries out are errors (`KOMPOU1805`), as they are
for [macOS](macos.md#what-a-macos-package-cannot-install), so that a package does not silently install less than its `.msi`:

- `registry`, `removeRegistry`, `environment`, `services`, `iniFiles`, `extensions`, `classes`,
  `typeLibs`, `shortcuts`, `removeFiles`, `moveFiles`;
- `permissions` and `font` of files, `permissions` of `createFolders`;
- the conditions of features and components, `launchConditions`, `searches`;
- `customActions`, `closeApplications`, `firewall`, `configEdits`, `scheduledTasks`;
- `binaries`, `tables`, `sequences`, `ui.pages`.

Leave them out of the Linux build with `target()`, e.g. `registry: target() === "msi" ? [...] : undefined`. For `services`, `shortcuts`
and `extensions`, install the files that Linux has instead ([Services](#services), [Menu entries and file
types](#menu-entries-and-file-types)).

`duplicateFiles` and the `configurableDirectory` of features are not supported (`KOMPOU1806`).

## Upgrades and removal

A package with the same `packageName` and a higher version replaces the installed one. dpkg deletes the files that the new release does
not have, and keeps those of the user.

- `apt` does not install an older version unless it is asked to with `--allow-downgrades`; `dpkg -i` does, with a warning.
  `majorUpgrade` has no effect.
- `apt remove example-synth` deletes the files, except the configuration files; `apt purge example-synth` deletes those too. No
  uninstaller is needed ([uninstall.md](uninstall.md)).
- What the program or a script wrote, dpkg does not know: delete it in `postremove`, and what the user may want back only when the argument
  is `purge`. Files in home folders stay.
- When `/opt` is empty after a removal, dpkg deletes it too.

## Signing

Kompou does not sign a `.deb`. apt checks the signature of the repository that a package comes from, not one in the package, and does not
check a file given to it by path. Publish the SHA-256 of a package that users download.

## Inside a .deb

A `.deb` is an `ar` archive of three files:

```text
debian-binary      the version of the format, 2.0
control.tar.gz     control (name, version, dependencies, ...), conffiles, and the scripts preinst, postinst, prerm, postrm
data.tar.gz        the files, folders and links, with owners and modes
```

`dpkg-deb --info <package>` shows the first two on Debian and Ubuntu, and `dpkg-deb --contents <package>` the last.

The same definition and files give the same `.deb`, byte for byte, on Windows, macOS and Linux, except for the time written into it: the
time of the build, or `SOURCE_DATE_EPOCH` (seconds since 1970) when it is set.

## A kompou without the Linux targets

kompou has the Linux targets by default. The CMake option `KOMPOU_LINUX_TARGETS` leaves them out:

```console
cmake --preset x64 -DKOMPOU_LINUX_TARGETS=OFF                                     # Windows
cmake --preset macos-rust -S porting/macos/rust -DKOMPOU_LINUX_TARGETS=OFF        # macOS
cmake --preset linux-rust -S porting/linux/rust -DKOMPOU_LINUX_TARGETS=OFF        # Linux
```

`kompou build --target deb` then stops with `KOMPOU0005`. `kompou targets` lists the target as `not in this build`, and `target()` and
the `linux` section of a definition work. With `KOMPOU_MACOS_TARGETS=OFF` too, kompou does not contain miniz
([macos.md](macos.md#a-kompou-without-the-macos-targets)).

## Working on the Linux targets

| What | Where |
| ---- | ----- |
| reading the `linux` section; its types | `src/ir/FromJson.cpp`, `src/ir/Model.h`; `types/msi.d.ts` |
| errors and warnings about the definition | `src/linuxpkg/Check.cpp` |
| from the definition to files, links and units | `src/linuxpkg/Lower.cpp`, `Elf.cpp` |
| the scripts of the package | `src/linuxpkg/Scripts.cpp` |
| the archives | `src/linuxpkg/Tar.cpp`, `Deb.cpp` |

The tests of every build (`ctest -R linux`) build a package twice, compare it with the bytes that every system has to give, and read it
back with libarchive (`bsdtar`).

[tests/linux/install-check.sh](../tests/linux/install-check.sh) installs, upgrades, removes and purges two releases of that package and
checks the files, the configuration files, the service, the file type and the arguments of the scripts. It changes the system and needs
root: run it in a throwaway Debian or Ubuntu VM. The comment at its start says how to build the two packages. It is run by hand; no
workflow runs it.

## Diagnostics

The checks of the Linux targets use the codes `KOMPOU1800`–`1899` (the definition) and `KOMPOU4200`–`4299` (writing the package), and the
codes of `.msi` builds where the mistake is the same: see [diagnostics.md](diagnostics.md#linux-packages-kompou18001899).
