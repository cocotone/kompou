# Moving an existing product to Kompou

This guide is for a product that already ships as an `.msi` built with another tool (WiX, InstallShield,
Advanced Installer, a script around `msidb.exe`, …). It explains how to turn the last released package
into a Kompou definition without breaking upgrades for the people who have it installed.

Upgrades from one release of a Kompou product to the next are a different subject:
[majorUpgrade](definition.md#majorupgrade--upgrade-table) for `.msi`, [macos-upgrades.md](macos-upgrades.md) for `.pkg`.

In short:

1. `kompou import` the released package. You get `installer.ts` plus the files it installs.
2. Build the definition again and compare it with the original (`kompou diff`) until only the known
   differences are left.
3. Point the files at your build output and release the next version as a major upgrade, checked with
   `kompou build --baseline`.
4. Over time, replace the rows kept in `tables` with declarations.

![Moving a released product to Kompou: import, rebuild and diff, then the next release](images/migration.svg)

## What has to stay the same

Windows Installer recognizes your product and its parts by identifiers, not by names. A new package
upgrades the installed one only if these match:

| Identifier | Where | Why it must not change |
| ---------- | ----- | ---------------------- |
| UpgradeCode | `product.upgradeCode` | Identifies the product line. The new package finds the installed version through it (Upgrade table, FindRelatedProducts) and removes it. A different UpgradeCode installs a second product next to the first. |
| Scope | `product.scope` | A per-machine package does not see a per-user installation, and the other way round. Keep the scope of the released package (ALLUSERS / MSIINSTALLPERUSER). |
| Component GUIDs | `components.X.guid` | Windows Installer counts installed components by GUID. Each GUID must keep describing the same resource (folder + file name, or registry value) for as long as any version that uses it is installed (the component rules). |
| ProductCode | `product.productCode` | Identifies one installed version. A major upgrade needs a new one; see [The next release](#3-the-next-release). |

`kompou import` writes all of them into the definition as they were: `upgradeCode`, `productCode`, the
`scope`, and an explicit `guid` on every component. It also keeps every table key (component, file,
registry and shortcut ids), so a rebuilt package has the same rows as the original.

## 1. Import the released package

Use the package you released last, the one installed on your users' computers:

```console
> kompou import "Example App 2.3.0.msi" -o installer/installer.ts
imported Example App 2.3.0.msi -> installer/installer.ts
  12 directories, 3 features, 148 components, 162 files
  sequences: 9 actions at their original numbers
  tables, rows kept as they are: Binary (2), CustomAction (6), Dialog (14), Control (171), ...
not carried over exactly (also listed at the top of the definition):
  - the Upgrade table is kept as rows in `tables` (majorUpgrade: false); ...
next: compare a rebuild with the original:
  kompou build "installer/installer.ts" -o rebuilt.msi
  kompou diff "Example App 2.3.0.msi" rebuilt.msi
```

The folder of `installer.ts` gets:

| Folder | Contents |
| ------ | -------- |
| `files/<Directory>/` | every installed file, extracted from the package's cabinets (embedded or next to the package) or copied from its uncompressed source folders |
| `binary/`, `icons/` | the rows of the Binary and Icon tables (custom action DLLs, dialog bitmaps, shortcut icons) |
| `streams/` | binary cells of other tables |

What becomes a declaration:

| Package | Definition |
| ------- | ---------- |
| ProductName, Manufacturer, ProductVersion, UpgradeCode, ProductCode, ProductLanguage, ALLUSERS / MSIINSTALLPERUSER, Summary Information | `product` |
| ARP\* properties | `arp` |
| Upgrade rows written by Kompou (`KOMPOU_UPGRADE_DETECTED`) | `majorUpgrade`; other Upgrade rows stay rows (see below) |
| Media, cabinets | `media` (layout, cabinet name, compression, how files were split) |
| Directory | `directories` (short names only where Kompou would make different ones) |
| Feature, Condition | `features` with `conditions` |
| Component, FeatureComponents, File | `components` with `guid`, `file` / `files` |
| Registry, RemoveRegistry, Shortcut, RemoveFile, CreateFolder, Environment, ServiceInstall + ServiceControl + MsiServiceConfig | the component's `registry`, `removeRegistry`, `shortcuts`, `removeFiles`, `createFolders`, `environment`, `services` |
| Property, SecureCustomProperties, MsiHiddenProperties | `properties`, `secureProperties`, `hiddenProperties` |
| LaunchCondition, Icon, Binary | `launchConditions`, `icons`, `binaries` |
| actions in the sequence tables that are not standard actions Kompou schedules | `sequences`, at their original sequence numbers |
| everything else (custom actions, dialogs, searches, COM, .ini files, permissions, tables of other tools, …) | `tables`, row by row, as they were |

A row that the declaration cannot express exactly also stays in `tables` (for example a registry
key without a value, a shortcut with a hot key, or a service with a load order group). The
comment at the top of `installer.ts` lists what is not carried over exactly.

If the package has no files of its own (a cached copy from `C:\Windows\Installer`, or external
cabinets that are not next to it), `kompou import` warns (`KOMPOU8003`) and still writes the
definition: the `source` of each file is where the file should be.

## 2. Compare a rebuild with the original

```console
> kompou build installer/installer.ts -o rebuilt.msi
> kompou diff "Example App 2.3.0.msi" rebuilt.msi --no-upgrade-check
```

`kompou diff` lists every row that differs. For a package built by Kompou the answer is
`no differences` (the tests check this for every sample). For a package from another tool, these
differences are expected and harmless:

| Difference | Why |
| ---------- | --- |
| Summary Information AppName, PageCount, LastAuthor, Subject | Kompou writes its own name, schema 500 (Windows Installer 5.0), and the product name and manufacturer |
| `DefaultDir` of standard folders (ProgramFilesFolder, SystemFolder, …) | Windows Installer replaces these names at install time; Kompou writes its own placeholders |
| CreateFolders, RemoveFolders, ValidateProductID in the sequences | Kompou always schedules them; they do nothing when there is nothing to do |
| a Media row with `LastSequence 0` | a package without files still gets one Media row |
| a standard action at another sequence number | listed in the notes; Kompou uses the numbers of the Windows Installer documentation |

Anything else is listed in the notes of the import, with the reason. Check those rows before you go
on.

## 3. The next release

Make the definition yours, then release the next version as a major upgrade:

1. **Files.** Point `source` at your build output instead of `files/…`, file by file, or with
   [`importDirectory`](definition.md#importdirectory) for whole folders. Keep the component ids
   and `guid`s of files you already install. Components that `importDirectory` creates get derived
   GUIDs; that is fine for files that are new or that move, see the next point.
2. **ProductCode and version.** Raise `product.version` and remove `productCode`, so that Kompou
   derives a new ProductCode for the new version. Keep `upgradeCode` and `scope`.
3. **Major upgrade.** If the released package came from another tool, its Upgrade rows were kept
   in `tables`, with `majorUpgrade: false` and FindRelatedProducts / RemoveExistingProducts in
   `sequences`. Replace them with Kompou's major upgrade: remove the `Upgrade` rows from `tables`,
   the FindRelatedProducts, MigrateFeatureStates and RemoveExistingProducts entries from
   `sequences`, and `majorUpgrade: false`. Kompou finds the installed version by its UpgradeCode, no
   matter which property the old package used. Conditions and custom actions that test the old
   property (`WIX_UPGRADE_DETECTED`, for example) must test `KOMPOU_UPGRADE_DETECTED` instead; remove
   the old property from `secureProperties`.
4. **Check the upgrade** against the released package on every build:

   ```console
   > kompou build installer/installer.ts -o out/ExampleApp-2.4.0.msi --baseline "Example App 2.3.0.msi"
   ```

   `--baseline` runs the checks of [`kompou diff`](cli.md#diff): same UpgradeCode, a higher version,
   a new ProductCode, and the component rules (`KOMPOU6010` is an error: a GUID now describes another
   resource). Then install 2.3.0, install the new package over it, and check Programs and Features.

### Component GUIDs after the move

Kompou removes the installed version before it installs the new one (`majorUpgrade.schedule`
`afterInstallValidate`, the default). Then the old components are gone before the new ones arrive,
and a component whose GUID changed (`KOMPOU6011`, a warning) does no harm. Keep the GUIDs anyway
when:

- the major upgrade runs late (`schedule: "afterInstallExecute"` or `"afterInstallFinalize"`): the
  old and new components overlap, and a changed GUID can remove a file the new version installed;
- a component is shared with another product (`sharedDllRefCount`, a shared DLL or a font): every
  product that installs it must use the same GUID ([shared components](definition.md#shared-components));
- you ship patches or minor updates of the imported version.

Never give an existing GUID to a different resource (another folder, file name or registry value):
that is `KOMPOU6010`, and both versions then disagree about what the component is.

## 4. Replace rows with declarations

The rows in `tables` work as they are, but declarations are shorter, checked, and kept right by
Kompou (sequences, short names, `SecureCustomProperties`). Replace them one group at a time, and
after each step compare with the original again (`kompou diff`) to see that only what you meant
changed:

| Rows in `tables` | Declaration |
| ---------------- | ----------- |
| AppSearch, RegLocator, DrLocator, Signature | [`searches`](definition.md#searches--appsearch-reglocator-drlocator-signature) |
| IniFile | [`iniFiles`](definition.md#inifiles) |
| Class, ProgId, Extension, Verb, MIME | [`extensions` and `classes`](definition.md#extensions-and-classes) |
| DuplicateFile, MoveFile | [`duplicateFiles` and `moveFiles`](definition.md#duplicatefiles-and-movefiles) |
| Font, TypeLib | [`font`, `typeLibs`](definition.md#fonts-and-type-libraries) |
| MsiLockPermissionsEx, LockPermissions | [`permissions`](definition.md#permissions) |
| Dialog, Control, ControlEvent, … | [`ui`](ui.md): one of Kompou's dialog sets, with `ui.pages` for pages of your own |
| CustomAction rows that run `netsh`, `schtasks`, `taskkill`, or edit XML / JSON files; tables of tool extensions for firewall rules, XML edits or scheduled tasks | [`firewall`, `configEdits`, `scheduledTasks`, `closeApplications`](definition.md#firewall-configedits-and-scheduledtasks) |
| other CustomAction rows | keep them (DLL and EXE custom actions run as they did, with their Binary rows), or rewrite them as [script custom actions](custom-actions.md) |

Packages built by Kompou carry their script custom actions as rows too (the scripts are bundled in
`binary/KompouJs.*`); declare them in `customActions` with their sources again.

The experimental [import of a `.pkg`](macos.md#enabling-the-import), which the released kompou does not have, reads one of another tool
with the files that it installs and the identifiers of its packages. Its scripts are kept in a folder but not carried over:
[macos.md](macos.md#importing-a-pkg-of-another-tool) says what to look at. So does the import of a `.deb` or `.rpm`, which is part of the
experimental [Linux targets](linux.md#enabling-the-linux-targets): [linux.md](linux.md#importing-a-package-of-another-tool).

## What does not move

- Embedded transforms, nested installations and other storages (the import notes them).
- The digital signature: sign the new package (`kompou build --signing`, [signing.md](signing.md)).
  The records of signed external cabinets (`MsiDigitalSignature`) are left out for the same reason.
- Things Kompou does not build at all: bundles (bootstrappers), patches, merge modules as separate
  files, embedded UI handlers ([what to do instead](cookbook.md#what-kompou-does-not-build)). A merge
  module that was merged into the package comes through as its rows.
- Some packages break rules that Kompou enforces, for example a 32-bit package that installs into
  `System64Folder` (`KOMPOU1016`). Their definition does not build until that part is changed.
