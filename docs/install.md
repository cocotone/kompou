# Installing Kompou

One line downloads the latest release, unpacks it into your user folder and puts `kompou` on PATH. It needs no
administrator rights, sudo, or Node.js.

Windows (PowerShell):

```powershell
irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex
```

macOS and Linux:

```sh
curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh
```

Or with a package manager. On Windows, winget ([below](#winget)):

```powershell
winget install --id COCOTONE.Kompou
```

On macOS and Linux, [Homebrew](https://brew.sh/) ([below](#homebrew)):

```sh
brew install --cask cocotone/tap/kompou
```

Open a new terminal, then make your first package: `kompou init my-installer`
([getting-started.md](getting-started.md)). To update, run the same script line again,
`winget upgrade --id COCOTONE.Kompou` with winget, or `brew upgrade --cask kompou` with Homebrew.

For `kompou-gui` on Linux, use [the .deb and .rpm packages](#the-deb-and-rpm-packages) or a `-gui` package
([by hand](#installing-by-hand)): the scripts and Homebrew do not install them.

- [What the scripts install](#what-the-scripts-install)
- [Options](#options)
- [In CI](#in-ci)
- [Updating and uninstalling](#updating-and-uninstalling)
- [winget](#winget)
- [Homebrew](#homebrew)
- [Installing by hand](#installing-by-hand)
- [The .deb and .rpm packages](#the-deb-and-rpm-packages)
- [How the scripts work](#how-the-scripts-work)
- [Trust](#trust)

## What the scripts install

![What the install scripts put where: the release file for each system, the folder, and the PATH entry](images/install-layout.svg)

| System | Package | Folder (default) | On PATH |
| ------ | ------- | ---------------- | ------- |
| Windows x64, x86, Arm64 | `kompou-<version>-win-<cpu>.zip`: `kompou.exe`, `kompou-gui.exe`, `esbuild.exe` | `%LOCALAPPDATA%\Programs\Kompou` | the folder |
| macOS 11 or later | `kompou-<version>-macos-universal.dmg`: `bin/kompou`, `bin/esbuild`, `kompou-gui.app` | `~/.kompou` | `~/.kompou/bin` |
| Linux x64, Arm64 | `kompou-<version>-linux-<cpu>.tar.gz`: the static build, `kompou` and `esbuild` (no `kompou-gui`) | `~/.kompou` | `~/.kompou/bin` |

The package is unpacked whole, as it is in the release, with the docs, the examples, the practices and
`msi.d.ts`; on Windows and macOS also with the tools of [extras/](../extras/README.md) that run there.

- **esbuild** compiles the `.ts` definitions. Kompou uses the copy next to itself, whatever else is on PATH, unless the
  project has its own ([cli.md](cli.md#build)). On Windows that copy is on PATH too, because it is in the same folder as
  `kompou.exe`.
- **kompou-gui** on macOS: open `kompou-gui.app` from the folder, or move it to `/Applications`.

## Options

| `install.ps1` (as a file) | `install.sh` (after `sh -s --` when piped) | Environment variable | |
| --- | --- | --- | --- |
| `-Version 1.4.0` | `--version 1.4.0` | `KOMPOU_VERSION` | the release to install (default: the latest) |
| `-Dir <folder>` | `--dir <folder>` | `KOMPOU_INSTALL` | where to install |
| `-Arch x64` | | `KOMPOU_ARCH` | the Windows zip: `x64`, `x86` or `arm64` |
| `-NoModifyPath` | `--no-modify-path` | `KOMPOU_NO_MODIFY_PATH=1` | do not change PATH (GitHub Actions still gets `$GITHUB_PATH`) |
| | | `KOMPOU_RELEASES_URL` | a mirror of `https://github.com/cocotone/kompou/releases` with the same layout |

`irm | iex` takes no arguments. Set environment variables first:

```powershell
$env:KOMPOU_VERSION = "1.4.0"; irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex
```

Piped, `install.sh` takes its options after `sh -s --`:

```sh
curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh -s -- --version 1.4.0
```

## In CI

Pin the version, so that a build does not change when a release is published:

```yaml
- name: Install Kompou
  if: runner.os == 'Windows'
  shell: pwsh
  run: |
    $env:KOMPOU_VERSION = "1.4.0"
    irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex
- name: Install Kompou
  if: runner.os != 'Windows'
  run: curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh -s -- --version 1.4.0
- run: kompou build installer.ts
```

## Updating and uninstalling

This is for the scripts; [winget](#winget), [Homebrew](#homebrew) and
[the .deb and .rpm packages](#the-deb-and-rpm-packages) have their own commands.

Run the script again to update: it replaces the folder with the release it installs. **Check for updates…** in the
Help menu of kompou-gui says whether there is a newer release ([gui.md](gui.md)).

To uninstall, remove the folder. Then remove the PATH entry the script added:

- Windows: remove the folder from the user `Path` under Settings > System > About > Advanced system settings >
  Environment Variables.
- macOS and Linux: remove the line under `# Kompou (install.sh)` in the startup file.

## winget

The package is [COCOTONE.Kompou](https://github.com/microsoft/winget-pkgs/tree/master/manifests/c/COCOTONE/Kompou) of the
winget community repository. It installs the same zip as `install.ps1`, for x64, x86 or Arm64, with `kompou` and
`kompou-gui`. winget is part of Windows 11, current versions of Windows 10, and Windows Server 2025.

| | Command |
| --- | --- |
| Install | `winget install --id COCOTONE.Kompou` |
| Install a given version | `winget install --id COCOTONE.Kompou --version 1.4.3` |
| Update | `winget upgrade --id COCOTONE.Kompou` |
| Remove | `winget uninstall --id COCOTONE.Kompou` |

winget has Kompou from 1.4.3 on. Each version is reviewed in the community repository first, so a new release can reach
winget later than the install scripts.

The programs, the docs and the examples are in a folder under `%LOCALAPPDATA%\Microsoft\WinGet\Packages` whose name starts
with `COCOTONE.Kompou`; winget puts that folder on the user PATH. A Kompou of `install.ps1` in
`%LOCALAPPDATA%\Programs\Kompou` stays as it is, and the one that comes first on `PATH` runs.

## Homebrew

The cask is in the project's own tap, [cocotone/homebrew-tap](https://github.com/cocotone/homebrew-tap). It
installs the same release files as `install.sh`:

| | macOS | Linux on x64, Arm64 |
| --- | --- | --- |
| Package | `kompou-<version>-macos-universal.dmg` | `kompou-<version>-linux-<cpu>.tar.gz` |
| Installs | `kompou` on PATH, and `kompou-gui.app` in `/Applications` | `kompou` on PATH (no `kompou-gui`) |

| | Command |
| --- | --- |
| Install | `brew install --cask cocotone/tap/kompou` |
| Update | `brew upgrade --cask kompou` |
| Remove | `brew uninstall --cask kompou` |

Install with the full name, `cocotone/tap/kompou`. Homebrew 6.0.0 and later load a cask from a tap outside Homebrew only
when it is trusted, and the full name trusts this cask alone.

The docs, the examples and the rest of the package are in a folder under `$(brew --caskroom)/kompou/<version>`. A
Kompou of `install.sh` in `~/.kompou` stays as it is, and the one that comes first on `PATH` runs.

## Installing by hand

Download the package of your system from the [releases](https://github.com/cocotone/kompou/releases), unpack it where you
like, and put the folder in the last column on PATH.

| System | File | On PATH |
| ------ | ---- | ------- |
| Windows on x64 | `kompou-<version>-win-x64.zip` | the folder itself |
| Windows on Arm64 | `kompou-<version>-win-arm64.zip` | the folder itself |
| 32-bit Windows 10 | `kompou-<version>-win-x86.zip` | the folder itself |
| macOS 11 or later, Apple silicon and Intel | `kompou-<version>-macos-universal.dmg`: open it and copy its folder out | `bin` |
| Linux on x64, Arm64 | `kompou-<version>-linux-x64.tar.gz`, `-linux-arm64.tar.gz` | `bin` |
| Linux on x64, Arm64, with `kompou-gui` | `kompou-<version>-linux-x64-gui.tar.gz`, `-linux-arm64-gui.tar.gz` | `bin` |

Every one of them builds packages for x64, x86 and ARM64 Windows, and for macOS. Keep the files of a package together:
Kompou compiles `.ts` definitions with the `esbuild` next to it. [build.md](build.md#user-environments) has the Windows
versions each zip runs on, and [platforms.md](platforms.md#requirements-and-packages) the Linux distributions.

The `examples` folder of the package is ready to build: `kompou build examples/hello/installer.ts`.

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

## How the scripts work

![How install.ps1 and install.sh install Kompou: the steps, and where they stop](images/install-flow.svg)

`install.ps1` and `install.sh` take the same steps. Steps 1 to 7 change nothing in the install folder,
so a stop there (a red box) leaves an earlier installation as it was.

- **The package for the system (2).**
  - `install.ps1` reads the CPU of Windows from the registry (`PROCESSOR_ARCHITECTURE` of the system), not of the
    PowerShell that runs it. So a 32-bit PowerShell, or an x64 one emulated on Windows on Arm, still gets the native zip.
  - `install.sh` reads `uname`. macOS 11 or later gets the universal disk image (`.dmg`; the zip for releases that have
    no disk image, 0.18.0 and earlier). Linux on x86_64 or aarch64 gets the static tar.gz of that CPU.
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
- **PATH (10).** The first case that applies:
  1. In GitHub Actions, the folder goes into `$GITHUB_PATH` for the next steps of the job. The registry and the startup
     files are left alone.
  2. `install.sh` changes nothing when the folder is already on PATH.
  3. `-NoModifyPath` or `--no-modify-path` only prints the folder.
  4. `install.ps1` adds the folder to the user `Path` in `HKCU\Environment`, unless it is there. It writes the
     value as `REG_EXPAND_SZ` with the other entries as they are, tells Windows the environment changed, and updates
     the PowerShell that ran it.
  5. `install.sh` adds one line to the startup file of your shell: `~/.zshrc`, `~/.bashrc` (on macOS
     `~/.bash_profile`), `~/.config/fish/conf.d/kompou.fish`, or `~/.profile`.

The temporary and staging folders are removed in every case, also after a stop. The scripts write
nothing outside the install folder except that PATH entry.

The files come from the GitHub release that the release workflows make
([releasing.md](releasing.md)); the scripts read them as they are named there.

## Trust

The checksums come from the same release as the package. They catch a broken or incomplete download, but not a
release that was replaced on GitHub. To check further: on Windows, the signature of `kompou.exe` (shown by the
script); on macOS, the Developer ID signature and notarization of the package (`codesign --verify`,
`spctl --assess`); on Linux, the GPG signature of the package, `<file>.asc`, in the releases
after 1.3.4 ([above](#checking-the-signature)). If you would rather read a script before it runs, download it
first and run the file.

winget and Homebrew check the package against a SHA-256 kept outside the release: in the manifest of the winget community
repository, and in the cask of the tap.

The files of the releases after 1.3.2 also have an attestation: a signed record, kept by GitHub outside the release,
that a release workflow of this repository made the file. The install scripts do not check it. To check it, download the
package from the release and run the [GitHub CLI](https://cli.github.com/) (signed in with `gh auth login`):

```console
$ gh attestation verify kompou-<version>-linux-x64.tar.gz --repo cocotone/kompou \
    --signer-workflow cocotone/kompou/.github/workflows/release-linux.yml --source-ref refs/heads/main
```

The workflow is `release-windows.yml` for the `.zip` files and `release-macos.yml` for the `.dmg`. The attestation says
where a file was built, not that the code in it is safe.
