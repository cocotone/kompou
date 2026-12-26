# Upgrades of a .pkg

What happens when a `.pkg` of Kompou is installed over another release of the product, how it is implemented, and how it compares
with an `.msi` and a `.deb`. The keys of the definition are in [macos.md](macos.md#renamed-and-removed-features).

macOS has no upgrade of a product, only of a package: a newer package replaces the files of the package with the same id. A
product of several features is several packages. When a release drops, renames or splits a feature, or the user does not want
one any more, macOS leaves the old package where it is. Kompou puts the missing steps into the `.pkg` itself: it finds out what is
installed, selects the same features, and removes what does not belong to the release any more.

This is a migration of the installation, that is of files, folders, jobs of launchd and receipts. It is not one of data:
settings, presets and databases of the user stay as they are, and converting them is the work of the program or of `postinstall`.
([migration.md](migration.md) is about something else: moving a product from another tool to Kompou.)

- [What an upgrade does](#what-an-upgrade-does)
- [The steps](#the-steps)
- [Selecting the features](#selecting-the-features)
- [Removing files](#removing-files)
- [When something fails](#when-something-fails)
- [Compared with .msi and .deb](#compared-with-msi-and-deb)
- [Limits](#limits)
- [Where it is in the code, and how it is tested](#where-it-is-in-the-code-and-how-it-is-tested)
- [Sources](#sources)

## What an upgrade does

![An upgrade of a .pkg: the features and files of 1.0 become those of 1.1](images/macos-upgrade.svg)

A feature with the same id needs nothing in the definition. For the others, the release says what became of them:

```ts
macos: {
  pkg: {
    identifier: "com.example.kompou.previous",
    previousFeatures: {
      Presets: ["Sounds"],              // renamed
      Formats: ["FormatA", "FormatB"],  // split into two
      Legacy: [],                       // removed
    },
  },
},
```

Kompou cannot find this out by itself: the build does not see the earlier releases, and a new id can be a new feature as well as a
renamed one. For a product whose earlier releases are packages of another tool, `packageIdentifiers`
([macos.md](macos.md#packages-of-another-tool)) says which package each feature had.

## The steps

![The steps of an upgrade, in order, and who carries out each one](images/macos-upgrade-steps.svg)

The `.pkg` has a package for each step ([Inside a .pkg](macos.md#inside-a-pkg)). Those that remove something have a script and no
files, so macOS keeps no receipt of them. A package whose choice is not selected does not run.

The two removals are on different sides of the files for a reason:

- **A cleared feature goes first.** It can share a file with a feature that stays. Which features stay is known only when the user has
  chosen, and the script does not get to know it. Before the files, it need not: what a selected feature has is installed after it.
- **A feature of an earlier release goes last.** Its files can be in another feature now. When the new files are there already, the
  script can look at them and keep them, and a file that only moved is never missing.

## Selecting the features

![How the features are selected in an upgrade, and which packages are installed then](images/macos-upgrade-choices.svg)

The choices of Installer can have JavaScript expressions. Kompou writes them into the Distribution, with the ids of the features and
of their predecessors:

```xml
<choice id="com.example.kompou.previous.main" ... start_selected="startSelected(true)">
<choice id="com.example.kompou.previous.leftout$1" ... selected="leftOut('com.example.kompou.previous.main', [...])">
<choice id="com.example.kompou.previous.previous$2" ... selected="allSelected(['com.example.kompou.previous.sounds$files'])">
```

- `startSelected()` sets the check boxes when Installer opens. The argument is what the definition says, for a first installation.
- `selectedWith()` selects the files of a feature that has other features below it together with any of those.
- `leftOut()` and `allSelected()` are on hidden choices and are evaluated again when the user changes a check box. `leftOut()` also
  removes a feature of an earlier release when one of the features that it became is cleared; its package is
  `<Old>-leftout.pkg` then.
- Installer tells a script about receipts only for packages that the `.pkg` has, and only for the computer. For the home folder, and
  for the packages of earlier releases, the functions look for the files of the receipts.

The check for an older package, `isNotOlder()`, runs before all this
([An older package over a newer one](macos.md#an-older-package-over-a-newer-one)).

## Removing files

![How the script decides what to delete, its steps, and where it stops](images/macos-removal-script.svg)

The script takes the list from the receipts on the Mac, not from the build. So it works for
any earlier release, also one that another tool built with the same package ids, and for files that an earlier upgrade left behind.

![One script in three places: the uninstaller, cleared features, features of earlier releases](images/macos-removal-modes.svg)

It is the script of the [uninstaller](macos.md#uninstalling). An upgrade that removes a feature is an uninstallation of a part of
the product, so the same rules apply to both: what another package has stays, a folder goes only when it is empty, and a receipt
goes last. As root, it does not follow a link that a user can have made ([macos.md](macos.md#uninstalling)): a file behind one stays,
and the log says so.

![Why the script compares files by inode: two names can be one file](images/macos-same-file.svg)

The names are not enough to say what this release has installed. The receipts do not help either: while the scripts run, macOS has not
written those of the new release yet. The script has the list of its paths in it and compares the inodes of both lists.

In `/var/log/install.log`, an upgrade from 1.0 to 1.1 then says, for example:

```text
./preinstall: upgrade: removed com.example.synth.extras
./postinstall: upgrade: removed com.example.synth.legacy
```

## When something fails

![What is on the computer when an upgrade fails, with .msi, .pkg and .deb](images/upgrade-failures.svg)

A removal that fails is no reason to leave the user without the new release: the script writes the error into the log and ends with
0. The receipt of the old feature stays, so the next upgrade, or the same package once more, tries again.

macOS does not roll back an installation. On macOS 26.6 (command `installer`):

- `preinstall` fails: the files, the features and the receipts of the old release are all there;
- `postinstall` fails: the new files are installed and the old features are removed, but the receipts still name the old release.
  Installing the same package again completes the upgrade.

So check in `preinstall` whatever can be a reason not to install, and let `postinstall` fail only when the product cannot work.

## Compared with .msi and .deb

![The same upgrade in three formats](images/upgrade-formats.svg)

Windows Installer and dpkg know the product that is installed and do these steps for every package. Kompou writes the
tables for Windows Installer; how its `.deb` upgrades is in [linux.md](linux.md#upgrades-and-removal).

| | `.msi` of Kompou | `.pkg`, macOS alone | `.pkg` of Kompou | `.deb` |
| - | - | - | - | - |
| Who does the work | Windows Installer | macOS | macOS and scripts in the package | dpkg |
| Finds the old release by | UpgradeCode [1] | the package id | the package ids, also of earlier features | the package name |
| Files that the new release does not have | go with the old product, which is removed first [2] | deleted in a package with the same id; other packages stay | deleted | deleted after the new files are unpacked [5] |
| The features that the user chose | kept for features with the same id [3] | up to the author of the package | kept, also for renamed and split features | no features: every installed package is upgraded |
| A part is renamed or split | a new feature | the old package stays | `previousFeatures` | `Replaces` and `Breaks`, for a new name also a transitional package [6] [7] |
| The user drops a part | it goes with the old product | it stays | it is removed | `apt remove` of that package |
| Files that two parts have | components are counted by GUID | not known | a file that another receipt has stays | an error, unless one `Replaces` the other [6] |
| Services, jobs | stopped and deleted with the old product (`services`) | scripts | jobs of removed `.plist` files are stopped; `postinstall` restarts the others | maintainer scripts |
| Configuration files that the user changed | removed with the old product, unless the component is `permanent` | replaced | replaced: keep settings outside the package | kept; when the new package has another version of the file, dpkg asks (conffiles) [8] [9] |
| An older package | refused | installed | refused | dpkg warns and installs it, `apt` asks or needs `--allow-downgrades` [9] [10] |
| A failure | rolled back; the old product comes back only with `schedule: "afterInstallInitialize"` [4] | not rolled back | not rolled back; run it again | backups are put back until the old files are deleted [5] |
| Converting data | custom actions, or the program | scripts, or the program | scripts, or the program | maintainer scripts, or the program |

What follows from this:

- **The `.pkg` can do one thing that the `.msi` cannot**: say what became of a feature. MigrateFeatureStates only
  knows features with the same id, so an `.msi` that renames one treats it as new. Keep the ids of features when you can.
- **The `.pkg` has no way back.** dpkg keeps backups of the old files until the new ones are unpacked, and Windows Installer can have
  the removal and the installation in one transaction (`schedule: "afterInstallInitialize"`). macOS has neither.
- **The logic is in each package, not in the system.** A fix in Kompou reaches a Mac with the next release of your product. And a
  package of another tool that replaces yours does none of this.
- An `.msi` of Kompou removes the whole old product first by default, which is simple and robust, and the reason why it needs no list
  like `previousFeatures` for the files. [majorUpgrade](definition.md#majorupgrade--upgrade-table) has the other orders.

## Limits

- `previousFeatures` is kept by hand. An entry that is missing leaves the files of that feature, and a build does not warn about it.
  [extras/tart-e2e](../extras/tart-e2e/README.md#upgrades) finds it: it installs an earlier `.pkg` and the new one over it in a VM.
  Compare the features with those of your last releases before you ship.
- A file that `postinstall` or the program wrote is in no receipt. An upgrade does not remove it; nor does the uninstaller without
  `uninstaller.script`.
- A Mac whose receipts were deleted looks like one without the product.
- The home folder and the computer are two installations. An upgrade changes the one at the destination,
  and stops only the jobs of launchd that were started from there.
- A job of launchd that both releases have goes on running with the old program until `postinstall` or the user restarts it
  ([Jobs of launchd](macos.md#jobs-of-launchd)).

## Where it is in the code, and how it is tested

| | |
| - | - |
| which packages and choices there are, and their order | [src/pkg/Lower.cpp](../src/pkg/Lower.cpp) |
| the JavaScript of the Distribution | [src/pkg/Distribution.cpp](../src/pkg/Distribution.cpp) |
| the shell script that removes packages | [src/pkg/Uninstaller.cpp](../src/pkg/Uninstaller.cpp) |
| the products with two releases | `either.ts`, `features.ts`, `jobs.ts`, `previous.ts`, `upgrade.ts` in [tests/macos/](../tests/macos/) |
| their upgrades on a Mac: for the computer and in the home folder, with and without choices, jobs, an older package | [tests/macos/ci/install-check.sh](../tests/macos/ci/install-check.sh) |
| the script without an installation, on macOS and Linux | [tests/macos/UninstallScript.cmake](../tests/macos/UninstallScript.cmake) |

To see the steps of your own package, expand it: `pkgutil --expand "Example Synth.pkg" x`, then look at `x/Distribution` and
`x/*/Scripts`.

## Sources

Collected on 2026-12-17. What macOS does was seen on macOS 26.6; Apple does not document all of it.

1. Microsoft: [Major Upgrades](https://learn.microsoft.com/en-us/windows/win32/msi/major-upgrades)
2. Microsoft: [RemoveExistingProducts Action](https://learn.microsoft.com/en-us/windows/win32/msi/removeexistingproducts-action)
3. Microsoft: [MigrateFeatureStates Action](https://learn.microsoft.com/en-us/windows/win32/msi/migratefeaturestates-action)
4. Microsoft: [Rollback Installation](https://learn.microsoft.com/en-us/windows/win32/msi/rollback-installation), and the
   [lifecycle tests](build.md#lifecycle-tests) of Kompou, which upgrades with both schedules
5. Debian Policy: [6.6, Details of unpack phase of installation or upgrade](https://www.debian.org/doc/debian-policy/ch-maintainerscripts.html)
6. Debian Policy: [7.6, Overwriting files and replacing packages](https://www.debian.org/doc/debian-policy/ch-relationships.html)
7. Debian Wiki: [RenamingPackages](https://wiki.debian.org/RenamingPackages)
8. Debian Policy: [10.7, Configuration files](https://www.debian.org/doc/debian-policy/ch-files.html)
9. Debian: [dpkg(1)](https://manpages.debian.org/trixie/dpkg/dpkg.1.en.html), `--force-downgrade` (on by default) and `--force-confold`
10. Debian: [apt-get(8)](https://manpages.debian.org/trixie/apt/apt-get.8.en.html), `--allow-downgrades`
