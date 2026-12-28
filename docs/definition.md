# Definition reference

Every key of a product definition: what it writes into the package, its default, and the rules behind it.
For a first package start with [getting-started.md](getting-started.md); for whole examples see
[samples/](samples/README.md) and the [cookbook](cookbook.md).

`installer.ts` (or `.js` / `.json`) exports one product definition:

```ts
import { defineProduct } from "kompou";
export default defineProduct({ product, arp, majorUpgrade, media, directories, features, components,
  properties, secureProperties, hiddenProperties, searches, launchConditions, icons, binaries, customActions,
  closeApplications, sequences, ui, signing, macos, tables });
```

- The product: [product](#product--property-table-summary-information), [arp](#arp--arp-properties),
  [majorUpgrade](#majorupgrade--upgrade-table), [media](#media--media-table)
- What it installs: [directories](#directories--directory-table), [features](#features--feature-table),
  [components](#components--component-featurecomponents-and-resource-tables)
- In a component: [shared components](#shared-components), [registry](#registry), [permissions](#permissions),
  [services](#services), [iniFiles](#inifiles), [extensions and classes](#extensions-and-classes),
  [duplicateFiles and moveFiles](#duplicatefiles-and-movefiles),
  [fonts and type libraries](#fonts-and-type-libraries),
  [firewall, configEdits and scheduledTasks](#firewall-configedits-and-scheduledtasks)
- Properties and conditions:
  [properties](#properties-secureproperties-hiddenproperties--property-table-securecustomproperties-msihiddenproperties),
  [searches](#searches--appsearch-reglocator-drlocator-signature),
  [launchConditions](#launchconditions--launchcondition-table)
- Actions: [customActions](#customactions--customaction-binary-sequence-tables),
  [closeApplications](#closeapplications--a-ca-host-action-before-installvalidate),
  [sequences](#sequences--sequence-tables)
- [icons and binaries](#icons-binaries--icon-binary-tables), [ui](#ui--dialog-control-controlevent--tables),
  [signing](#signing--which-files-are-signed),
  [macos](#macos--the-macos-installer-package-and-disk-image),
  [raw table rows](#tables--producttable-escape-hatch)
- [Helpers](#helpers): `target()`, `loc()`, `env()`, [importDirectory](#importdirectory),
  [importRegFile](#importregfile), …

![Which definition key writes which table](images/definition-to-tables.svg)

The definition is evaluated at build time in an embedded JavaScript engine (QuickJS) after esbuild
bundles it. Relative imports and npm packages are bundled. Node.js APIs (`fs`, `path`, `process`)
are **not** available. Use `env(name, fallback)` for build-time values and `importDirectory()` to
list files.

The authoritative types are in [types/msi.d.ts](../types/msi.d.ts). Unknown keys are errors
(`KOMPOU0102`), and the error suggests the closest valid key.

## product → Property table, Summary Information

| Key            | MSI                               | Default / notes                                                    |
| -------------- | --------------------------------- | ------------------------------------------------------------------ |
| `name`         | `ProductName`                     | required                                                           |
| `manufacturer` | `Manufacturer`                    | required                                                           |
| `version`      | `ProductVersion`                  | required; `major.minor.build` (≤255.≤255.≤65535). Windows Installer ignores a fourth field (`KOMPOU1003`) |
| `upgradeCode`  | `UpgradeCode`                     | required; one GUID per product line, forever                       |
| `productCode`  | `ProductCode`                     | derived (UUID v5 of upgradeCode + version + platform)              |
| `language`     | `ProductLanguage`                 | the LCID of the build's culture (1033 for en-US); without `--culture` it selects the culture, see [localization.md](localization.md) |
| `codepage`     | database code page                | the ANSI code page of the culture (1252 for en-US, 932 for ja-JP); text that does not fit is an error (`KOMPOU3001`) |
| `scope`        | `ALLUSERS`, `MSIINSTALLPERUSER`   | `"perMachine"` (ALLUSERS=1); `"perUser"` = ALLUSERS=2 + MSIINSTALLPERUSER=1; `"perUserOrMachine"` = dual-purpose (see below) |
| `platform`     | Summary `Template`                | `"x64"`; also `"x86"`, `"arm64"`                                   |
| `description`, `comments`, `keywords` | Summary Information | |

The PackageCode (Summary `Revision Number`) is a new random GUID on every build.

`scope` decides where the product goes and whether installing needs administrator rights:

![product.scope](images/scope.svg)

A `"perUserOrMachine"` package installs per-user unless the command line or the `scope` dialogs
set `MSIINSTALLPERUSER` to empty (`msiexec /i app.msi MSIINSTALLPERUSER=""`). Write directories
below `ProgramFiles64Folder` and registry keys under `HKMU`; Windows Installer redirects both.

## arp → ARP* properties

The entry of the product in Windows' list of installed apps:

| Key | Property | Notes |
| --- | -------- | ----- |
| `contact`, `helpTelephone`, `comments`, `readme` | `ARPCONTACT`, `ARPHELPTELEPHONE`, `ARPCOMMENTS`, `ARPREADME` | |
| `helpLink`, `aboutLink`, `updateLink` | `ARPHELPLINK`, `ARPURLINFOABOUT`, `ARPURLUPDATEINFO` | |
| `icon` | `ARPPRODUCTICON` | an id from `icons` |
| `noModify` | `ARPNOMODIFY` | default **true**, except with `ui.dialogs` `features`, `setupType` or `scope`, whose maintenance pages can change features |
| `noRepair`, `noRemove` | `ARPNOREPAIR`, `ARPNOREMOVE` | |

## majorUpgrade → Upgrade table

On by default. `false` disables it. Options:

| Key                        | Effect                                                                 |
| -------------------------- | ---------------------------------------------------------------------- |
| `downgradeErrorMessage`    | LaunchCondition message when a newer version is installed; default `"A newer version of [ProductName] is already installed."`. `""` leaves the check out |
| `allowDowngrades`          | remove a newer version instead of blocking                             |
| `allowSameVersionUpgrades` | treat the same version as an upgrade                                   |
| `migrateFeatures`          | keep the user's feature selection (default true)                       |
| `schedule`                 | where `RemoveExistingProducts` runs: `afterInstallValidate` (default), `afterInstallInitialize`, `afterInstallExecute`, `afterInstallFinalize` |

Detected products go into `KOMPOU_UPGRADE_DETECTED` / `KOMPOU_DOWNGRADE_DETECTED`.

For `--target pkg` and `dmg`, `downgradeErrorMessage` and `allowDowngrades` say what an older package does to a
newer release ([macos.md](macos.md#an-older-package-over-a-newer-one)); the other options have no effect there.
`majorUpgrade` has no effect on a `.deb` or `.rpm` ([linux.md](linux.md#upgrades-and-removal)).
[macos-upgrades.md](macos-upgrades.md) compares the upgrades of both formats.

![Identity and upgrades](images/upgrades.svg)

## media → Media table

Where the package keeps the files it installs:

```ts
media: { layout: "external", cabinet: "app.cab", compression: "lzx", maxCabinetSize: 512 }
```

| `layout` | Files | Ship |
| -------- | ----- | ---- |
| `"embedded"` (default) | cabinets inside the `.msi` (`_Streams`, `Media.Cabinet` = `#name`) | the `.msi` alone; at most 2 GB in all (`KOMPOU4006`) |
| `"external"` | cabinet files next to the `.msi` (`Media.Cabinet` = `name`) | the folder: the `.msi` and its cabinets. For packages over 2 GB |
| `"uncompressed"` | loose files in a folder tree next to the `.msi` (Word Count bit 1 clear), named after the source part of each `Directory.DefaultDir`: `PFiles64\My App\app.exe` | the folder. Like an administrative install image |

- `cabinet`: 8.3 name, default `product.cab`. With several cabinets they are numbered
  (`product1.cab`, `product2.cab`, … `produc12.cab`).
- `compression`: `"mszip"` (default), `"lzx"` (smaller, slower; only when building on Windows,
  `KOMPOU4004` elsewhere), `"none"`.
- `maxCabinetSize`: a new cabinet starts before the file data of one cabinet would exceed this
  many MB (uncompressed sizes; 1–2047). A larger file gets a cabinet of its own. The split depends
  only on the files, not on the machine.
  - Embedded cabinets default to 16, because Kompou builds the cabinets in parallel, one per
    thread. On Windows, cabinet.dll compresses MSZIP at about 2 MB/s: 10,000 files (250 MB) take
    110 s in one cabinet and 16 s in 16 on 24 threads. The package is 0.05% larger.
  - External cabinets default to 512, so there are fewer files to ship. Set a smaller value to
    build them faster.
- `maxCabinetFiles`: a new cabinet starts after this many files (1–65535, the cabinet format's
  limit and the default).

With `"uncompressed"` there are no cabinets, and these keys have no effect (`KOMPOU1504`).

Files are stored under their File key, in `File.Sequence` order; each Media row's `LastSequence`
is the sequence of its last file. `kompou build` writes external cabinets and uncompressed files
next to the output `.msi` and lists them. The package's signature (`--sign`) covers the `.msi`
only. A single file cannot exceed 2 GB (`File.FileSize`, `KOMPOU1045`).

## directories → Directory table

```ts
directories: {
  INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "My App" },
  BIN: { parent: "INSTALLFOLDER", name: "bin", shortName: "BIN" },
}
```

`parent` is one of your ids or a standard folder (`ProgramFiles64Folder`, `ProgramMenuFolder`,
`LocalAppDataFolder`, …, see `StandardDirectory`). Standard folders are added to the Directory
table automatically. Use UPPERCASE ids for directories that users or `msiexec` may override
(public properties), e.g. `msiexec /i app.msi INSTALLFOLDER=D:\Apps\MyApp`. Short names are
generated when omitted.

## features → Feature table

```ts
features: { Main: { title: "App", allowAbsent: false }, Docs: { title: "Docs", parent: "Main", level: 1 } }
```

`title`, `description`, `level` (1 = installed by default), `parent`, `display`
(`expand`/`collapse`/`hidden`), `allowAbsent`, `allowAdvertise`, `configurableDirectory`,
`conditions`.

### Feature conditions → Condition table

A feature is installed by default when its level is between 1 and `INSTALLLEVEL` (1 unless you set
it in `properties`). `conditions` change the level on the target machine: CostFinalize sets the
level to `level` when `condition` is true. AppSearch runs before, so search results can be used.

```ts
features: {
  Main: {},
  // Off by default (level 1000 > INSTALLLEVEL), on with `msiexec /i app.msi EXTRAS=1`.
  Extras: { level: 1000, conditions: [{ level: 1, condition: "EXTRAS = \"1\"" }] },
  // Not installed (and not shown in the feature tree) when NODOCS is set at the first install.
  Docs: { conditions: [{ level: 0, condition: "NOT Installed AND NODOCS" }] },
},
secureProperties: ["EXTRAS", "NODOCS"],
```

Level 0 disables the feature: it is neither installed nor shown in the feature tree. Windows
Installer does not remove a feature whose level is 0, so a level-0 condition that is still true
during maintenance or uninstall leaves the feature behind. Kompou warns about level-0 conditions that
do not mention `Installed` or `REMOVE` (`KOMPOU1027`); limit them to the first install with
`NOT Installed AND ...`. Each feature can have one condition per level (`KOMPOU1026`); levels are 0 to
32767 (`KOMPOU1025`). `kompou inspect` shows the result of each condition on this PC, and
`kompou preview --set NAME=value` draws the feature tree with the conditions applied.

## components → Component, FeatureComponents and resource tables

```ts
components: {
  App: { directory: "INSTALLFOLDER", feature: "Main", file: "bin/app.exe" },
  Plugins: {
    directory: "INSTALLFOLDER",
    features: ["Main", "Extras"],
    files: [{ source: "bin/plugin.dll", keyPath: true }, "bin/plugin.dat"],
  },
}
```

| Key            | Table          | Notes |
| -------------- | -------------- | ----- |
| `directory`    | Component.Directory_ | required |
| `feature` / `features` | FeatureComponents | at least one |
| `file` / `files` | File (+ Font)  | `string` or `{ source, id, name, shortName, keyPath, vital, readOnly, hidden, system, permissions, font }` |
| `registry`     | Registry       | see below |
| `removeRegistry` | RemoveRegistry | values or keys removed on install, see [registry](#registry) |
| `shortcuts`    | Shortcut       | `{ directory, name, target: { file: "<FileId>" } \| "[DIR]path", id, shortName, arguments, description, icon, iconIndex, workingDirectory, show }` (`show` default `"normal"`) |
| `removeFiles`  | RemoveFile     | `{ directory, name?, on? }`: `on` is `"install"`, `"uninstall"` (default) or `"both"`; no `name` = the folder |
| `createFolders`| CreateFolder   | directory ids, or `{ directory, permissions }` ([permissions](#permissions)) |
| `environment`  | Environment    | `{ name, value, part: "all" \| "first" \| "last", system, removeOnUninstall }`; `system` defaults to true in `perMachine` packages only (a `perUserOrMachine` package writes a user variable unless `system: true`); `removeOnUninstall` defaults to true |
| `services`     | ServiceInstall, ServiceControl, MsiServiceConfig | see [services](#services) |
| `iniFiles`     | IniFile        | see [iniFiles](#inifiles) |
| `extensions`   | Extension, ProgId, Verb, MIME | see [extensions and classes](#extensions-and-classes) |
| `classes`      | Class, ProgId (+ Registry for the threading model) | see [extensions and classes](#extensions-and-classes) |
| `typeLibs`     | TypeLib        | see [fonts and type libraries](#fonts-and-type-libraries) |
| `duplicateFiles` | DuplicateFile | copies of files of this package, see [duplicateFiles and moveFiles](#duplicatefiles-and-movefiles) |
| `moveFiles`    | MoveFile       | copy or move files already on the machine |
| `firewall`     | (CA host)      | Windows Firewall rules, see [firewall, configEdits and scheduledTasks](#firewall-configedits-and-scheduledtasks) |
| `configEdits`  | (CA host)      | values set in or removed from XML and JSON files |
| `scheduledTasks` | (CA host)    | Task Scheduler tasks |
| `guid`         | Component.ComponentId | derived when omitted (see below); `null` = unmanaged |
| `condition`, `permanent`, `neverOverwrite`, `sharedDllRefCount`, `transitive`, `win64` | Component | |

**Key path.** Every component has exactly one. A single file or a single registry value is the key
path automatically. With several, mark one with `keyPath: true` (`KOMPOU1036`–`KOMPOU1038`). A
component with neither files nor registry values uses its directory (a CreateFolder row is added).

**Component GUIDs** are UUID v5 values computed from the upgradeCode and the key path's target
location (directory path + file name, or registry root/key/name). They stay the same across versions
as long as the resource stays where it is, which is what Windows Installer's component rules
require. When you move a key path to a different location, the component gets a new GUID.

**Conditions and attributes.**

| Key | Component.Attributes / column | What it does |
| --- | --- | --- |
| `condition` | Condition column | The component is installed only when the condition is true at install time (the feature is still installed). Without `transitive`, the result is kept for the life of the installation. |
| `transitive` | `msidbComponentAttributesTransitive` (64) | The condition is evaluated again on every reinstall (repair, upgrade of the feature), so the component can be added or removed when the condition changes. Use it for components that depend on the OS version or on a setting the user can change. |
| `permanent` | `msidbComponentAttributesPermanent` (16) | The component is never removed, also not on uninstall. For data that must survive the product (a license, a registration with another product). |
| `neverOverwrite` | `msidbComponentAttributesNeverOverwrite` (128) | The key path file or registry value is not overwritten when it already exists. For configuration files that the user edits; the file is still removed on uninstall unless the component is also `permanent`. |
| `sharedDllRefCount` | `msidbComponentAttributesSharedDllRefCount` (8) | The key path file is counted in `HKLM\Software\Microsoft\Windows\CurrentVersion\SharedDLLs`, so it stays until every product that installed it is gone. See [shared components](#shared-components). |
| `win64` | `msidbComponentAttributes64bit` (256) | 64-bit registry view and folders. Derived from the package platform and the directory. |

```ts
components: {
  // Installed only in server mode; the condition is checked again on repair.
  ServerConfig: { directory: "INSTALLFOLDER", feature: "Main", condition: "MODE = \"server\"", transitive: true,
                  registry: [{ root: "HKLM", key: "Software\\Me\\App\\Server", name: "Enabled", type: "integer", value: 1 }] },
  // A settings file the user edits: installed once, never replaced.
  Settings: { directory: "INSTALLFOLDER", feature: "Main", file: "config/settings.ini", neverOverwrite: true },
  // Stays after uninstall.
  FirstInstall: { directory: "INSTALLFOLDER", feature: "Main", permanent: true,
                  registry: [{ root: "HKLM", key: "Software\\Me\\App (kept)", name: "FirstVersion", value: "[ProductVersion]" }] },
}
```

[samples/11-conditions.ts](samples/11-conditions.ts) uses all of them, and CI installs it twice
with different properties.

**File versions.** Files with a version resource (`.exe`, `.dll`, …) get `File.Version` and
`File.Language` from it, so Windows Installer's file versioning rules apply on upgrades. Unversioned
files get an MsiFileHash row, so an unchanged file is not copied again.

**Per-user folders.** A component in a profile folder (`AppDataFolder`, `ProgramMenuFolder`,
`DesktopFolder`, …) needs a HKCU registry value as key path (ICE38/ICE43). The folders it creates
need RemoveFile rows (ICE64, added for you). `shortcutComponent()` builds such a component for
shortcuts.

### Shared components

A file that several products install to the same place (a library in
`Common Files\<Manufacturer>`, a runtime in `System64Folder`) must be the same component in all of
them. Windows Installer counts the products that installed a component by its GUID and removes the
file only when the last of them is uninstalled. A component GUID that Kompou derives includes the
product's upgradeCode, so two products would get two different GUIDs for the same file, and
uninstalling one of them would remove the file the other still uses.

```ts
directories: {
  VendorCommon: { parent: "CommonFiles64Folder", name: "Example Corp" },
  SHAREDFOLDER: { parent: "VendorCommon", name: "Shared" },
},
components: {
  // The same in every product that ships the library: GUID, folder, file name, key path.
  SharedLib: {
    directory: "SHAREDFOLDER",
    feature: "Main",
    file: "bin/example-shared.dll",
    guid: "{0D3F2A51-7C4B-4E8A-9B1D-5E6F7A8B9C0D}", // kompou guid, once for the library
    sharedDllRefCount: true,
  },
},
```

The rules:

- **One GUID for the library**, generated once with `kompou guid` and written into every product
  that installs it. Kompou warns when a `sharedDllRefCount` component has no explicit `guid`
  (`KOMPOU1046`).
- **The same component everywhere**: same folder, same file name, same key path, same resources.
  Put only the shared file in it. When a later version of the library adds a file or moves the key
  path, it is a new component with a new GUID (and usually a new folder or file name).
- **`sharedDllRefCount: true`** also counts the file in the `SharedDLLs` registry key. This protects
  the file from installers that do not use Windows Installer and from products that installed it
  without the component.
- **Newer files win.** Windows Installer replaces a versioned file only with a higher version (file
  versioning rules), so a product with an older copy of the library does not downgrade it.
- **Do not use `permanent`** to share a file. A permanent file is never removed, even when no
  product uses it any more.

`kompou build --baseline previous.msi` reports a GUID that now belongs to another key path, and a key
path that got another GUID, between two versions of one product ([cli.md](cli.md#diff)). Files that are
installed next to the program (app-local), each in its own product folder, are not shared and need none
of this.

### registry

```ts
registry: [
  { root: "HKMU", key: "Software\\Me\\App", name: "Path", value: "[INSTALLFOLDER]", keyPath: true },
  { key: "Software\\Me\\App", name: "Port", type: "integer", value: 8080 },
  { key: "Software\\Me\\App", name: "Paths", type: "expandString", value: "%ProgramData%\\App" },
  { key: "Software\\Me\\App", name: "Tags", type: "multiString", value: ["a", "b"] },
  { key: "Software\\Me\\App", name: "Blob", type: "binary", value: "0A0B0C" },
  { key: "Software\\Me\\App\\Cache", type: "createAndRemoveKey" },
]
```

`root`: `HKMU` (default: HKLM per-machine, HKCU per-user), `HKCU`, `HKLM`, `HKCR`, `HKU`. Values are
formatted text, so `[PROPERTY]` and `[#FileId]` are expanded at install time. Key operations:
`createKey`, `createAndRemoveKey`, `removeKeyOnUninstall`.

What a package writes is removed again on uninstall. To remove registry data that something else
wrote (an older product, a previous layout of your own settings) when the component is installed,
use `removeRegistry`:

```ts
removeRegistry: [
  { root: "HKLM", key: "Software\\Me\\OldApp" },                    // the whole key, with values and subkeys
  { root: "HKLM", key: "Software\\Me\\App", name: "LegacyPath" },   // one value
  { root: "HKLM", key: "Software\\Me\\App", name: "" },             // the (Default) value
]
```

The rows run in RemoveRegistryValues while the component is being installed, before
WriteRegistryValues, so a value can be removed and written again in the same package. They are not
undone on uninstall. `name` cannot be `-`, `+` or `*` (`KOMPOU1052`).

### permissions

Installed files, folders, registry keys and services get the permissions of where they are
installed (Program Files and HKLM: users can read, not change). `permissions` sets a security
descriptor (MsiLockPermissionsEx table) on one of them:

```ts
const USERS_MODIFY = "D:(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;BU)";
components: {
  Logs: { directory: "LOGSFOLDER", feature: "Main",
          createFolders: [{ directory: "LOGSFOLDER", permissions: USERS_MODIFY }] },
  Notes: { directory: "DATAFOLDER", feature: "Main",
           file: { source: "notes.txt", permissions: "D:P(A;;FA;;;SY)(A;;FA;;;BA)" } },
  Settings: { directory: "INSTALLFOLDER", feature: "Main", registry: [
    { root: "HKLM", key: "Software\\Me", type: "createKey", permissions: "D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KR;;;BU)" },
    { root: "HKLM", key: "Software\\Me\\App", type: "createKey", permissions: "D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KRKW;;;BU)" },
    { root: "HKLM", key: "Software\\Me\\App", name: "Theme", value: "light", keyPath: true } ] },
}
```

| Where | Applies to |
| --- | --- |
| `files[].permissions` | the installed file |
| `createFolders: [{ directory, permissions }]` | the folder (created even when empty) |
| `registry[].permissions` | the registry key of that entry; put it on one entry per key, e.g. a `createKey` entry. Kompou gives the descriptor to every entry of the same root and key, because Windows Installer takes it from whichever row opens the key first |
| `services[].permissions` | the service object: who may start, stop or configure it |

**Keys above a registry key.** When the keys above it do not exist yet, Windows Installer creates them
with the same descriptor, all of them. With permissions on `Software\Me\App` alone, on a PC where
`Software\Me` is not there, every user could write to the whole `Software\Me`, with the settings of
your other products that are installed later. So give each key of your own above it a descriptor too,
read-only for users, as the example does for `Software\Me`. Kompou warns when one is missing above a
key that the descriptor lets users change (`KOMPOU1172`). It does not check a descriptor with a
`[PROPERTY]`, the rows of `tables`, or the keys that Windows has itself.

A `createKey` without `permissions` is not enough: it only helps when Windows Installer writes it before
the key below. The descriptor also replaces the permissions of a `Software\Me` that is there already, so
use the same one in all your products.

**Keys of other companies.** Do not let users change a key below `Software\Microsoft`, `Software\Intel` or
`Software\Google`, also not in `Software\WOW6432Node` (warning `KOMPOU1173`). Every new Windows has keys of
these companies, so they may not be your own, and products of others may keep settings for all users
there. For example, on a PC without Office, permissions on the key of an Excel add-in would open the
whole key of Office, and a descriptor on the keys above does not help, because it replaces the one of an
Office that is installed. Put what users may change under a key of your own
(`Software\<your company>\<your product>`), or under `HKCU`. Writing values there without `permissions` is
fine. If the company is yours, open only the key of your product and give your own keys above it, but
not the key of the company, a descriptor that is read-only for users; the warning stays.

**Keys of policies.** Do not let users change a key below `Software\Policies` or
`Software\Microsoft\Windows\CurrentVersion\Policies`, in `HKLM` or in `HKCU` (warning `KOMPOU1174`), also not
for the policies of your own programs. Administrators set there what users must not change, and Windows
lets users only read these keys.

The value is a security descriptor string (SDDL). `D:` starts the access list; each ACE is
`(A;flags;rights;;;who)`:

| Part | Common values |
| --- | --- |
| flags | `OI` files inherit it, `CI` folders/subkeys inherit it, empty for a single file |
| rights (files, folders) | `FA` full control, `FR` read, `FX` read and execute, `0x1301bf` modify |
| rights (registry keys) | `KA` full control, `KR` read, `KW` write |
| rights (services) | `LC` query status, `RP` start, `WP` stop, `DT` pause, `CC` query configuration |
| who | `SY` SYSTEM, `BA` Administrators, `BU` Users, `AU` Authenticated Users, `IU` interactive users, or a SID |

The descriptor replaces the object's explicit permissions. The permissions inherited from the parent
still apply unless the access list is protected (`D:P...`). Keep SYSTEM (`SY`) in a protected list:
Windows Installer runs as LocalSystem and could not repair, upgrade or remove the object otherwise
(warning `KOMPOU1171`).

Kompou checks each descriptor when it builds (`KOMPOU1170`); descriptors with `[PROPERTY]` references
are checked at install time. On Windows the check is Windows' own. Kompou for macOS and Linux has a
parser of its own, which does not take conditional ACEs or the aliases of a domain or machine
(`DA`, `LA`, …).

A service's descriptor replaces its whole access list, so start from the default one (see
[samples/09-service-file-types.ts](samples/09-service-file-types.ts)).
[samples/12-permissions.ts](samples/12-permissions.ts) shows the other three, and `kompou inspect`
lists every descriptor with the path it applies to.

### services

```ts
App: {
  directory: "INSTALLFOLDER", feature: "Main", file: "bin/my-service.exe",
  services: [{ name: "MyService", displayName: "My Service", start: "delayedAuto",
               account: "NT AUTHORITY\\LocalService", dependencies: ["Tcpip"] }],
}
```

The service executable is the component's key path file (`KOMPOU1110`); services need a per-machine
package (`KOMPOU1111`).

| Key | Default / notes |
| --- | --------------- |
| `name` | required; the name of the service |
| `displayName`, `description`, `arguments` | `displayName` defaults to `name` |
| `type` | `"ownProcess"`; also `"shareProcess"` |
| `start` | `"auto"`; also `"demand"`, `"disabled"`, `"delayedAuto"` (adds an MsiServiceConfig row, MsiConfigureServices) |
| `errorControl` | `"normal"`; also `"ignore"`, `"critical"` |
| `vital` | false; `true` fails the installation when the service cannot be installed |
| `account`, `password` | LocalSystem; `password` is formatted: use a property from `hiddenProperties` |
| `dependencies` | services or load-order groups that must start first |
| `startOn` | `"install"` for auto start, otherwise `"none"` |
| `stopOn`, `removeOn` | `"both"`, `"uninstall"` |
| `wait` | true: wait until the service has started or stopped |
| `permissions` | who may start, stop or configure it ([permissions](#permissions)) |

`startOn`, `stopOn` and `removeOn` become ServiceControl events: `"none"`, `"install"`, `"uninstall"` or
`"both"`.

### iniFiles

```ts
iniFiles: [{ file: "settings.ini", section: "Paths", key: "Home", value: "[INSTALLFOLDER]" }]
```

One IniFile row per line, written to the component's directory unless `directory` is given, and
removed again on uninstall. `action`: `"set"` (default), `"create"` (only when missing), `"addTag"`
(append to a comma-separated list).

### extensions and classes

```ts
Viewer: {
  directory: "INSTALLFOLDER", feature: "Main", file: "bin/viewer.exe",
  extensions: [{ extension: "mydoc", progId: "Me.Document", description: "My document",
                 contentType: "application/x-mydoc", verbs: [{ verb: "open", command: "&Open" }] }],
  classes: [{ clsid: "{A40B910E-08E8-41A4-8887-BAC986C6556D}", context: "localServer32",
              progId: "Me.Object.1", versionIndependentProgId: "Me.Object" }],
}
```

The component's key path must be a file: it opens the documents and serves the COM class
(`KOMPOU1130`, `KOMPOU1140`). Verbs default to the argument `"%1"`. `context` is
`"inprocServer32"` (default, a DLL; `threadingModel` is written to the Registry table) or
`"localServer32"`. The rows are registered by RegisterExtensionInfo / RegisterProgIdInfo /
RegisterClassInfo / RegisterMIMEInfo (added to the sequences when needed) and point at the
component's first feature. For per-machine packages they end up in `HKLM\Software\Classes`, for
per-user packages in `HKCU\Software\Classes`.

### duplicateFiles and moveFiles

```ts
components: {
  // A second copy of a file of this package (stored once). Removed again on uninstall.
  DocsCopy: { directory: "DOCSFOLDER", feature: "Main", duplicateFiles: [{ file: "Readme", name: "README (copy).txt" }] },
  // Files already on the machine, e.g. the settings of an older version found by `searches`.
  Settings: {
    directory: "DATAFOLDER", feature: "Main",
    moveFiles: [{ sourceFolder: "OLDDATADIR", sourceName: "*.cfg", destFolder: "DATAFOLDER", move: true }],
    removeFiles: [{ directory: "DATAFOLDER", name: "*.cfg", on: "uninstall" }],
  },
}
```

`duplicateFiles` (DuplicateFile table) copies a file of this package when the component is
installed: `file` is its File id (`KOMPOU1190`), `directory` defaults to the component's directory
and `name` to the original's name. The copy must not replace the original (`KOMPOU1191`).
RemoveDuplicateFiles removes it on uninstall.

`moveFiles` (MoveFile table) copies, or with `move: true` moves, files that are not part of the
package. `sourceFolder` and `destFolder` are directory ids or properties that hold a folder: a
search result, or a property defined in `properties` (`KOMPOU1192`). `sourceName` may be a wildcard;
then the files keep their names (`KOMPOU1193`). Without `sourceName`, `sourceFolder` holds the full
path of one file. Nothing is undone on uninstall: the copies stay unless `removeFiles` deletes them,
and moved files do not go back. When the source property is unset (the search found nothing),
MoveFiles does nothing.
[samples/14-copy-move-files.ts](samples/14-copy-move-files.ts) uses both.

### fonts and type libraries

```ts
components: {
  // TrueType / OpenType: font: true. Other fonts (.fon): font: { title: "My Font" }.
  Font: { directory: "FontsFolder", feature: "Main", file: { source: "fonts/my-font.ttf", font: true } },
  // The .tlb (or the .dll/.exe that contains the type library) is the key path.
  TypeLibrary: {
    directory: "INSTALLFOLDER", feature: "Main", file: "bin/my-library.tlb",
    typeLibs: [{ libId: "{58525714-16CE-4CB2-862B-243D75498D1E}", version: "1.0", description: "My library" }],
  },
}
```

`font` adds a Font row: RegisterFonts registers the installed file in
`HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Fonts`, and UnregisterFonts removes it on
uninstall. The component's directory must be `FontsFolder` (`KOMPOU1180`), the Windows Fonts folder,
which needs a per-machine package (`KOMPOU1181`). Give each font its own component.

`typeLibs` adds TypeLib rows: RegisterTypeLibraries registers the component's key path file under
`HKCR\TypeLib` (with its interfaces under `HKCR\Interface`), and UnregisterTypeLibraries removes
them again. `libId` and `version` are the `uuid` and `version` attributes of the `library` statement
in the .idl (`KOMPOU0161`, `KOMPOU0162`). `language` (default 0, neutral) and `helpDirectory` (a
directory id) are optional. The key path must be a file (`KOMPOU1182`); register a library once per
language (`KOMPOU1183`). There is no API for self-registration (`DllRegisterServer`, the SelfReg
table, which Windows Installer advises against): describe a COM server's classes with
[`classes`](#extensions-and-classes) and its type library with `typeLibs`.
[samples/13-fonts-typelib.ts](samples/13-fonts-typelib.ts) installs a font and a type library.

### firewall, configEdits and scheduledTasks

Windows Installer has no tables for firewall rules, edits of configuration files or scheduled
tasks. Kompou carries them out with native code in its custom action host (the DLL that also runs
[script custom actions](custom-actions.md)): they are made when the component is installed, undone
when the installation fails (rollback), and removed when the component is removed.

```ts
Server: {
  directory: "INSTALLFOLDER", feature: "Main", file: { source: "bin/server.exe", id: "ServerExe" },
  firewall: [{ name: "My Server", program: "[#ServerExe]", port: "[PORT]", profiles: ["domain", "private"] }],
  configEdits: [
    { file: "[INSTALLFOLDER]server.exe.config", path: "/configuration/appSettings/add[@key='Port']/@value", value: "[PORT]" },
    { file: "[INSTALLFOLDER]appsettings.json", path: "/Logging/LogLevel/Default", value: "Information" },
  ],
  scheduledTasks: [{ name: "Cleanup", folder: "My Company", program: "[#ServerExe]", arguments: "--cleanup",
                     triggers: [{ daily: { at: "03:00" } }] }],
}
```

Texts marked *formatted* in [msi.d.ts](../types/msi.d.ts) may contain `[PROPERTY]`, `[#FileId]`
and `[DirId]` references, resolved at install time.

**`firewall`** adds Windows Firewall rules (INetFwPolicy2) for a `program`, a `port` (`8080`,
`"80,443"`, `"5000-5010"`; TCP unless `protocol: "udp"`) or both. Defaults: inbound, allow, every
network profile, any remote address.

* A rule replaces the rules of the same `name`, except rules of Windows (whose group is an `@`
  resource string): a name of those fails the installation.
* A `program`, `port` or `remoteAddresses` that resolves to an empty value fails it too, rather than
  add a rule for every program, port or address.
* Rules need a per-machine installation (`KOMPOU1604`); in a `perUserOrMachine` package they are
  added only when the user installs for all users.

**`configEdits`** set or remove one value of an XML or JSON file each, after the files are
installed: a file of the package or one already on the machine.

* `path` is an XPath for XML (`/configuration/appSettings/add[@key='Port']/@value`; `namespaces`
  gives prefixes) and a JSON pointer for JSON (`/Logging/LogLevel/Default`). Missing nodes on the
  way are created: elements `name` and `name[@a='v' and @b='w']` (with those attributes),
  attributes `@a`, JSON objects. The format comes from the file extension (`.json` = JSON,
  anything else = XML); a file named only by a reference (`[#AppSettings]`) is looked at when
  installing. `format` overrides it.
* `value` is formatted. In JSON it is written as a string unless `type` (or a number or boolean
  `value`) says otherwise; `type: "json"` inserts JSON text.
* The rest of the file stays as it was: indentation, member order, line breaks, byte order mark,
  the XML declaration and `<empty />` elements.
* On uninstall the old value is put back, a created node is removed and a removed node is added
  again (`onUninstall: "keep"` leaves the edit).
* What was there before the first installation is recorded under
  `Software\Kompou\ConfigEdits\<UpgradeCode>` (HKLM for per-machine installations, HKCU for per-user
  ones), so repairs and upgrades, which edit the file again, still restore the original on the final
  uninstall. The per-machine key is readable by SYSTEM and Administrators only.
* While an installation runs, a copy of each edited file is kept in the same key for the rollback;
  it is deleted when the installation succeeds. The limit is 4 MB: a larger file fails the
  installation, unless rollback is disabled on the PC.
* A per-machine installation edits only files that a user cannot redirect: on a local fixed drive,
  with no junction or symbolic link on the path, no second hard link, and SYSTEM, Administrators or
  TrustedInstaller as the owner of the file and of every folder above it. Files of the package
  and in Program Files or ProgramData folders that an administrator made qualify; a file in a
  user's profile or on a network share fails the installation
  ([security.md](security.md#native-actions)).

**`scheduledTasks`** registers Task Scheduler tasks: `program` with `arguments`, in a `folder`
(created as needed, removed again when empty), with `daily`, `weekly`, `logon` and `boot`
triggers.

* `runAs` is `"system"` (default for per-machine packages), `"localService"`, `"networkService"`,
  `"users"` (whoever signs in) or `"installingUser"` (the only choice for per-user packages,
  `KOMPOU1620`; it cannot have a boot trigger, `KOMPOU1625`). In a `perUserOrMachine` package the
  default is `"system"`, and such a task is registered only when the user installs for all users.
* Durations (`timeLimit`, `repeat`, `delay`) are ISO 8601: `"PT1H"`, `"PT30S"`.
* The `name` is one name (no `\`), and the `folder` may not contain `.` or `..` or be under
  `\Microsoft`, which holds the tasks of Windows; those, and a `program` that resolves to an empty
  value, fail the installation. So does, in a per-machine installation, a task or a folder of that
  name that a user made ([security.md](security.md#native-actions)).

**How it runs.**

* Each entry gets a deferred action that installs it and a rollback action that undoes it, and the
  same pair for the removal (`kompou inspect` lists them as `Kompou_<id>_I`, `_IR`, `_R`, `_RR`).
* Installations run after InstallFiles: before InstallServices when the package has services (a
  service starts with its configuration and firewall rule), otherwise before RegisterUser. Removals
  run after UnpublishFeatures, before services stop and files go.
* They run as LocalSystem in per-machine packages and as the installing user in per-user ones. The
  settings are embedded in the package's copy of the CA host; only the values with references travel
  in CustomActionData, set by Type 51 actions right before the deferred ones, so no immediate custom
  action can change what an elevated action does.
* A failed installation step fails the installation; a failed removal or rollback step is logged and
  the uninstall goes on. A rollback puts back the firewall rule or the task that was there before the
  step, or leaves none if there was none.
* With `majorUpgrade.schedule` `"afterInstallExecute"` or `"afterInstallFinalize"`, the old version's
  removals are skipped during the upgrade (the new version has already made its own).

[samples/16-config-edits.ts](samples/16-config-edits.ts) edits XML and JSON files of a per-user
package; [samples/17-firewall-tasks.ts](samples/17-firewall-tasks.ts) adds a firewall rule and two
tasks per machine. CI installs both, and
[tests/integration/native-per-user.ts](../tests/integration/native-per-user.ts) with a failing
installation to check the rollback.

## properties, secureProperties, hiddenProperties → Property table, SecureCustomProperties, MsiHiddenProperties

```ts
properties: { ARPNOREPAIR: "1", MYSETTING: "default" },
secureProperties: ["MYSETTING"],
```

Identity properties (ProductName, ProductCode, …) come from `product` (`KOMPOU1005`). A value cannot be
empty (`KOMPOU1008`): Windows Installer does not store empty properties.

Public properties a user passes on the command line must be listed in `secureProperties` to reach the
elevated part of a per-machine install. Kompou adds the ones it needs itself (`KOMPOU_UPGRADE_DETECTED`,
`KOMPOU_DOWNGRADE_DETECTED`, `MSIINSTALLPERUSER`, search and dialog properties); listing one of them
in `secureProperties` puts it at that place instead (`kompou import` uses this to keep the order of a
package).

```ts
hiddenProperties: ["DB_PASSWORD"],
```

`hiddenProperties` becomes `MsiHiddenProperties`: the install log shows `**********` instead of
their values. Deferred script actions whose `data` references one of them hide their
CustomActionData too ([custom-actions.md](custom-actions.md#secrets-and-the-install-log)).
`MsiHiddenProperties` itself is generated (`KOMPOU1009`).

## searches → AppSearch, RegLocator, DrLocator, Signature

Sets public properties from the target machine (AppSearch runs before LaunchConditions):

```ts
searches: {
  PREVIOUS_DIR: { registry: { root: "HKLM", key: "Software\\Me\\App", name: "InstallDir", as: "directory" } },
  TOOLS_DIR: { directory: { path: "[ProgramFiles64Folder]Me\\Tools" } },
  NOTEPAD_EXE: { file: { name: "notepad.exe", path: "[System64Folder]", minVersion: "6.0.0.0" } },
},
launchConditions: [{ condition: "TOOLS_DIR", message: "Install Me Tools first." }],
```

- `registry`: `as: "raw"` (default) stores the value; `as: "directory"` requires the value to be an
  existing folder. `win64` defaults to the package platform.
- `directory`: a folder that must exist; `depth` searches subfolders.
- `file`: the full path of a file below `path`, optionally within `minVersion`/`maxVersion`.

Property names must be public (UPPERCASE, `KOMPOU1150`); they are added to SecureCustomProperties.
A property stays unset when nothing is found, so it can be used directly in conditions.

## launchConditions → LaunchCondition table

```ts
launchConditions: [{ condition: "VersionNT >= 603", message: "Windows 8.1 or later is required." }]
```

## icons, binaries → Icon, Binary tables

```ts
icons: { "app.ico": "assets/app.ico" },     // ids end in the file's extension: .ico, .exe or .dll
binaries: { MyData: "assets/data.bin" },
```

## customActions → CustomAction, Binary, sequence tables

JavaScript/TypeScript custom actions; see [custom-actions.md](custom-actions.md).

A `.json` definition may give an action's code instead of its file: `"code"` is the script as
`kompou build` bundles it (esbuild, `--bundle --format=cjs`), in place of `"script"`, so the build
needs no esbuild for it. The TypeScript API has no `code` key.

## closeApplications → a CA host action before InstallValidate

```ts
closeApplications: {
  App: { target: "[#AppExe]", terminate: true, timeout: 5 },    // this installation of the program
  Tray: { target: "mytray.exe", condition: "Installed" },        // any process of that name; not on first install
}
```

Programs that would keep files in use are asked to close (WM_CLOSE to their windows, so they can
save) before InstallValidate checks for files in use; with `terminate` they are ended when they are
still running after `timeout` seconds (default 10). `target` is a file name (every process of that
name) or a formatted full path (only that program). The action runs on installs, repairs,
upgrades and uninstalls unless `condition` is false, and never fails the installation. Programs
are not started again afterwards.

## sequences → sequence tables

Extra sequence rows, typically for raw CustomAction rows added through `tables`:

```ts
sequences: { InstallExecuteSequence: [{ action: "SetMyProp", after: "CostFinalize", condition: "NOT Installed" }] }
```

`after`/`before` place the action right next to an existing action. Kompou picks a free
sequence number and keeps chained actions in declaration order.

## ui → Dialog, Control, ControlEvent, … tables

```ts
ui: { dialogs: "setupType", license: "LICENSE.rtf", launch: { file: "AppExe" } }
```

Generates the installer dialogs. `dialogs` is `"simple"`, `"folder"`, `"features"`,
`"setupType"` or `"scope"`; the other keys (`license`, `installDirectory`, `bannerBitmap`,
`dialogBitmap`, `font`, `launch`, `exitText`, `strings`, `pages`) are described in [ui.md](ui.md).
`pages` adds wizard pages of your own (edit boxes, check boxes, radio buttons, drop-down lists)
that set public properties ([ui.md](ui.md#pages-of-your-own)). The dialog texts follow the
culture of the build ([localization.md](localization.md)).

## signing → which files are signed

```ts
signing: { url: "https://example.com", exclude: ["vendor/**"], alreadySigned: "skip" }
```

Used only by a build that signs (`kompou build --signing signing.json`).

| Key | Default / notes |
| --- | --------------- |
| `description`, `url` | text in the signature; `description` defaults to `product.name` |
| `include`, `exclude` | globs of source paths: signed although they are skipped otherwise (`.js`), or never signed |
| `alreadySigned` | `"skip"` keeps an existing signature; also `"replace"`, `"append"` |
| `verifyExternalCabinets` | true: Windows Installer refuses an external cabinet that was changed (MsiDigitalSignature) |

[signing.md](signing.md#what-is-signed-the-definitions-signing) says which files are signed, and
[signing.json](signing.md#who-signs-signingjson) who signs them.

## macos → the macOS installer package and disk image

```ts
macos: { pkg: { identifier: "com.example.synth", minimumSystemVersion: "13.0" }, dmg: { volumeName: "Synth" } }
```

Read only by `kompou build --target pkg` and `--target dmg`; a Windows Installer build ignores it.

- `pkg` names the packages (`identifier`, required for the macOS targets), sets the languages, pages and
  scripts of the installer and can move a macOS folder (`installLocations`).
- `dmg` sets the volume and its Finder window.

The definition says per target what to install with `target()`: the Windows-only declarations (`registry`,
`services`, custom actions, ...) only for `"msi"`, and directories below `Mac...` folders for macOS.
See [macos.md](macos.md).

## linux → the Linux packages

```ts
linux: {
  packageName: "example-synth",
  maintainer: "Example <support@example.com>",
  deb: { depends: ["libc6 (>= 2.35)"] },
  rpm: { license: "LicenseRef-Proprietary" },
}
```

Read only by `kompou build --target deb` and `rpm`; the other builds ignore it. These targets and this section are
[experimental](compatibility.md#experimental): the released kompou does not build them ([linux.md](linux.md#enabling-the-linux-targets)).

- `packageName` and `maintainer` are required for the Linux targets. `version`, `summary`, `description` and `homepage` describe the
  package.
- `links` makes symbolic links, such as a command in `/usr/bin`, and `configFiles` names files whose changes an upgrade keeps.
- `preinstall`, `postinstall`, `preremove` and `postremove` are scripts.
- `deb` has the relations to other packages (`depends`, `recommends`, `conflicts`, `replaces`) and the `section`.
- `rpm` has the `license`, which an `.rpm` needs, and its relations (`requires`, `recommends`, `conflicts`, `obsoletes`).

Directories are below `Linux...` folders, chosen with `target()`. See [linux.md](linux.md).

## tables / product.table() (escape hatch)

Any row in any table:

```ts
const product = defineProduct({ ..., tables: { Property: [{ Property: "X", Value: "1" }] } });
product.table("RegLocator").add({ Signature_: "Prev", Root: 2, Key: "Software\\Me", Name: "Dir", Type: 2 });
product.table("AppSearch").add({ Property: "PREVDIR", Signature_: "Prev" });
product.table("MyTable", { columns: { Id: "s72*", Data: "V0" } }).add({ Id: "a", Data: { file: "a.bin" } });
export default product;
```

- Standard tables are typed (`StandardTables` in `msi.d.ts`, generated from the Windows Installer
  schema).
- Custom tables declare IDT column types: `s72` string(72), `S255` nullable string, `L0`
  localizable, `i2`/`i4` integers, `I2`/`I4` nullable, `v0` binary. A trailing `*` marks the
  primary key.
- Binary cells take `{ file: "path" }`.
- Rows are checked against `_Validation` before the database is written: NOT NULL, types, widths,
  duplicate keys and foreign keys (`KOMPOU2002`–`KOMPOU2007`).

## Helpers

| Function | Purpose |
| -------- | ------- |
| `importDirectory(source, { directory, feature, prefix?, win64?, exclude?, include?, file?, component? })` | one component per file below `source`; spread `.directories` and `.components` |
| `importRegFile(path, { keyPath?, root?, formatted? })` | `{ registry, removeRegistry }` from a regedit export; spread it into a component |
| `loc(id)` | a text of the strings file of the build's culture (`strings/<culture>.json`), see [localization.md](localization.md) |
| `shortcutComponent({ directory, feature, registryKey, registryName?, shortcuts })` | component for shortcuts in a per-user folder, with the HKCU key path |
| `env(name, fallback?)` | build-time environment variable |
| `target()` | what this build writes (`--target`): `"msi"`, `"pkg"`, `"dmg"`, `"deb"` or `"rpm"`, see [macos](#macos--the-macos-installer-package-and-disk-image) and [linux](#linux--the-linux-packages) |
| `version` | the Kompou version |

### importDirectory

```ts
const bin = importDirectory("build/Release", {
  directory: "INSTALLFOLDER",
  feature: "Main",
  exclude: ["*.pdb", "*.ilk", "obj/**", "**/tests"],
  file: { readOnly: true },
  component: { neverOverwrite: false },
});
```

- One component per file, one directory per sub-folder. Ids are `${prefix}_${path}` (prefix
  defaults to the folder name, e.g. `Release_bin_app.exe`); a single file's file id is its
  component id, so a shortcut targets `{ file: "Release_app.exe" }`.
- `exclude` / `include`: glob patterns matched case-insensitively against the path below `source`
  (`bin/app.pdb`). `*` and `?` stay within a name, `**` crosses folders, and a pattern without `/`
  matches the name at any depth. An excluded folder takes its contents along; folders left
  without files are dropped.
- `kompou-out` is a reserved name: kompou-gui writes its packages to a folder of that name
  ([gui.md](gui.md#where-the-package-goes)). One below `source` is left out at any depth, with
  warning KOMPOU0207 unless `exclude` names it. A `source` in `kompou-out` is imported, with the
  same warning.
- With `--target pkg` and `dmg`, a symbolic link below `source` is packaged as a link, when what it
  points to is in the package too (`KOMPOU1711`, [macos.md](macos.md#features-components-and-files)); with
  `--target deb` and `rpm` likewise (`KOMPOU1810`).
- `file` is merged into every file (`readOnly`, `hidden`, `system`, `vital`, `permissions`, …),
  `component` into every component (`condition`, `permanent`, `neverOverwrite`,
  `sharedDllRefCount`, `transitive`).
- The result is a plain object: change single entries before spreading it, e.g.
  `bin.components["Release_app.exe"].files[0].keyPath = true`.
- Before v0.4.1 this function was called `harvestDirectory`. The old name still works and
  gives warning KOMPOU0206.

### importRegFile

```ts
Settings: { directory: "INSTALLFOLDER", feature: "Main", ...importRegFile("defaults.reg", { keyPath: true }) },
```

Reads a regedit export ("Windows Registry Editor Version 5.00" in UTF-16 or UTF-8, or REGEDIT4):

| .reg | Becomes |
| ---- | ------- |
| `"Name"="text"`, `@="text"` | string value (`@` = the key's default value) |
| `dword:…`, `hex(4):…` | `type: "integer"` |
| `hex:…` | `type: "binary"` |
| `hex(2):…` | `type: "expandString"` |
| `hex(7):…` | `type: "multiString"` |
| `"Name"=-` | `removeRegistry` entry for the value |
| `[-HKEY_…\Key]` | `removeRegistry` entry for the whole key |

QWORD (`hex(b)`) and other types are errors: the Registry table cannot write them. Values are
literal: brackets are escaped, because the Registry table reads `[NAME]` as a property
(`formatted: true` keeps them as references). `keyPath: true` makes the first value the
component's key path; `root: "HKMU"` writes every key to HKMU (per-user and dual-purpose
packages) instead of the root in the file. HKEY_CURRENT_CONFIG is not supported.
