# Kompou on macOS and Linux

Windows is the primary platform of Kompou. Kompou also runs on macOS and Linux, as a secondary platform: it builds
the same `.msi` packages from the same definitions, so a project can build its installer on a Mac or in a Linux
CI job. A few things need Windows Installer itself and stay on Windows (see [Differences](#differences-from-windows)).
Every platform also builds the macOS installer package and disk image of a definition (`--target pkg`,
`--target dmg`, [macos.md](macos.md)), the same bytes as on Windows. So do the experimental Linux packages (`--target deb`,
`--target rpm`) of a kompou built with them ([linux.md](linux.md#enabling-the-linux-targets)).

![Kompou on Windows, macOS and Linux: what each platform does](images/platforms.svg)

- [Requirements and packages](#requirements-and-packages)
- [Getting started](#getting-started)
- [Differences from Windows](#differences-from-windows)
- [kompou-gui on macOS](#kompou-gui-on-macos)
- [kompou-gui on Linux](#kompou-gui-on-linux)
- [How it works](#how-it-works)
- [Building from source](#building-from-source)

## Requirements and packages

| Package | Runs on | Contents |
| ------- | ------- | -------- |
| `kompou-<version>-macos-universal.dmg` | macOS 11 or later, Apple silicon or Intel | `bin/kompou`, `bin/esbuild`, `kompou-gui.app` |
| `kompou-<version>-linux-x64.tar.gz` | Linux on x64, any distribution | `bin/kompou`, `bin/esbuild` |
| `kompou-<version>-linux-arm64.tar.gz` | Linux on Arm64, any distribution | `bin/kompou`, `bin/esbuild` |
| `kompou-<version>-linux-x64-gui.tar.gz` | Linux on x64 with glibc 2.35 or later, GTK 3 and WebKitGTK 4.1 (Ubuntu 22.04, Debian 12 or later) | `bin/kompou`, `bin/kompou-gui`, `bin/esbuild`, `share/` |
| `kompou-<version>-linux-arm64-gui.tar.gz` | Linux on Arm64, as above | as above |
| `kompou_<version>_amd64.deb` | Ubuntu 22.04, Debian 12 or later, on x64 | the `-gui` package's programs, installed with `apt` |
| `kompou_<version>_arm64.deb` | Ubuntu 22.04, Debian 12 or later, on Arm64 | as above |
| `kompou-<version>-1.x86_64.rpm` (from 1.4.0) | the supported Fedora releases (44 and 45), on x64 | the `-gui` package's programs, installed with `dnf` |
| `kompou-<version>-1.aarch64.rpm` (from 1.4.0) | the supported Fedora releases (44 and 45), on Arm64 | as above |

- Each package also has `msi.d.ts`, `signing.schema.json` (from 1.4.2), `README.md`, `LICENSE`, `docs/`,
  `examples/`, `practices/`, `licenses/` and `sbom.spdx.json`, as the Windows zips do. `SHA256SUMS-macos.txt` and
  `SHA256SUMS-linux.txt` of the release list their SHA-256.
- The Windows-only parts of the zips are left out: the Windows tools of `extras/` and `examples/build-all.bat`.
  `examples/build-all.sh` builds every example here.
- The macOS package has [extras/tart-e2e](../extras/tart-e2e/README.md), which tests a `.pkg` or `.dmg` in a macOS
  VM.
- The `kompou` of the plain Linux packages is linked statically (musl), so it needs no libraries of the system. The
  `-gui`, `.deb` and `.rpm` packages are built with glibc for kompou-gui, which uses the system's GTK and WebKitGTK
  ([below](#kompou-gui-on-linux)).
- Node.js is not needed: Kompou runs the `esbuild` next to it to compile `.ts` definitions.
- Each `kompou` embeds the custom action host for x64, x86 and ARM64 packages, like `kompou.exe`.

## Getting started

[install.md](install.md) has a one-line script that installs the macOS package or the plain Linux one, and a way to
install each of them by hand. To try a package without installing it, unpack it:

```console
$ tar -xzf kompou-<version>-linux-x64.tar.gz        # macOS: open the .dmg and copy its folder out
$ cd kompou-<version>-linux-x64
$ bin/kompou build examples/hello/installer.ts
built /home/me/kompou-<version>-linux-x64/examples/hello/installer.msi (1 components, 1 files)
$ bin/kompou inspect examples/hello/installer.msi -o report.json
```

Put `bin/` on your `PATH`, or call `kompou` with its path; keep `esbuild` next to it. `kompou init`, the definition
and the rest of [getting-started.md](getting-started.md) are the same, except that a `.msi` is validated and
installed on Windows. The next step that `kompou init` prints is `kompou build --target pkg` on macOS and
`kompou build` on Linux.

The macOS release workflow (release-macos.yml) signs the macOS package with a Developer ID and notarizes it when the
project's signing secrets are set ([releasing.md](releasing.md)); without them the package is signed ad hoc and not
notarized. Such a package makes macOS ask before it opens a downloaded copy: check the download against
`SHA256SUMS-macos.txt`, then remove the quarantine of the unpacked folder:
`xattr -dr com.apple.quarantine kompou-<version>-macos-universal`.

## Differences from Windows

- **No ICE validation.** `kompou validate` and `kompou build --validate` need Windows Installer: they stop with
  `KOMPOU5003` (`build --validate` still writes the package, with exit code 1). Build without `--validate` and run
  `kompou validate` on Windows, for example in a Windows CI job. The checks before writing (lint and the
  `_Validation` table) run here as on Windows.
- **No LZX.** `media.compression: "lzx"` stops the build with `KOMPOU4004`; use `"mszip"` (the default) or
  `"none"`. Packages with LZX cabinets can be read (`dump`, `diff`, `import`, `inspect`).
- **Paths in the definition use `/`.** `\` is not a folder separator here, and Linux file names are
  case-sensitive: write `file: "bin/app.exe"` with the exact case of the file.
- **Code signing** ([signing.md](signing.md)) of an `.msi` works with jsign and with command signers; signtool is
  Windows-only (`KOMPOU0407`).
  - `kompou sign --stage msi` cannot record signed external cabinets in `MsiDigitalSignature` here, since that
    changes a finished package, which the port cannot do yet (`KOMPOU0420`). Use `kompou build --signing`, which
    records them before the package is written, or run that step on Windows.
  - A command signer's program must sign the file in place. osslsigncode cannot write over its input: call a script
    that signs to another file and moves it back.
- **`importRegFile`** reads `.reg` files in UTF-16LE (as regedit exports them) or UTF-8. A file in a Windows ANSI
  code page (REGEDIT4) is an error: save it as UTF-8.
- **`env()`**: environment variable names are case-sensitive.
- **`inspect` answers for a Windows target, not for this machine.** `--target win11-x64` (the default) or
  `--target win11-arm64` picks the target: Windows 11 (10.0.26100), English (United States), user `User`, computer
  name `WIN11-X64` or `WIN11-ARM64`, and the standard folders of Windows. Only `TempFolder` is this machine's
  temporary folder. An unknown target gives exit code 2.
- **`preview` measures text from tables.** The widths of the dialogs' texts come from tables made with GDI on
  Windows, for Tahoma, MS UI Gothic, Segoe UI and MS Sans Serif. Other fonts, sizes outside 6 to 72 pixels and
  characters above U+FFFF are measured approximately, and Kompou says so on stderr. Scripts whose letters join or
  change shape (Arabic, Hebrew, Thai, Indic scripts) may wrap at other places than on Windows. Bitmaps (`.bmp`) are
  embedded as PNG as on Windows; other images are embedded as they are.
- **Exit codes**: a program that ends by a signal gives 128 + the signal number.

The packages themselves are the same: the cross-platform tests build every sample and example on Windows, macOS and
Linux and compare the tables, read each OS's packages on the others, validate the macOS and Linux packages with the
ICE rules on Windows and install some of them there.

## kompou-gui on macOS

`kompou-gui.app` is the [Editor and Previewer](gui.md) in a macOS window. It can be moved to `/Applications` on its
own (it has its own esbuild inside, and a copy of `examples/` and `msi.d.ts` in `Contents/Resources` for its
Examples menu).

```console
$ open kompou-gui.app --args "$PWD/installer.ts"
```

- Paths are shown with `/`. The shortcuts use ⌘ where Windows uses Ctrl (⌘1 to ⌘4, ⌘O, ⌘⇧O, ⌘W, ⌘S, ⌘B,
  ⌘+, ⌘-, ⌘0), and ⌘⇧W closes the window; copy, paste and undo are in the Edit menu. The code editor's own keys are the
  Mac ones too (⌘F to search, ⌘Z to undo).
- The icons are drawn for macOS, which does not have the Windows icon font the page uses, and the text is in the
  Mac's fonts (the system font, SF Mono for code).
- "Show in Finder" takes the place of Explorer. "Open in editor" uses Visual Studio Code (`code` on the `PATH`
  or inside Visual Studio Code.app) when it is installed, otherwise the default text editor (without the line).
- The commands of the Help menu are in the menu bar too: **About Kompou** and **Check for Updates…** in the Kompou
  menu, with **Settings…** (⌘,), the links in the Help menu.
- The accent colour follows macOS, and so does the theme unless the Settings menu chooses one.
- Open a definition or a package from the window (drop it or use the file dialog) or as an argument. Opening
  files from the Finder or the Dock is not supported yet.
- The Previewer reports for the Windows target of `inspect` (above), not for the Mac.

## kompou-gui on Linux

`kompou-gui` also runs on Linux, in a GTK window with WebKitGTK. As the Mac app uses the system's WKWebView and
Windows its WebView2, kompou-gui uses the distribution's WebKitGTK, which gets its security fixes with the system's
updates. So it needs GTK 3 and WebKitGTK 4.1 installed: on Debian and Ubuntu the package `libwebkit2gtk-4.1-0`
(Ubuntu 22.04, Debian 12 or later), on Fedora `webkit2gtk4.1`.

On Debian and Ubuntu, install the `.deb`: `apt` installs what it needs, and Kompou appears with the desktop's
applications. The programs are in `/usr/lib/kompou/`, with `kompou` and `kompou-gui` on the `PATH` (`/usr/bin`);
`esbuild` stays next to them, out of the way of Debian's own `esbuild` package. The documentation is in
`/usr/share/doc/kompou/`; the examples, `msi.d.ts`, `signing.schema.json` and the practices are in
`/usr/share/kompou/` (linked from the documentation folder, except the practices).

```console
$ sudo apt install ./kompou_<version>_amd64.deb
$ kompou-gui installer.ts
```

On Fedora, install the `.rpm` in the same way with `dnf`. The files are in the same places, except the license texts, which
are in `/usr/share/licenses/kompou/`. The `.rpm` is not for RHEL 9 and its rebuilds, whose glibc (2.34) is older than the
2.35 it needs: use the plain `.tar.gz` there, which has no `kompou-gui`.

```console
$ sudo dnf install ./kompou-<version>-1.x86_64.rpm
```

To update, install the package of the newer release the same way; to remove Kompou, `sudo apt remove kompou` or
`sudo dnf remove kompou`. [install.md](install.md#the-deb-and-rpm-packages) also says how to check the signature.

On other distributions, unpack the `-gui` package and run `bin/kompou-gui`, with GTK 3 and WebKitGTK 4.1
installed. Its `share/` has the desktop file and the icons: copy them into `~/.local/share/` (and put
`bin/kompou-gui` on the `PATH`) for Kompou to appear with the desktop's applications. After a build from source
([below](#building-from-source)), `cmake --install build/linux-rust --prefix ~/.local` does the same.

- Paths are shown with `/`. The shortcuts are the Windows ones (Ctrl+1 to Ctrl+4, Ctrl+O, Ctrl+Shift+O, Ctrl+W,
  Ctrl+S, Ctrl+B, Ctrl++, Ctrl+-, Ctrl+0, and Ctrl+, for the Settings menu).
- The icons are drawn for Linux, as on the Mac, and the text is in the desktop's font; code is in Cascadia Mono when
  it is installed, otherwise in the distribution's monospace font (DejaVu Sans Mono and so on).
- "Show in Folder" takes the place of "Show in Explorer": the file manager opens with the file selected (Files,
  Dolphin, Nemo and others that support it), or the folder opens. "Open in editor" uses Visual Studio Code (`code`
  on the `PATH`) when it is installed, otherwise the default text editor (without the line).
- The accent colour and the theme follow the desktop's settings (the desktop portal), or else the GTK theme. The
  Settings menu can choose a theme instead.
- The Previewer reports for the Windows target of `inspect` (above), not for the Linux machine.

## How it works

The Windows code of the repository (`src/`) is compiled unchanged for macOS and Linux, with a small layer in
`porting/` that implements the Windows functions Kompou calls:

- The database and the cabinets are written by the [msi](https://github.com/mdsteele/rust-msi) and
  [cab](https://github.com/mdsteele/rust-cab) Rust crates instead of `msi.dll` and `cabinet.dll`.
- What Kompou asks Windows (cultures and code pages, the known folders, text widths for `preview`) comes from tables
  made on Windows and checked against Windows in CI.
- The window of `kompou-gui` shows the same page in WKWebView on macOS and in WebKitGTK on Linux instead of
  WebView2. On macOS the file dialog, Finder and the theme come from AppKit; on Linux the file dialog is GTK's (the
  desktop portal's where there is one), the file manager is asked over D-Bus, and the theme follows the portal's
  color scheme, else the GTK theme.
- The few source files that are mostly Windows glue (the process launcher, the esbuild search, ICE validation and
  the GUI's native layer) are replaced by versions for macOS and Linux.

[porting/README.md](../porting/README.md) (in Japanese) describes the layer, its tests and every difference in
detail.

## Building from source

Requirements: CMake 3.25 or later, a C++20 compiler (Xcode's clang on macOS, gcc or clang on Linux),
[rustup](https://rustup.rs) (the Rust version is pinned by `porting/common/rust/rust-toolchain.toml`) and Node.js
for the tests of `.ts` definitions (`npm ci`). On Linux, `kompou-gui` also needs the development files of GTK 3 and
WebKitGTK 4.1 (Debian and Ubuntu: `libgtk-3-dev libwebkit2gtk-4.1-dev`; Fedora: `gtk3-devel webkit2gtk4.1-devel`);
without them, configure with `-DKOMPOU_BUILD_GUI=OFF` to build `kompou` alone.

```console
$ npm ci
$ cmake --preset macos-rust -S porting/macos/rust      # Linux: --preset linux-rust -S porting/linux/rust
$ cmake --build build/macos-rust --parallel 8            # a job per CPU; without a number, make has no limit
$ ctest --test-dir build/macos-rust --output-on-failure
```

`sh porting/build.sh [preset] [--package --incomplete]` runs these steps in one go (and `npm ci` when needed);
`--help` lists its options. `macos-universal` builds for both Apple silicon and Intel.

Configure with `-DKOMPOU_CAHOST_X64=<dll>` (and `_X86`, `_ARM64`) to embed custom action hosts built on Windows.
Without them, Kompou cannot build packages with script custom actions or native actions (`KOMPOU1300`).

The release packages are made by
[porting/common/tools/package.mjs](../porting/common/tools/package.mjs) and
[.github/workflows/release-macos.yml](../.github/workflows/release-macos.yml) and
[release-linux.yml](../.github/workflows/release-linux.yml) ([build.md](build.md#macos-and-linux)).
