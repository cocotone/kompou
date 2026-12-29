# Linux packages (deb and rpm)

Kompou also builds the Linux packages of a product from the definition of its `.msi`: a `.deb` for Debian, Ubuntu and the systems made
from them, and an `.rpm` for Fedora, RHEL, openSUSE and theirs. This page describes the folders and the `linux` section of such a
definition, what the packages do with services, menu entries and configuration files, and what is inside the files.

`kompou build --target deb` and `--target rpm` write the packages on Windows, macOS and Linux alike, without `dpkg-deb`, `rpmbuild` or
another tool.

> **Status: experimental.** The Linux targets are built only into a kompou configured with the CMake option `KOMPOU_LINUX_TARGETS`
> ([Enabling the Linux targets](#enabling-the-linux-targets)). The released kompou, which the install scripts and
> [Homebrew](install.md#homebrew) install, is built without it, and refuses `--target deb` and `--target rpm` (`KOMPOU0005`).
> A minor version may change them and the `linux` section ([compatibility.md](compatibility.md#experimental)).

- [Enabling the Linux targets](#enabling-the-linux-targets)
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
- [Inside an .rpm](#inside-an-rpm)
- [Importing a .deb or an .rpm](#importing-a-deb-or-an-rpm)
  - [Importing a package of another tool](#importing-a-package-of-another-tool)
- [Working on the Linux targets](#working-on-the-linux-targets)
- [Diagnostics](#diagnostics)

## Enabling the Linux targets

The writers of `.deb` and `.rpm` files, the signing of an `.rpm`, and the [import](#importing-a-deb-or-an-rpm) and
[comparison](cli.md#two-deb-or-two-rpm-files) of both are compiled only with `-DKOMPOU_LINUX_TARGETS=ON`:

```console
cmake --preset x64 -DKOMPOU_LINUX_TARGETS=ON                                      # Windows
cmake --preset macos-rust -S porting/macos/rust -DKOMPOU_LINUX_TARGETS=ON         # macOS
cmake --preset linux-rust -S porting/linux/rust -DKOMPOU_LINUX_TARGETS=ON         # Linux
```

`kompou targets` shows whether a kompou has them. The option does not change the `.msi`, `.pkg` and `.dmg` files that kompou writes.

Without the option (the default, and the release presets `*-all-hosts`):

- `kompou build --target deb`, `--target rpm` and `kompou sign --stage rpm` stop with `KOMPOU0005`, and `kompou targets` lists `deb` and
  `rpm` as `not in this build`.
- `kompou import` and `kompou diff` of a `.deb` or `.rpm` stop with `KOMPOU0005` too.
- `target()` and the `linux` section of a definition work, so that one definition builds with both. `kompou init --practice
  audio-plugin-linux` writes its definition.
- kompou does not contain XZ Embedded and the decoder of zstd, which only reading packages needs. With `KOMPOU_MACOS_TARGETS=OFF` too, it does
  not contain miniz either ([macos.md](macos.md#a-kompou-without-the-macos-targets)).

## Building for Linux

```console
kompou build installer.ts --target deb      # installer.deb next to installer.ts
sudo apt install ./installer.deb            # on Debian or Ubuntu

kompou build installer.ts --target rpm      # installer.rpm
sudo dnf install ./installer.rpm            # on Fedora or RHEL
sudo zypper install ./installer.rpm         # on openSUSE
```

Without `-o` the output is named after the entry. `--culture` works as for `.msi` builds: a Linux package has one language, and
several cultures give a package each.

`kompou-gui` builds both packages as well ([gui.md](gui.md#linux-packages)).

These options are refused (`KOMPOU0004`): `--validate`, `--cub`, `--baseline`, `--dump-tables` and `--cahost`, which belong to Windows
Installer packages; `--staging` and `--payload`; and for a `.deb` also `--signing` and `--dry-run` ([Signing](#signing)). `kompou stage`
does not take the Linux targets.

A package is for one processor, that of `product.platform`. Build once per processor, for example with
`platform: env("PLATFORM") === "arm64" ? "arm64" : "x64"`.

| `product.platform` | `.deb` | `.rpm` |
| ------------------ | ------ | ------ |
| `"x64"` (the default) | `amd64` | `x86_64` |
| `"arm64"` | `arm64` | `aarch64` |
| `"x86"` | `i386` | `i686` |

## One definition for every system

`target()` returns what the build writes: `"msi"`, `"pkg"`, `"dmg"`, `"deb"` or `"rpm"`. Use it where the systems differ:

```ts
import { defineProduct, target } from "kompou";

const mac = target() === "pkg" || target() === "dmg";
const linux = target() === "deb" || target() === "rpm";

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
  linux: {
    packageName: "example-synth",
    maintainer: "Example <support@example.com>",
    rpm: { license: "LicenseRef-Proprietary" },
  },
});
```

Ask for the targets you mean, as here. `target() !== "msi"` meant macOS as long as Kompou had no other targets; with a Linux target
such a definition takes the macOS folders, and the build stops with `KOMPOU1804`. Change it to
`target() === "pkg" || target() === "dmg"`.

The other targets read the `linux` section and ignore it. A Linux build ignores the `macos` section and what only `.msi` files have:
`media`, `arp`, the dialog sets of `ui`, `majorUpgrade`, and the GUIDs and codes of the product.

`kompou init` writes a definition for every target, and `kompou init --target deb` or `rpm` one for Linux alone ([cli.md](cli.md#init)).

## The linux section

```ts
linux: {
  packageName, version, epoch, revision, maintainer, summary, description, homepage,
  links, configFiles, modes, preinstall, postinstall, preremove, postremove,
  deb: { depends, recommends, conflicts, replaces, section },
  rpm: { license, requires, recommends, conflicts, obsoletes },
}
```

| Key | |
| --- | - |
| `packageName` | **required.** The name that apt and dnf know the product by, e.g. `"example-synth"`: two or more lowercase letters, digits, `+`, `-` and `.`, with a letter or digit first. Never change it after a release: a package with another name is another product and does not replace this one |
| `version` | the version of the package: letters, digits, `.`, `+` and `~`, with a digit first. `"2.0.0~beta1"` is older than `"2.0.0"`. Default: `product.version` |
| `epoch` | a whole number that counts before the version ([Upgrades](#upgrades-and-removal)). Default: `0`, none |
| `revision` | what stands behind the version, `"2"` in `1.5-2`: the revision of a `.deb`, the release of an `.rpm`. Letters, digits, `.`, `+` and `~`, in an `.rpm` also `_` and `^`. Default: none in a `.deb`, `"1"` in an `.rpm` |
| `maintainer` | **required.** Who users can write to: `"Example, Inc. <support@example.com>"` |
| `summary` | what the product is, in one line. Default: `product.description`, else `product.name` |
| `description` | more about it, in several lines |
| `homepage` | the URL of the product's site |
| `links` | symbolic links: `{ "/usr/bin/example": "/opt/example/bin/example" }`, the path of the link and the installed path that it leads to, which the package has to have (`KOMPOU1810`) |
| `configFiles` | the installed paths of [configuration files](#configuration-files) outside `/etc` |
| `modes` | [permissions](#permissions) of files and folders, by their installed paths: `{ "/etc/example/secret.conf": "0600" }` |
| `preinstall`, `postinstall`, `preremove`, `postremove` | [scripts](#scripts), relative to installer.ts |

`linux.deb` has what is written for Debian alone:

| Key | |
| --- | - |
| `depends` | the packages that the product needs ([Dependencies](#dependencies)) |
| `recommends` | packages that apt installs with it by default, but that it works without |
| `conflicts` | packages that cannot be installed at the same time |
| `replaces` | packages whose files this one takes over, such as an earlier name of the product |
| `section` | the section of the archive, e.g. `"sound"`, `"utils"` or `"devel"` |

`linux.rpm` has what is written for rpm alone:

| Key | |
| --- | - |
| `license` | **required for `--target rpm`** (`KOMPOU1817`). The license of the product as an [SPDX expression](https://spdx.org/licenses/), e.g. `"MIT"` or `"GPL-3.0-or-later"`; `"LicenseRef-Proprietary"` for one that SPDX does not list |
| `requires` | packages that the product needs besides the libraries that Kompou finds ([Dependencies](#dependencies)) |
| `recommends` | packages that dnf installs with it by default, but that it works without |
| `conflicts` | packages that cannot be installed at the same time |
| `obsoletes` | packages that this one replaces, such as an earlier name of the product: dnf removes them when it installs this one |

A build reads the section of its own format and ignores the other.

## Folders

A directory of a Linux build has one of these folders as its root:

| Folder | Path |
| ------ | ---- |
| `LinuxOptFolder` | `/opt` |
| `LinuxUsrBinFolder` | `/usr/bin` |
| `LinuxUsrSbinFolder` | `/usr/sbin`, commands for the administrator |
| `LinuxUsrLibFolder` | `/usr/lib` |
| `LinuxLibraryFolder` | the shared libraries of the system: `/usr/lib64` in an `.rpm` for x64 and Arm64, `/usr/lib` in one for x86; `/usr/lib/x86_64-linux-gnu`, `/usr/lib/aarch64-linux-gnu` or `/usr/lib/i386-linux-gnu` in a `.deb` |
| `LinuxUsrLibexecFolder` | `/usr/libexec`, programs that only other programs start |
| `LinuxUsrShareFolder` | `/usr/share` |
| `LinuxUsrLocalFolder` | `/usr/local` |
| `LinuxEtcFolder` | `/etc` |
| `LinuxVarLibFolder` | `/var/lib` |
| `LinuxVarLogFolder` | `/var/log` |
| `LinuxVarCacheFolder` | `/var/cache` |
| `LinuxApplicationsFolder` | `/usr/share/applications` (`.desktop` files) |
| `LinuxIconsFolder` | `/usr/share/icons/hicolor` |
| `LinuxMimePackagesFolder` | `/usr/share/mime/packages` (XML files that describe file types) |
| `LinuxFontsFolder` | `/usr/share/fonts` |
| `LinuxSystemdSystemFolder` | `/usr/lib/systemd/system` ([units](#services)) |
| `LinuxVST3Folder` | `/usr/lib/vst3` |
| `LinuxCLAPFolder` | `/usr/lib/clap` |
| `LinuxLV2Folder` | `/usr/lib/lv2`; `/usr/lib64/lv2` in an `.rpm` for x64 and Arm64, where the hosts of those systems look |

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
package of the system. A folder of Windows or macOS is an error in a Linux build (`KOMPOU1804`).

- `/usr/local` belongs to the administrator, and Debian's policy forbids its packages to install files there. `LinuxUsrLocalFolder` is for
  a product whose earlier packages did; a new one goes into `/opt`.
- In Fedora 42 and later `/usr/sbin` is a link to `bin`. An `.rpm` that has the same name in both, such as a program in `/usr/bin` and a link
  to it in `/usr/sbin`, does not install there: rpm reports that the file conflicts with itself. The build warns (`KOMPOU1818`). A program in
  `/usr/sbin` alone installs on every system.
- Put a library into `LinuxLibraryFolder` when programs of other products load it, and those of your own next to the program.

Audio plug-ins are not found in `/opt`: they go to the folders that their hosts scan. `kompou init --practice audio-plugin-linux`
writes such a definition, with the source of each folder ([practices.md](practices.md#audio-plug-ins-for-linux)).

A Linux package installs for the whole computer: `product.scope` has to be `"perMachine"` (the default) or `"perUserOrMachine"`
(`KOMPOU1807`).

## Features, components and files

| Definition | Package |
| ---------- | ------- |
| a feature | nothing: the package has the files of all features. One that a `.msi` does not install by default is installed too, with a warning (`KOMPOU1813`) |
| a component | its files, installed into its directory |
| `files` | the files, owned by root: mode 755 for programs and libraries (ELF) and for scripts that start with `#!`, 644 for the others ([Permissions](#permissions)) |
| `createFolders` | empty folders |

- The mode of a file on the disk does not count, so a build on Windows gives the same package.
- A symbolic link that `importDirectory()` finds, or a file whose `source` is a link, is packaged as a link. It has to lead to something
  in the package (`KOMPOU1810`).
- Two entries at one path are an error (`KOMPOU4202`), and so is a file that the format cannot carry:
  one of 8 GiB or more in a `.deb`, or of 4 GiB or more in an `.rpm` (`KOMPOU4201`).
- An ELF file for another processor than that of the package is a warning (`KOMPOU1814`).
- An `.rpm` does not list the folders of the system, such as `/usr/bin`, because other packages have them there. Your own folders
  belong to the package.

### Permissions

Every user can read what a package installs, and only root can change it. `linux.modes` gives a file or folder other permissions:

```ts
linux: {
  modes: {
    "/etc/example/secret.conf": "0600",
    "/var/lib/example": "0750",
  },
}
```

- The permissions are three or four octal digits in quotes, as `chmod` takes them. The path is that of a file or folder in the package, not
  that of a link or of a folder of the system such as `/usr/bin` (`KOMPOU1820`).
- `"4755"` makes a program run as root, whoever starts it. Every user of the computer can then use its mistakes.
- Everything belongs to `root:root`. For another owner, use `chown` in `linux.postinstall`, which makes the user account first when the
  system does not have it. `chown` takes the first digit of `4755` away from a file: use `chmod` after it.
- A package is no place for a secret: everyone who has the file can unpack it, whatever the permissions say.

An upgrade does not always change the permissions of what is already installed:

| | `.deb` | `.rpm` |
| --- | --- | --- |
| a file that is not a configuration file | gets those of the new release | gets those of the new release |
| a configuration file | keeps those it has | gets those of the new release, unless the user changed its content |
| a folder | keeps those it has | gets those of the new release |

When a new release makes a file or folder private that an earlier one installed for everyone, use `chmod` in `linux.postinstall` as well.

## Dependencies

A program needs the libraries it was linked with, and Linux systems have them in packages. Build the programs on the oldest system you
support: one that was linked with the C library of a newer system does not start there, whatever the package says.

### In a .deb

Name the packages with the libraries in `depends`:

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

### In an .rpm

rpm knows libraries by their names, so Kompou reads them from the programs of the package, with the versions of their symbols, as
`rpmbuild` does: `libasound.so.2()(64bit)`, `libc.so.6(GLIBC_2.34)(64bit)`. dnf finds the packages that have them, and refuses the
installation on a system whose C library is too old. Libraries that are in the package itself are left out.

`requires` is for what Kompou cannot see: programs that yours starts, libraries that it opens while it runs, and the interpreter of a
script that is not for `/bin/sh`.

```ts
linux: {
  rpm: { license: "MIT", requires: ["/usr/bin/python3", "gtk3 >= 3.24", "(pipewire or pulseaudio)"] },
}
```

An entry is the name of a package, the path of a file or the name of a library, with a version when it matters (`<`, `<=`, `=`, `>=`,
`>`). An expression in parentheses combines several with `or`, `and` and `if`; `obsoletes` takes names alone. An entry in the form
of Debian, such as `gtk3 (>= 3.24)`, is an error (`KOMPOU1812`). Names of packages differ between Fedora and openSUSE more often than
the names of libraries and the paths of programs.

`rpm -qp --requires installer.rpm` lists what the package asks for.

## Services

Install the unit file of a service into `LinuxSystemdSystemFolder`, as a file:

```ts
components: {
  Service: { directory: "LinuxSystemdSystemFolder", feature: "Main", file: "linux/example-synth.service" },
}
```

The package does the rest for each `.service`, `.socket`, `.timer` and `.path` file with an `[Install]`
section:

| When | What |
| ---- | ---- |
| first installation | enables it, and starts it after `postinstall` |
| upgrade | restarts it, after `postinstall`. A unit that the administrator disabled stays disabled and stopped |
| removal | stops it, before `preremove`, and disables it |
| purge (`.deb`) | forgets whether it was enabled |

- A unit without `[Install]`, and a template (`example@.service`), are only installed.
- A unit that a new release does not have any more is not stopped: do that in `preinstall`, with
  `systemctl disable --now <unit>` when the first argument is `upgrade`.
- An `.rpm` enables the units by their names. The presets of Fedora and RHEL, which leave the services of most packages off, do not
  apply to them.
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

Icons go below `LinuxIconsFolder`, e.g. into `256x256/apps`, or an `.svg` into `scalable/apps`;
[examples/desktop-app](../examples/desktop-app/installer.ts) has a menu entry with one. The package needs no script for any of this:
the systems
update their databases themselves when a package changes these folders.

## Configuration files

An upgrade keeps what the user changed in a configuration file. The formats differ in the rest:

| | `.deb` | `.rpm` |
| --- | --- | --- |
| the user changed the file, and the new release has another version of it | dpkg asks which one to use | the user's stays, and the new one is put next to it as `<file>.rpmnew` |
| the product is removed | the files stay, until `apt purge` | a changed file stays as `<file>.rpmsave`, an unchanged one is deleted |

Every file below `/etc` is a configuration file. List others in `linux.configFiles`, with their installed paths
(`KOMPOU1811` when the package has no such file).

## Scripts

`preinstall`, `postinstall`, `preremove` and `postremove` are scripts for `/bin/sh`, run as root:

| Script | Runs | First argument |
| ------ | ---- | -------------- |
| `preinstall` | before the files are installed | `install` or `upgrade` |
| `postinstall` | after the files are installed | `install` or `upgrade` |
| `preremove` | before the files are deleted | `remove` |
| `postremove` | after the files are deleted | `remove`; in a `.deb` again with `purge` |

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
- Start a script with `set -e` to stop at the first command that fails. What a script that fails does to the installation or the removal:

  | Script | `.deb` | `.rpm` |
  | ------ | ------ | ------ |
  | `preinstall` | stops it: nothing is installed | the same |
  | `postinstall` | the package is installed but not configured, and apt reports an error | a warning; the package is installed |
  | `preremove` | stops it: the product stays | the same |
  | `postremove` | the files are deleted, and apt reports an error | a warning; the package is removed |

  In an `.rpm`, a `postinstall` that fails also skips the start of the services. Check in `preinstall` what has to hold.
- An `.rpm` has no `purge`: what is to go with the product goes when the argument is `remove`.
- In a `.deb`, after a removal without `purge`, dpkg still knows the product, and installing it again gives `postinstall` the argument
  `upgrade`. Test for what the script needs, such as a user account, when that matters.
- The scripts cannot ask questions: the installation may run without a terminal.

## What a Linux package cannot install

A Linux package installs files and runs scripts. The declarations that only Windows Installer carries out are errors (`KOMPOU1805`), as they are
for [macOS](macos.md#what-a-macos-package-cannot-install), so that a package does not silently install less than its `.msi`:

- `registry`, `removeRegistry`, `environment`, `services`, `iniFiles`, `extensions`, `classes`,
  `typeLibs`, `shortcuts`, `removeFiles`, `moveFiles`;
- `permissions` and `font` of files, `permissions` of `createFolders` (Linux has [`linux.modes`](#permissions));
- the conditions of features and components, `launchConditions`, `searches`;
- `customActions`, `closeApplications`, `firewall`, `configEdits`, `scheduledTasks`;
- `binaries`, `tables`, `sequences`, `ui.pages`.

Leave them out of the Linux build with `target()`, e.g. `registry: target() === "msi" ? [...] : undefined`. For `services`, `shortcuts`
and `extensions`, install the files that Linux has instead ([Services](#services), [Menu entries and file
types](#menu-entries-and-file-types)).

`duplicateFiles` and the `configurableDirectory` of features are not supported (`KOMPOU1806`).

## Upgrades and removal

A package with the same `packageName` and a higher version replaces the installed one. The files that the new release does not have are
deleted, and those of the user stay. `majorUpgrade` has no effect. No uninstaller is needed ([uninstall.md](uninstall.md)).

To ship a package again with the same version, for instance after a change of its scripts, raise `revision`: `1.5-2` replaces `1.5-1`, and in a
`.deb` also `1.5`. A higher version starts again without one.

`epoch` is for a product whose version numbers started again: with `epoch: 1`, version `1.0` replaces `2024.3`. Every later release needs the
same epoch or a higher one, because a package without it is older than all that have one. Packages that ask for a version of this one
have to name the epoch too: `example-synth (>= 1:1.0)`.

What the program or a script wrote, the system does not know: delete it in `postremove`. Files in home folders stay.

In a `.deb`:

- `apt` does not install an older version unless it is asked to with `--allow-downgrades`; `dpkg -i` does, with a warning.
- `apt remove example-synth` deletes the files, except the configuration files; `apt purge example-synth` deletes those too. Delete what
  the user may want back only when the argument of `postremove` is `purge`.
- When `/opt` is empty after a removal, dpkg deletes it too, and so it does with folders such as `/usr/local/bin` when the package had files
  there.

In an `.rpm`:

- `rpm -U` refuses an older version unless it is asked to with `--oldpackage`. The dnf of Fedora installs one that is given to it by
  path.
- `dnf remove example-synth` deletes the files; [changed configuration files](#configuration-files) stay under another name.

To give the product another `packageName`, name the old one in `deb.conflicts` and `deb.replaces`, and in `rpm.obsoletes`. The scripts
of the new package then run with `install`, and those of the old one with `remove`. In an `.rpm` that removal comes last, after
`postinstall` of the new package, so a `preremove` or `postremove` of the old one must not undo what the new one needs. Services that
both have keep running.

## Signing

Kompou does not sign a `.deb`. apt checks the signature of the repository that a package comes from, not one in the package, and does not
check a file given to it by path. Publish the SHA-256 of a package that users download.

An `.rpm` can carry a signature, made with a GPG key. `kompou build --signing` signs it with `gpg`, on Windows, macOS and Linux, without
`rpmsign`. This `signing.json` names the key by its fingerprint (`gpg --list-secret-keys` shows it):

```json
{
  "signer": "gpg",
  "gpg": { "key": "0123456789ABCDEF0123456789ABCDEF01234567" }
}
```

```console
kompou build --target rpm --signing signing.json
```

| Key of `gpg` | Meaning |
| ------------ | ------- |
| `key` | **required.** the key, as `gpg --local-user` takes it: its fingerprint, key ID or user ID |
| `path` | the `gpg` program (default: on `PATH`). GnuPG 2.2 or later; on Windows that of Gpg4win |
| `homedir` | the folder of the keyring, relative to signing.json (default: that of `gpg`) |
| `passphraseEnv` | the name of the environment variable with the passphrase. Without it, `gpg-agent` has the passphrase or asks for it |

An RSA key of 3072 bits or more is the safe choice: every rpm reads its signatures. For Ed25519, rpm 4.16 or later is needed.
Kompou refuses a signature that rpm does not read, such as one with SHA-1 (`KOMPOU0429`).

The signature covers the header, which has the digest of the payload, so the files are not signed on their own: the definition's
`signing` has no effect, and `--staging` and `--payload` are refused. Only the signature part of the file changes; the rest has the
bytes of the unsigned package. Two signed builds differ in that part, since a signature has its time in it.

A CI job that holds the key can sign a package that another job built:

```console
kompou sign --stage rpm out.rpm --signing signing.json
```

It refuses an `.rpm` that is signed already (`KOMPOU0421`). For a key that `gpg` cannot use, such as one of a cloud service, the
[command signer](signing.md#any-signing-command) runs a program that signs the `.rpm` in place.

Users import the public key once. Then rpm and dnf can check the package:

```console
gpg --armor --export <fingerprint> > example.asc      # publish this file
sudo rpm --import example.asc
rpm -Kv app.rpm                                       # Header V4 RSA/SHA256 Signature, key ID ...: OK
```

dnf installs an unsigned package given to it by path with a warning, or refuses it when `localpkg_gpgcheck` is on; `zypper` asks first.

## Inside a .deb

A `.deb` is an `ar` archive of three files:

```text
debian-binary      the version of the format, 2.0
control.tar.gz     control (name, version, dependencies, ...), conffiles, and the scripts preinst, postinst, prerm, postrm
data.tar.gz        the files, folders and links, with owners and modes
```

`dpkg-deb --info <package>` shows the first two on Debian and Ubuntu, and `dpkg-deb --contents <package>` the last.

The same definition and files give the same `.deb` and the same `.rpm`, byte for byte, on Windows, macOS and Linux, except for the time
written into them: the time of the build, or `SOURCE_DATE_EPOCH` (seconds since 1970) when it is set.

## Inside an .rpm

An `.rpm` has the format of RPM 4 (version 3 of the file), which every supported system reads:

```text
lead               96 bytes that name the package, for programs such as file
signature          SHA-1 and SHA-256 of the header, the sizes, and the signature of the header when the package is signed
header             name, version, license, dependencies, scripts, and the list of the files with owners, modes and SHA-256
payload            the files, folders and links: a cpio archive, compressed with gzip
```

There are no MD5 digests. `rpm -qpi <package>` shows the header, `rpm -qp --scripts <package>` the scripts, `rpm -qplv <package>` the
files, and `rpm -K <package>` checks the digests. `bsdtar -tvf <package>` lists the files on systems without rpm.

## Importing a .deb or an .rpm

`kompou import` turns a `.deb` or `.rpm` that Kompou built back into a definition, with the files it installs. Built again by the same
version of Kompou with the time of the original (the import prints it; set the environment variable `SOURCE_DATE_EPOCH` to it), the
definition gives the same bytes. A product whose definition is lost can be built again from its release this way.

```console
$ kompou import unit-synth.deb -o imported/installer.ts
$ SOURCE_DATE_EPOCH=1700000000 kompou build imported/installer.ts --target deb -o rebuilt.deb
$ cmp unit-synth.deb rebuilt.deb
```

When the bytes of two packages differ, `kompou diff` says where ([cli.md](cli.md#two-deb-or-two-rpm-files)).

It works on Windows, macOS and Linux, and is experimental as the targets are ([above](#enabling-the-linux-targets)).

| From | To |
| ---- | -- |
| the name, version, maintainer, summary, description and homepage | `linux.packageName`, `maintainer`, `summary`, `description`, `homepage`; `product.version`, and `linux.version` when the version is not numbers alone; `linux.epoch` and `revision` |
| the processor | `product.platform` |
| the files | `files/` with their installed paths; `components`, and `directories` below the [folders](#folders) of Kompou |
| links with an absolute target | `linux.links` |
| links with a relative target | links in `files/`, which are packaged as links again |
| empty folders | a component without files |
| the scripts of the definition, taken out of those that Kompou wrote around them | `linux.preinstall`, `postinstall`, `preremove` and `postremove`, in `linux/` |
| the configuration files that are not below `/etc` | `linux.configFiles` |
| permissions other than those that Kompou gives by itself | `linux.modes` |
| the relations to other packages; the section or the license | `linux.deb` or `linux.rpm`, without those that Kompou adds itself |

What a package does not hold is made up, and listed at the top of `installer.ts`:

- `product.name` is the name of the package, and `product.upgradeCode` is made from it. Give them the values of the product's `.msi`
  when it has one.
- `product.manufacturer` of a `.deb` is the name of its maintainer. An `.rpm` has the manufacturer.
- The components: one per folder.

A definition from a `.deb` has no `linux.rpm`, and the reverse: add the section for the other format to build both. The signature of an
`.rpm` is not kept: build with `--signing` to sign the rebuilt one ([Signing](#signing)).

A script whose first line has options, such as `#!/bin/sh -e`, comes back with `set -e` as its first command, which is how the package has it.
On Windows, making the links needs the developer mode or an administrator; without it they are left out with a warning (`KOMPOU8009`).

There is no mark in a package that says who built it: the import writes what it read again in memory, and compares. A package that is
different, also one of Kompou that this version would write in another way, is read as one of [another
tool](#importing-a-package-of-another-tool), and the import names the part that differs. When only the way it is stored differs, such as
its compression, or a `.deb` has a part besides, such as the signature `_gpgorigin`, it is still read as one of Kompou, and a line at the
top of the definition says that a rebuilt one has other bytes, or is without that part.

The package is read and checked as a whole before the first file is written. The import runs nothing of it, but the definition builds
a package with its scripts: read them, in `linux/`, before you install one that you made from a package of someone else.

### Importing a package of another tool

A `.deb` of `dpkg-deb`, an `.rpm` of `rpmbuild`, or one of a program that writes the same formats, gives a definition too. A package
built from it installs the same files under the same package name. It is not the same package: a definition has no key for much of what
these tools can write. What is missing is listed at the top of `installer.ts`, with a warning when the product may need it.

```console
$ kompou import unit-tool_2.0-3_amd64.deb -o imported/installer.ts
$ kompou build imported/installer.ts --target deb -o rebuilt.deb
$ kompou diff unit-tool_2.0-3_amd64.deb rebuilt.deb
```

The [comparison](cli.md#two-deb-or-two-rpm-files) lists every relation, script and file that the rebuilt package has otherwise.

| From | To |
| ---- | -- |
| the name | `linux.packageName`; capitals become lowercase and `_` becomes `-`, with a warning (`KOMPOU8014`) |
| the version | `product.version` and `linux.version`, `linux.epoch`, and the revision or release as `linux.revision`. Characters that these cannot have become `.` or `+` (`KOMPOU8014`) |
| the processor | `product.platform`. A package for every processor (`all`, `noarch`) becomes one for x64, and an `.rpm` for `i386` to `i586` one for `i686` (`KOMPOU8014`) |
| the maintainer or packager | `linux.maintainer`; with the address `unknown@example.invalid` when it has none |
| files in the [folders](#folders) of Kompou, also those of a `.deb` that has them in `/bin` and `/lib` | `files/`, with their paths in `/usr/bin` and `/usr/lib`, which are the same folders on the supported systems |
| hard links | copies of the file |
| links to something in the package | links in `files/`, or `linux.links`: a relative link outside of the folders of Kompou, as in `/usr/games`, gets an absolute target there, and so does one that goes up (`..`) from another link |
| `conffiles`, `%config` | `linux.configFiles`, for those that are not below `/etc` |
| permissions | `linux.modes`, for files and folders that have others than Kompou gives by itself; of an `.rpm`, those in its header, which rpm sets |
| `Depends` and `Pre-Depends`, `Recommends`, `Conflicts`, `Replaces` | `linux.deb.depends`, `recommends`, `conflicts`, `replaces` |
| `Requires`, `Recommends`, `Conflicts`, `Obsoletes` | `linux.rpm.requires`, `recommends`, `conflicts`, `obsoletes`; the build finds the libraries again that the programs need |

The definition has the version of the original, with its epoch and revision, and there is no warning about it. Raise `linux.revision` before
you ship the rebuilt package: apt and dnf take two packages with one version for the same, and a computer that has the original keeps it.

Look at these warnings before you ship the definition:

- The name and the version (`KOMPOU8014`). A package whose name changed does not replace the original: name the old one in
  `linux.deb.conflicts` and `replaces`, or in `linux.rpm.obsoletes`. When the version changed, compare the two (`dpkg --compare-versions`,
  `rpmdev-vercmp`): a computer that has the original upgrades only to a higher one.
- Files (`KOMPOU8012`). A definition installs into the [folders](#folders) of Kompou. Files elsewhere, such as in `/usr/include`,
  `/var/spool` or `/srv`, are left out, and so are devices, files that the package only names (`%ghost`), and links to something
  that is not in the package. When nothing remains, the import refuses the package (`KOMPOU8005`).
- Scripts (`KOMPOU8011`). They are in `linux/scripts/`, and nothing runs them. The [scripts](#scripts) of a definition get other
  arguments than those of `dpkg` and `rpm`, and Kompou enables and starts the services itself: write what is still needed, and give it as
  `linux.postinstall` and the others.
- Relations and properties (`KOMPOU8015`) that have no key: `Breaks`, `Provides`, `Suggests`, `Multi-Arch`, `Essential`, triggers and
  others. An `.rpm` provides its own name and version again; a name that only looks alike, such as `nodejs(engine)`, is left out with
  the others.
- Owners and capabilities (`KOMPOU8016`). Everything belongs to `root:root` in the definition, so a service that runs as another user may
  lack its folder or its configuration: a file with 0640 for `root:example` becomes one that only root can read. Give them back with `chown`
  and `setcap` in `linux.postinstall`. A program that ran as another user or group than root (4755, 2755) loses that, so that it does
  not run as root instead.

What an `.rpm` marks its files as (`%doc`, `%license`, `%config(missingok)`, `%lang`) is left out too, which the top of the definition
says without a warning. `rpm -qd` then lists no documentation for the rebuilt package, and dnf installs it also where it is set to leave
documentation out (`tsflags=nodocs`).

Packages that no definition can build are refused (`KOMPOU8001`): those for other processors, source packages, those with a name of one
character, an `.rpm` with a file of 4 GiB or larger, and one whose files are not those that its header names. So are those compressed with bzip2 or lzma, as very
old ones are; gzip, xz and zstd are read.

## Working on the Linux targets

| What | Where |
| ---- | ----- |
| reading the `linux` section; its types | `src/ir/FromJson.cpp`, `src/ir/Model.h`; `types/msi.d.ts` |
| errors and warnings about the definition | `src/linuxpkg/Check.cpp` |
| from the definition to files, links and units | `src/linuxpkg/Lower.cpp`, `Elf.cpp` |
| the scripts of the packages | `src/linuxpkg/Scripts.cpp` |
| the `.deb` | `src/linuxpkg/Tar.cpp`, `Deb.cpp` |
| the `.rpm` | `src/linuxpkg/RpmHeader.cpp`, `Rpm.cpp` |
| decompressing gzip, xz and zstd | `src/linuxpkg/Unpack.cpp` |
| reading a `.deb`: ar, tar | `src/linuxpkg/DebReader.cpp`, `TarReader.cpp` |
| reading an `.rpm`: header, cpio | `src/linuxpkg/RpmReader.cpp`, `RpmHeader.cpp`, `src/core/CpioReader.cpp` |
| `kompou import` of both | `src/linuxpkg/Import.cpp`, `src/core/OutputFolder.cpp` |
| what packages of other tools say, in the words of a definition | `src/linuxpkg/OtherTools.cpp` |
| `kompou diff` of both | `src/linuxpkg/Compare.cpp`, `src/core/PackageDiff.cpp` |

The tests of a build with the targets (`ctest -R linux`) build each package twice, compare it with the bytes that every system has to give,
and read it back with libarchive (`bsdtar`). `import.deb-*` and `import.rpm-*` build packages, import them, build them again and compare the
bytes; `import.deb-other` and `import.rpm-other` do it with packages as other tools write them, and compare the definitions and the
files; `linux.readers` ([tests/linux_reader_tests.cpp](../tests/linux_reader_tests.cpp)) imports and compares crafted and damaged ones, and
`diff.linux` compares packages from the command line. A new key, or
a change to what the writers write, needs its counterpart in `src/linuxpkg/Import.cpp`, or these tests fail. A build without the targets
has `linux.not-built-*` instead, which check the refusal.

`linux.separation`, in every build, keeps the writers apart from the rest of Kompou: only `src/pipeline/BuildPipeline.cpp` and
`src/cli/SignCommand.cpp` call them, and only `src/cli/Commands.cpp` calls the import and the comparison, inside
`#if KOMPOU_LINUX_TARGETS`, the writers of the other packages use nothing of `src/linuxpkg` but the names of the folders, and a kompou built without the targets has none of their code.

[tests/linux/install-check.sh](../tests/linux/install-check.sh) (`.deb`) and
[install-check-rpm.sh](../tests/linux/install-check-rpm.sh) (`.rpm`) install, upgrade and remove two releases of that package and check
the files, the configuration files, the service, the file type and the arguments of the scripts. They change the system and need root:
run them in a throwaway VM. [build-packages.sh](../tests/linux/ci/build-packages.sh) builds the packages, and
[check-in-container.sh](../tests/linux/ci/check-in-container.sh) runs the checks on another distribution, in a container with systemd:

```sh
sh tests/linux/ci/build-packages.sh <kompou> packages
sudo sh tests/linux/install-check.sh packages/keys-1.2.3-x64.deb packages/keys-1.3.0-x64.deb
sudo sh tests/linux/ci/check-in-container.sh fedora:45 packages
```

[linux-pkg.yml](../.github/workflows/linux-pkg.yml), started by hand, does this for a kompou built on Windows, macOS and Linux: the packages
of all of them have to be the same bytes, and are installed on Debian, Ubuntu, Fedora, AlmaLinux and openSUSE. test.yml does not call it.

## Diagnostics

The checks of the Linux targets use the codes `KOMPOU1800`–`1899` (the definition) and `KOMPOU4200`–`4299` (writing the packages), and the
codes of `.msi` builds where the mistake is the same. The import uses those of `kompou import` (`KOMPOU8000`–`8099`), and
the comparison `KOMPOU6020` and `KOMPOU6021`. See [diagnostics.md](diagnostics.md#linux-packages-kompou18001899).
