# Uninstalling on Windows, macOS and Linux

Which package formats the system itself can uninstall, and what stays afterwards. Kompou builds `.msi`,
`.pkg` and `.dmg` ([macos.md](macos.md)), and as an experiment `.deb` and `.rpm` ([linux.md](linux.md)); the other formats are here for comparison.

Windows Installer, MSIX and the package managers of Linux remove what they installed. macOS has no such
step for a `.pkg` or a `.dmg`: a product that needs an uninstaller ships its own. Kompou writes one with every
`.pkg` and `.dmg` ([macos.md](macos.md#uninstalling)).
An upgrade of a `.pkg` removes with the same script what the new release does not have ([macos-upgrades.md](macos-upgrades.md)).

## By format

| System | Format | Uninstalled by | How |
| ------ | ------ | -------------- | --- |
| Windows | `.msi` | Windows Installer | Settings, `msiexec /x` |
| Windows | `.msix` | Windows | Settings, `Remove-AppxPackage` |
| Windows | setup `.exe` (Inno Setup, NSIS, ...) | the product's own uninstaller | Settings lists it and starts the command in the `Uninstall` registry key [1] |
| macOS | `.pkg` | **nothing** | an uninstaller of the product, such as the one Kompou writes; `pkgutil --forget` deletes the receipt only [2] |
| macOS | `.dmg` with an `.app` to drag | **nothing** | the user moves the app to the Trash [3] |
| macOS | `.dmg` with a `.pkg` (`--target dmg`) | **nothing** | as for the `.pkg` |
| Linux | `.deb` | dpkg, apt | `apt remove`, `apt purge` |
| Linux | `.rpm` | rpm, dnf | `dnf remove`, `rpm -e` |
| Linux | Flatpak | flatpak | `flatpak uninstall` |
| Linux | Snap | snapd | `snap remove` |
| Linux | AppImage, `.tar.gz` | **nothing** | the user deletes the files |

## What stays

| Format | Stays after uninstalling |
| ------ | ------------------------ |
| `.msi` | files and registry values the program wrote itself, `permanent` components, what a custom action changed without an action that undoes it |
| `.msix` | files the user created, and folders and registry keys that the app excludes from virtualization. Other writes to AppData and the registry are kept per app and removed with it [4] |
| `.pkg` | everything, unless the product has an uninstaller |
| `.app` from a `.dmg` | login items, extensions and data the app stored elsewhere [3], such as settings in `~/Library` |
| `.deb` | with `remove`, the configuration files (conffiles); `purge` removes them too [5]. Files in home folders stay |
| `.rpm` | configuration files (`%config`) that were changed, renamed to `.rpmsave` [6]. Files in home folders stay |
| Flatpak | the data in `~/.var/app/<app id>`, unless `--delete-data` is given [7] |
| Snap | a snapshot of the data, unless `--purge` is given [8] |

In every format with scripts (custom actions in an `.msi`, maintainer scripts in a `.deb`, scriptlets in
an `.rpm`), the package has to undo what its scripts did.

## In a Kompou definition

Windows Installer uninstalls an `.msi`, dpkg a `.deb` and rpm an `.rpm`; for a `.pkg`, Kompou writes the uninstaller.

- `.msi`: standard declarations (`files`, `registry`, `services`, `shortcuts`, ...) are removed without
  further work. `removeFiles` deletes what the program wrote, and `permanent` keeps a component
  ([definition.md](definition.md)). `kompou inspect` lists what stays ([cli.md](cli.md)), and the
  [Windows Sandbox test](../extras/sandbox-e2e/README.md) finds leftovers of a real uninstall.
- `.pkg`: ship the uninstaller that `kompou build --target pkg` writes next to it. It removes what the package
  installed; `macos.pkg.uninstaller.script` undoes the rest ([macos.md](macos.md#uninstalling)). It is not in Settings,
  and there is no rollback.
- `.dmg`: the same; `kompou build --target dmg` writes the uninstaller into the disk image, next to the package.
- `.deb`, `.rpm`: the system removes the files, and the package stops its services. `linux.postremove` undoes what the scripts and the program did
  ([linux.md](linux.md#upgrades-and-removal)).

## Sources

Collected on 2026-12-17.

1. Microsoft: [Uninstall registry key](https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key)
2. Apple: the manual page `pkgutil(1)`, "Discard all receipt data about package-id, but do not touch the
   installed files"
3. Apple: [Delete or uninstall apps on Mac](https://support.apple.com/en-us/102610)
4. Microsoft: [MSIX containerization overview](https://learn.microsoft.com/en-us/windows/msix/msix-containerization-overview)
5. Debian: [dpkg(1)](https://manpages.debian.org/trixie/dpkg/dpkg.1.en.html),
   [Debian Policy, chapter 6](https://www.debian.org/doc/debian-policy/ch-maintainerscripts.html)
6. Maximum RPM: [Erasing a package and config files](https://sunsite.icm.edu.pl/Linux/rpm/max-rpm/s1-rpm-erase-and-config-files.html)
7. Flatpak: [flatpak-uninstall(1)](https://man7.org/linux/man-pages/man1/flatpak-uninstall.1.html)
8. Snapcraft: [Create data snapshots](https://snapcraft.io/docs/how-to-guides/manage-snaps/create-data-snapshots/)
