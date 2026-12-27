# Tart E2E test

Installs a macOS package in a disposable macOS VM, checks that every file of it arrived, uninstalls it,
and lists what it left behind. The VM is a clean macOS, deleted at the end, so the test shows what the package
does on a fresh Mac. Nothing is installed on your own Mac. It is for a `.pkg` and a `.dmg` what
[sandbox-e2e](../sandbox-e2e/README.md) is for an `.msi`.

```
Kompou Tart E2E
[1/5] Checking this Mac ............ ok (macOS 27.3.1, Tart 2.43.0)
[2/5] Preparing the package ........ ok (app.pkg, Uninstall app.pkg)
[3/5] Starting the VM .............. ok (macOS 26.6.2, 17 s)
[4/5] Testing the package
      read the package ............. ok (no signature)
      install ...................... ok (3 s)
      check ........................ ok (2 files, 1 receipts)
      uninstall .................... ok (1 s)
      leftovers .................... ok (none)
[5/5] Deleting the VM .............. ok

PASSED   Results: /Users/me/Library/Logs/kompou-e2e/20261225-101500
```

- [Requirements](#requirements)
- [Use](#use)
- [What is checked](#what-is-checked)
  - [Upgrades](#upgrades)
  - [By hand](#by-hand)
  - [Folders and files of macOS](#folders-and-files-of-macos)
  - [Not checked](#not-checked)
- [Results](#results)
- [How it works](#how-it-works)

## Requirements

- A Mac with Apple silicon.
- [Tart](https://tart.run), which runs macOS VMs.
- A VM image, once: `tart pull ghcr.io/cirruslabs/macos-tahoe-base:latest` (macOS 26). It is a download of many GB and
  takes some 35 GB of the disk. The test never starts this download on its own.
- Not more than one other macOS VM running: macOS runs two at a time.

Another image works too when it has SSH turned on and a user with `sudo` (`--image`, and `KOMPOU_TART_USER` and
`KOMPOU_TART_PASSWORD` when they are not `admin` and `admin`).

## Use

```console
$ kompou build examples/desktop-app/installer.ts --target pkg -o out/app.pkg
$ extras/tart-e2e/tart-e2e.sh out/app.pkg
$ extras/tart-e2e/tart-e2e.sh --previous app-1.0.pkg out/app.pkg      # as an upgrade from 1.0
$ extras/tart-e2e/tart-e2e.sh --hand out/app.pkg                      # by hand, with the mouse
```

| Option | Meaning |
| ------ | ------- |
| `<package.pkg \| image.dmg>` | the package, or a disk image with one package and its uninstaller |
| `--previous <file>` | a `.pkg` or `.dmg` of an earlier version: installed first, and the package over it ([Upgrades](#upgrades)) |
| `--home` | install into the home folder instead of for the whole computer, for a package that can do both (`product.scope` `"perUserOrMachine"`) |
| `--hand` | install and uninstall by hand, in the window of the VM ([By hand](#by-hand)). Not together with `--home` |
| `--quarantine` | with `--hand`: mark the files as downloaded, so that Gatekeeper checks them ([Gatekeeper](#gatekeeper)) |
| `--uninstaller <pkg>` | the package that uninstalls it. Default: `Uninstall <name>.pkg` next to the `.pkg` or in the `.dmg`, as `kompou build` writes it. Without one, the test ends after the check of the installation |
| `--image <name>` | the VM image, also `KOMPOU_TART_IMAGE` |
| `--out <folder>` | where the results go. Default: a new folder in `~/Library/Logs/kompou-e2e` |
| `--window` | show the screen of the VM |
| `--keep` | leave the VM running at the end, to look into it. The test prints how to connect to it and how to delete it |

Exit code: `0` passed, `1` a check failed, `2` a problem of the Mac, of the input or of the VM, or a
previous version that cannot be installed; the message says which.
Ctrl+C stops the test and deletes the VM.

## What is checked

- **install**: `installer` installs the package with its default choices: for the whole computer, or in the home folder
  when the package is for one user only (`product.scope` `"perUser"`) or with `--home`.
- **check**: every file and symbolic link of the packages that have a receipt now is in its place, with the content or
  the target that it has in the package. A `postinstall` that changes or deletes an installed file fails this check.
- **uninstall**: the uninstaller succeeds; these files, the receipts, and the jobs of launchd whose `.plist` the package
  installed are gone.
- **leftovers**: what else is new since before the installation in `/Applications`, `/Library`, `/usr/local`, `/opt`,
  `/private/etc`, `/Users/Shared` and the folders of the home folder that packages use. This is a warning and does not
  fail the test. Only the topmost new folder is shown.

### Upgrades

With `--previous`, the test installs the earlier version, with its default choices, and then the package over it. In addition
to the above:

- the installer accepts the package: it refuses one that is older than the previous version, which fails the test;
- the receipts of the package have its version;
- the files, the receipts and the running jobs of launchd that only the previous version had are gone;
- the uninstaller of the package removes what is left of both versions.

A failure such as this one means that the new release does not say what became of a feature: add it to
[`previousFeatures`](../../docs/macos.md#renamed-and-removed-features). `kompou build` cannot know the earlier release, so it does not
warn about it.

```
      check ........................ failed (4 problems, 4 files)
          of the previous version, file: /Library/Application Support/App/legacy.txt
          of the previous version, file: /Library/LaunchDaemons/com.example.app.legacy.plist
          of the previous version, receipt: com.example.app.legacy
          of the previous version, job of launchd: system/com.example.app.legacy
```

Both versions must install for the computer, or both for one user. A package with `"perUserOrMachine"` has two
installations that are upgraded on their own: test it twice, with and without `--home`.

### By hand

With `--hand`, the test puts the package and its uninstaller into the folder Downloads of the VM, as after a download, and
shows the folder in the window of the VM. The rest is yours, with the mouse:

1. Double-click the package, or the `.dmg` and the package in it, go through Installer and close it. The test then checks what is
   installed.
2. Try the program, for as long as you like.
3. Double-click the uninstaller, go through it and close it. The test checks what is left and deletes the VM.

```
      When Installer asks: user admin, password admin
      read the package ............. ok (no signature)
      install ...................... in the VM, open app.pkg in Downloads and install it
                                     ok (16 s)
      check ........................ ok (2 files, 1 receipts)
      uninstall .................... in the VM, open Uninstall app.pkg in Downloads
                                     ok (7 s)
```

- With `--previous`, Downloads has the earlier version first, and the package in its place once that is installed.
- The test goes on when Installer has shown its last page and is closed. Closed before that, you can open the package again.
- Only the features that you select are checked.
- For a package with `"perUserOrMachine"`, Installer asks where to install. Choose the same place each time: the test
  follows the first choice, and an upgrade in the other place fails the check.
- Gatekeeper does not check the files, unless `--quarantine` is given.
- The user must be logged in at the screen of the VM, as in the default image.

#### Gatekeeper

`--hand --quarantine` shows what somebody sees who downloaded the files with a browser. The test turns on Gatekeeper in the VM (it is
off in the default image), with the setting of a new Mac, "App Store & Known Developers", and gives the files the mark of a download
(`com.apple.quarantine`). In an image of your own, this needs System Integrity Protection turned off, or Gatekeeper already set as on a
new Mac; otherwise the test ends with exit code 2.

- A package that is signed and notarized ([signing.md](../../docs/signing.md)) opens as usual.
- For any other, macOS says that it was not opened. The test waits: allow it in System Settings, Privacy & Security, "Open
  Anyway", as a user would have to, or stop the test with Ctrl+C.

Gatekeeper can ask Apple's servers about a package, so the VM needs its network access.

### Folders and files of macOS

Kompou's uninstaller keeps the folders of macOS itself, even empty ones ([macos.md](../../docs/macos.md#uninstalling)).
On a fresh Mac some of them do not exist before the installation, so a package for audio plug-ins leaves
`/Library/Audio/Plug-Ins/VST3`, for example. macOS also writes files in the background: add a regular expression to
[guest/noise.txt](guest/noise.txt) for a leftover that is clearly not the package's.

### Not checked

- Choices other than the default ones, and the pages of the installer: go through them yourself with `--hand`.
- Whether a job of launchd runs after the installation.
- Gatekeeper: try it with `--hand --quarantine`.
- The signature. It is shown, but a package without one passes; macOS refuses to open such a package when it was downloaded
  ([signing.md](../../docs/signing.md)).

The VM has network access, and the package runs its scripts as root in it.

## Results

| File | |
| ---- | - |
| `installed.txt` | the receipts, and the mode, the owner and the path of every installed file |
| `problems.txt`, `remaining.txt` | what failed in the check, and what was still there after the uninstallation. Only when there is something |
| `leftovers.txt` | all the leftovers. Only when there are any |
| `install.txt`, `install-previous.txt`, `uninstall.txt` | what `installer` printed. Not with `--hand` |
| `install.log` | `/var/log/install.log` of the VM, with the output of the package's scripts |

## How it works

`tart-e2e.sh`

1. clones the image and starts the clone, with a window only for `--hand` and `--window`;
2. copies the package and [guest/](guest/) into it over SSH, and runs `guest/guest.sh` there;
3. copies the results back, and deletes the clone.

The image itself stays as it is.
