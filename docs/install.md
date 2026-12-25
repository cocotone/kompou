# Installing Kompou

Two scripts install the package of a GitHub release in your user folder and put `kompou` on PATH. They
need no administrator rights, sudo, or Node.js.

```sh
# macOS and Linux
curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh
```

```powershell
# Windows (PowerShell)
irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex
```

To install by hand instead, download the package from the release yourself (see
[Getting started](../README.md#getting-started)). For `kompou-gui` on Linux, there are packages for apt
and dnf ([The .deb and .rpm packages](#the-deb-and-rpm-packages)).

- [What the scripts install](#what-the-scripts-install)
- [How the scripts work](#how-the-scripts-work)
- [Options](#options)
- [In CI](#in-ci)
- [Updating and uninstalling](#updating-and-uninstalling)
- [The .deb and .rpm packages](#the-deb-and-rpm-packages)
- [Trust](#trust)

## What the scripts install

![What the install scripts put where: the release file for each system, the folder, and the PATH entry](images/install-layout.svg)

| System | Package | Folder (default) | On PATH |
| ------ | ------- | ---------------- | ------- |
| Windows x64, x86, Arm64 | `kompou-<version>-win-<cpu>.zip`: `kompou.exe`, `kompou-gui.exe`, `esbuild.exe`, docs, examples, extras | `%LOCALAPPDATA%\Programs\Kompou` | the folder |
| macOS 11 or later | `kompou-<version>-macos-universal.dmg`: `bin/kompou`, `bin/esbuild`, `kompou-gui.app` | `~/.kompou` | `~/.kompou/bin` |
| Linux x64, Arm64 | `kompou-<version>-linux-<cpu>.tar.gz`: the static build, `kompou` and `esbuild` (no `kompou-gui`) | `~/.kompou` | `~/.kompou/bin` |

The package is unpacked whole, as it is in the release: kompou finds esbuild next to itself, and the docs
and examples come with it. On Windows, `esbuild.exe` sits next to `kompou.exe` and is on PATH with it;
Kompou uses that copy whatever else is on PATH. On macOS, open `kompou-gui.app` from the folder, or move
it to `/Applications`. On Linux, `kompou-gui` comes with the `-gui`, `.deb` and `.rpm` packages of
the release ([platforms.md](platforms.md)), which the scripts do not install.

## How the scripts work

![How install.sh and install.ps1 install Kompou: the steps, and where they stop](images/install-flow.svg)

`install.sh` and `install.ps1` take the same steps. Steps 1 to 7 change nothing in the install folder,
so a stop there (a red box) leaves an earlier installation as it was.

- **The package for the system (2).** `install.sh` reads `uname`: macOS 11 or later gets the universal
  disk image (`.dmg`; the zip for releases that have no disk image, 0.18.0 and earlier), Linux on x86_64 or aarch64 the static tar.gz of that CPU. `install.ps1` reads the CPU of Windows
  from the registry (`PROCESSOR_ARCHITECTURE` of the system), not of the PowerShell that runs it, so a
  32-bit PowerShell, or an x64 one emulated on Windows on Arm, still gets the native zip.
- **The folder (3).** The scripts replace only what they made: a folder that holds `.kompou-install`,
  or one that is empty or does not exist. Any other folder stops the script before the download, so
  `--dir` pointed at the wrong place cannot remove anything.
- **The version (4).** Without a version, the scripts ask GitHub where `releases/latest` leads (one
  `HEAD` request, no API call and so no API rate limit) and read the version from the tag in the
  redirect.
- **Download and check (5, 6).** The package and the checksum file of the same release go to a
  temporary folder. A package missing from the release stops the script with "is there a … package
  in release v<version>?" ([releasing.md](releasing.md#making-a-release) says when each package
  appears). The SHA-256 must match the package's line in the checksum file: `SHA256SUMS-windows.txt`,
  `SHA256SUMS-macos.txt` or `SHA256SUMS-linux.txt` (install.ps1 reads `SHA256SUMS.txt` for releases
  1.3.0 and earlier, which have that name).
- **Unpack and swap (7, 8).** The package is unpacked into a staging folder next to the install
  folder, on the same disk (on macOS the disk image is mounted read-only without a Finder window, its
  folder is copied out with `ditto`, and it is unmounted: nothing to do by hand), so that moving it into place is a rename. The old folder moves into the
  staging folder, then the new one takes its place; if that fails, the old one is moved back. On
  Windows a running `kompou-gui.exe` keeps its folder in use: close it and run the script again.
- **Run it (9).** `kompou --version` must run from the new folder.
- **PATH (10).** The first case that applies: in GitHub Actions, the folder goes into
  `$GITHUB_PATH` for the next steps of the job (the startup files and the registry are left alone);
  `install.sh` does nothing when the folder is already on PATH; `--no-modify-path` only prints it;
  otherwise `install.sh` adds one line to the startup file of your shell (`~/.zshrc`, `~/.bashrc`, on
  macOS `~/.bash_profile`, `~/.config/fish/conf.d/kompou.fish`, or `~/.profile`), and `install.ps1`
  adds the folder to the user `Path` in `HKCU\Environment`. It keeps the value's type
  (`REG_EXPAND_SZ`) and the other entries as they are, tells Windows the environment changed, and
  updates the PowerShell that ran it.

The temporary and staging folders are removed in every case, also after a stop. The scripts write
nothing outside the install folder except that PATH entry.

The files come from the GitHub release that the release workflows make
([releasing.md](releasing.md)); the scripts read them as they are named there.

## Options

| `install.sh` (after `sh -s --` when piped) | `install.ps1` (as a file) | Environment variable | |
| --- | --- | --- | --- |
| `--version 0.14.0` | `-Version 0.14.0` | `KOMPOU_VERSION` | the release to install (default: the latest) |
| `--dir <folder>` | `-Dir <folder>` | `KOMPOU_INSTALL` | where to install |
| | `-Arch x64` | `KOMPOU_ARCH` | the Windows zip: `x64`, `x86` or `arm64` |
| `--no-modify-path` | `-NoModifyPath` | `KOMPOU_NO_MODIFY_PATH=1` | do not change PATH (GitHub Actions still gets `$GITHUB_PATH`) |
| | | `KOMPOU_RELEASES_URL` | a mirror of `https://github.com/cocotone/kompou/releases` with the same layout |

`irm | iex` takes no arguments, so set environment variables first:

```sh
curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh -s -- --version 0.14.0
```

```powershell
$env:KOMPOU_VERSION = "0.14.0"; irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex
```

## In CI

Pin the version, so that a build does not change when a release is published:

```yaml
- name: Install Kompou
  if: runner.os != 'Windows'
  run: curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh -s -- --version 0.14.0
- name: Install Kompou
  if: runner.os == 'Windows'
  shell: pwsh
  run: |
    $env:KOMPOU_VERSION = "0.14.0"
    irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex
- run: kompou build installer.ts
```

## Updating and uninstalling

Run the script again to update: it replaces the folder with the release it installs. **Check for updates…** in the
Help menu of kompou-gui says whether there is a newer release ([gui.md](gui.md)).

To uninstall, remove the folder. Then remove the PATH entry the script added: on macOS and Linux, the line under
`# Kompou (install.sh)` in the startup file. On Windows, remove the folder from the user `Path` under
Settings > System > About > Advanced system settings > Environment Variables.

## The .deb and .rpm packages

They have `kompou` and `kompou-gui`, for every user of the computer. Download the package of your system from the
[release](https://github.com/cocotone/kompou/releases); [platforms.md](platforms.md#requirements-and-packages) lists
the systems. The `.rpm` packages come with the releases from 1.4.0 on.

| | Ubuntu, Debian | Fedora |
| --- | --- | --- |
| Package | `kompou_<version>_amd64.deb` (Arm64: `_arm64.deb`) | `kompou-<version>-1.x86_64.rpm` (Arm64: `.aarch64.rpm`) |
| Install | `sudo apt install ./kompou_<version>_amd64.deb` | `sudo dnf install ./kompou-<version>-1.x86_64.rpm` |
| Update | the same, with the package of the newer release | the same, with the package of the newer release |
| Remove | `sudo apt remove kompou` | `sudo dnf remove kompou` |

`apt` and `dnf` also install the libraries the package needs. `apt upgrade` and `dnf upgrade` do not find newer
versions of Kompou: it is not in a repository they read. **Check for updates…** in the Help menu of kompou-gui says
whether there is one.

The packages put `kompou` and `kompou-gui` into `/usr/bin`. A Kompou of `install.sh` in `~/.kompou` stays as it is, and
the one that comes first on `PATH` runs.

### Checking the signature

The packages of the releases after 1.3.4 are signed with the project's GPG key. Neither `apt` nor `dnf` checks a package
installed from a file by default. To check it yourself, get the public key once, and compare its fingerprint with the one in
[SECURITY.md](../SECURITY.md#the-signing-key-of-the-linux-packages):

```console
$ curl -fsSLO https://raw.githubusercontent.com/cocotone/kompou/main/kompou.asc
$ gpg --show-keys --with-fingerprint kompou.asc
```

Each package (`.deb`, `.rpm` and `.tar.gz`) has a detached signature in the release, `<file>.asc`:

```console
$ gpg --import kompou.asc
$ gpg --verify kompou_<version>_amd64.deb.asc kompou_<version>_amd64.deb
```

`gpg` must say `Good signature from "Kompou Release Signing <company@cocotone.jp>"`. Its warning that the key is not
certified with a trusted signature means that you have not signed the key with your own.

An `.rpm` also holds a signature, which `rpm` checks once it knows the key:

```console
$ sudo rpm --import kompou.asc
$ rpm --checksig kompou-<version>-1.x86_64.rpm
```

The answer must be `digests signatures OK`. For a package without a signature it is `digests OK` alone on Fedora 44, and
`digests SIGNATURES NOT OK` on Fedora 45, as for a package whose key was not imported. `rpm -i` and `rpm -U` of Fedora 45
and later refuse both.

## Trust

The checksums come from the same release as the package. They catch a broken or incomplete download, but not a
release that was replaced on GitHub. To check further: on Windows, the signature of `kompou.exe` (shown by the
script); on macOS, the Developer ID signature and notarization of the package (`codesign --verify`,
`spctl --assess`); on Linux, the GPG signature of the package, `<file>.asc`, in the releases
after 1.3.4 ([above](#checking-the-signature)). If you would rather read a script before it runs, download it
first and run the file.

The files of the releases after 1.3.2 also have an attestation: a signed record, kept by GitHub outside the release,
that a release workflow of this repository made the file. The install scripts do not check it. To check it, download the
package from the release and run the [GitHub CLI](https://cli.github.com/) (signed in with `gh auth login`):

```console
$ gh attestation verify kompou-<version>-linux-x64.tar.gz --repo cocotone/kompou \
    --signer-workflow cocotone/kompou/.github/workflows/release-linux.yml --source-ref refs/heads/main
```

The workflow is `release-windows.yml` for the `.zip` files and `release-macos.yml` for the `.dmg`. The attestation says
where a file was built, not that the code in it is safe.
