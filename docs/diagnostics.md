# Diagnostics

Every diagnostic has a stable code, a location in the definition, what is wrong, and how to fix it:

```
error KOMPOU1037 at definition.components.App: component 'App' has 2 files but no key path
  fix: Mark exactly one file with `keyPath: true` (usually the main .exe/.dll), or split the
       files into one component per file (recommended for executables and libraries).
```

With `--json-diagnostics`, each diagnostic is one JSON line on stderr:

```json
{"severity":"error","code":"KOMPOU0102","where":"definition.componets","message":"unknown key 'componets'","fix":"Did you mean 'components'?"}
```

Errors stop the build (exit code 1). Warnings and info messages do not.

This page explains the [code ranges](#code-ranges), [ICE validation](#ice-validation), the
[lint rules](#lint-rules-for-custom-actions) for custom actions and how [stable](#stability) the codes are, and lists
[all codes](#all-codes) with their meaning.

![Diagnostic codes by stage, and the parts of a diagnostic](images/diagnostics.svg)

## Code ranges

| Range | Stage |
| ----- | ----- |
| `KOMPOU0001`–`0099` | process and environment |
| `KOMPOU0100`–`0199` | reading the definition |
| `KOMPOU0200`–`0299` | compiling and evaluating |
| `KOMPOU0300`–`0399` | cultures and strings files |
| `KOMPOU0400`–`0499` | code signing (`--signing`, `kompou stage`, `kompou sign`; [signing.md](signing.md)) |
| `KOMPOU1000`–`1099` | product, directories, features and components |
| `KOMPOU1100`–`1199` | files, services, .ini files, file types, COM, searches, permissions, fonts, type libraries |
| `KOMPOU1200`–`1299` | installer dialogs (`ui`) |
| `KOMPOU1300`–`1399` | custom actions |
| `KOMPOU1400`–`1499` | sequences |
| `KOMPOU1500`–`1599` | media |
| `KOMPOU1600`–`1699` | firewall rules, configuration edits, scheduled tasks, closeApplications |
| `KOMPOU1700`–`1799` | macOS packages (`--target pkg`, `--target dmg`; [macos.md](macos.md)) |
| `KOMPOU1800`–`1899` | Linux packages (`--target deb`, `rpm`; [linux.md](linux.md)) |
| `KOMPOU2000`–`2099` | table rows (checked against `_Validation`) |
| `KOMPOU3000`–`3099` | writing the database |
| `KOMPOU4000`–`4099` | cabinets and files next to the package |
| `KOMPOU4100`–`4199` | writing macOS packages (`--target pkg`, `--target dmg`; [macos.md](macos.md)) |
| `KOMPOU4200`–`4299` | writing Linux packages (`--target deb`, `rpm`; [linux.md](linux.md)) |
| `KOMPOU5000`–`5099` | ICE validation setup |
| `KOMPOU6000`–`6099` | comparing packages, upgrade checks (`kompou diff`, `--baseline`) |
| `KOMPOU7000`–`7099` | `kompou preview` |
| `KOMPOU8000`–`8099` | `kompou import` of a `.msi`, `.pkg`, `.dmg`, `.deb` or `.rpm` |
| `KOMPOU9000`–`9099` | internal errors |
| `ICExx` | ICE validation (`--validate`), see [ICE validation](#ice-validation) |
| `LINT-CAxxx` | custom action lint, see [Lint rules](#lint-rules-for-custom-actions) |

Every `KOMPOU` code is listed with its meaning under [All codes](#all-codes).

## ICE validation

`kompou build --validate` and `kompou validate` run the Internal Consistency Evaluators from
`darice.cub` (Windows SDK). Kompou explains the common ICEs ("Why … / How …") in terms of the
definition. For example:

```
error ICE38 at table Component.Component [StartMenu]: Component StartMenu installs to user profile. It must use a registry key under HKCU as its KeyPath, not a file.
  fix: Why: A component installed into the user profile must use a HKCU registry value as key path.
       How: add registry: [{ root: "HKCU", key: "Software\\<Mfr>\\<Product>", name: "<id>", type: "integer", value: 1, keyPath: true }].
```

### Policy

- **Errors: 0.** Everything Kompou generates passes every ICE. The test suite builds all samples
  and examples with `--validate` and fails on any ICE error **or warning**.
- **Warnings: 0 by default.** The middle layer avoids the usual warning sources:
  - ICE66: the schema is 500 so that the Shortcut columns in use are allowed.
  - ICE64: profile folders get RemoveFile rows.
  - ICE69: a shortcut target in another component uses `[DIR]name` instead of `[#File]`.
  - ICE18: directory key paths get CreateFolder rows.
  - ICE57: per-user and per-machine data are not mixed.
  - ICE61: no overlapping Upgrade ranges unless you ask for them.
- **Warnings your definition can cause.** These are kept as warnings because the definition asked
  for something deliberate:
  - ICE61 with `majorUpgrade.allowSameVersionUpgrades: true`. By design, the same version is then
    treated as an upgrade.
  - ICE91 when a per-machine package installs files into a per-user folder. Those files are only
    installed for the installing user.
  - ICE33 for HKCR registry rows that register classes, ProgIds or extensions by hand. Use
    `extensions` / `classes` on the component instead (Extension, ProgId, Verb, MIME, Class tables).
  - Any ICE caused by rows you add through `tables` / `product.table()`.

Kompou runs every ICE of the `.cub` file, those of the dialog tables (Dialog, Control, …) included, and
leaves out only their informational messages (`kompou validate --verbose` prints those). It does not build
merge modules or patches, so the ICEs that only concern these find nothing to check.

## Lint rules for custom actions

`kompou build` reads each custom action script and warns when a standard table can do the job.
Standard tables get rollback, uninstall, repair and logging from Windows Installer for free.

| Code | Severity | Detects | Use instead |
| ---- | -------- | ------- | ----------- |
| `LINT-CA001` | warning | registry access (`HKEY_`, `HKLM`, `reg add`, …) | `registry: [...]` (Registry), `searches` (AppSearch) |
| `LINT-CA002` | warning | creating folders | `createFolders` (CreateFolder) |
| `LINT-CA003` | warning | copying/moving files | `files` (File), DuplicateFile / MoveFile tables |
| `LINT-CA004` | warning | deleting files/folders | `removeFiles` (RemoveFile) |
| `LINT-CA005` | warning | environment variables (`setx`, `PATH=`) | `environment` (Environment) |
| `LINT-CA006` | warning | services (`sc create`, `New-Service`) | `services` (ServiceInstall / ServiceControl) |
| `LINT-CA007` | warning | shortcuts (`.lnk`, `WScript.Shell`) | `shortcuts` (Shortcut) |
| `LINT-CA008` | warning | .ini files | `iniFiles` (IniFile) |
| `LINT-CA010` | warning | script only sets properties to constants | `properties`, or a Type 51 row |
| `LINT-CA011` | info | script fails the install based on properties | `launchConditions` |
| `LINT-CA020` | warning | deferred action without any rollback action | add an `execute: "rollback"` action before it |
| `LINT-CA021` | info | deferred action runs as LocalSystem | only `session.data` is available |
| `LINT-CA030` | warning | action only in InstallUISequence | silent installs (`/qn`) skip it |
| `LINT-CA040` | warning | firewall rules (`netsh advfirewall`, `New-NetFirewallRule`, `HNetCfg.FwPolicy2`) | `firewall: [...]` on a component |
| `LINT-CA041` | warning | scheduled tasks (`schtasks`, `Register-ScheduledTask`, `Schedule.Service`) | `scheduledTasks: [...]` on a component |
| `LINT-CA042` | warning | ending processes (`taskkill`, `Stop-Process`) | `closeApplications` |

The lint tokenizes the script file as you wrote it (not the modules it imports) and only looks at function calls (`copyFileSync(...)`,
`RegSetValueEx(...)`) and at the contents of string and template literals (`"reg add HKLM\\..."`,
`"sc create ..."`, `"settings.ini"`). Comments, variable names and regular expressions are ignored,
so `const copy = ...` or a comment about moving files does not trigger a rule. It is still a
heuristic: a log message that quotes a command can match. A warning never fails the build.

## Stability

From v1.0.0 the codes are stable:

- A code keeps its meaning. A message or its fix text may be reworded.
- A code is never reused. When a check is removed, its code stays unused and is listed as retired
  below.
- New checks get new codes in the range of their stage.
- A warning becomes an error, or an error becomes a warning, only in a new major version.
- The codes of macOS packages are stable from v1.3.0.
- The codes of Linux packages are [experimental](compatibility.md#experimental): their meaning and severity may change in a minor
  version. They are not reused either. So are those of reading `.pkg`, `.dmg`, `.deb` and `.rpm` files: `KOMPOU6020`, `KOMPOU6021` and
  `KOMPOU8005`–`8016`.

The ctest `diagnostics.coverage` keeps this list, the code and the tests in step: every code that
Kompou reports is listed here, every code listed here is reported by Kompou, and every code has a
test (or a reason in `tests/diagnostics-untested.txt`).

## All codes

### Process and environment (`KOMPOU0001`–`0099`)

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU0001` | error | a pipe to a child process could not be created (out of system resources) |
| `KOMPOU0002` | error | a program such as esbuild could not be started |
| `KOMPOU0003` | error | `--target` is not `msi`, `pkg`, `dmg`, `deb` or `rpm` (`build`, `init`), or not `msi` or `pkg` (`stage`) |
| `KOMPOU0004` | error | an option of Windows Installer packages (`--validate`, `--cub`, `--baseline`, `--dump-tables`, `--cahost`) with `--target pkg`, `dmg`, `deb` or `rpm`; `--staging` or `--payload` with `deb` or `rpm`, or `--signing` or `--dry-run` with `deb` ([linux.md](linux.md#signing)) |
| `KOMPOU0005` | error | `--target pkg` or `dmg`, `stage --target pkg`, or `sign --stage pkg` in a kompou built without the macOS targets (`KOMPOU_MACOS_TARGETS=OFF`, [macos.md](macos.md#a-kompou-without-the-macos-targets)); `import` or `diff` of a `.pkg` or `.dmg` in one built without this experimental import, such as the released one ([macos.md](macos.md#enabling-the-import)); `--target deb` or `rpm`, `sign --stage rpm`, or `import` of a `.deb` or `.rpm` in one built without the experimental Linux targets, such as the released one ([linux.md](linux.md#enabling-the-linux-targets)) |

### Reading the definition (`KOMPOU0100`–`0199`)

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU0100` | error | a `.json` definition is not valid JSON, or repeats a key in one object |
| `KOMPOU0101` | error | an object, an object keyed by id or an array was expected |
| `KOMPOU0102` | error | unknown key (with the closest known key, or the list of keys) |
| `KOMPOU0103` | error | a required key is missing |
| `KOMPOU0104` | error | a value has the wrong type (string, boolean, integer, list of strings) |
| `KOMPOU0105` | error | a value is not one of the allowed values |
| `KOMPOU0110` | error | `product` is missing |
| `KOMPOU0111` | error | a value in `properties` is not a string or an integer |
| `KOMPOU0112` | error | an entry of `icons` or `binaries` is not a file path |
| `KOMPOU0113` | error | an entry of `sequences` is not an array |
| `KOMPOU0120` | error | `product.upgradeCode` is not a GUID |
| `KOMPOU0121` | error | `product.productCode` is not a GUID |
| `KOMPOU0130` | error | a registry key type (`createKey`, …) has a `name` or `value` |
| `KOMPOU0131` | error | a registry value has no `value` |
| `KOMPOU0132` | error | an `integer` registry value is not a number |
| `KOMPOU0133` | error | a `binary` registry value is not hex digits |
| `KOMPOU0140` | error | a sequence entry needs exactly one of `after`, `before` or `sequence` |
| `KOMPOU0141` | error | a task trigger needs exactly one of `daily`, `weekly`, `logon` or `boot` |
| `KOMPOU0150` | error | `columns` of a table is not an object |
| `KOMPOU0151` | error | the rows of a table are not an array |
| `KOMPOU0152` | error | a row is not an object of column: value |
| `KOMPOU0153` | error | a cell is not a string, an integer, null or `{ file }` |
| `KOMPOU0160` | error | a COM class `clsid` is not a GUID |
| `KOMPOU0161` | error | a type library `libId` is not a GUID |
| `KOMPOU0162` | error | a type library `version` is not `major.minor` |
| `KOMPOU0170` | error | a search needs exactly one of `registry`, `directory` or `file` |

### Compiling and evaluating (`KOMPOU0200`–`0299`)

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU0200` | error | the definition or a script file was not found |
| `KOMPOU0201` | error | esbuild could not compile a file (with file:line:column) |
| `KOMPOU0202` | error | evaluating the definition failed (an exception in installer.ts, such as a folder that `importDirectory` cannot find) |
| `KOMPOU0203` | error | esbuild was not found |
| `KOMPOU0204` | error | the definition is not a `.ts`, `.js` or `.json` file |
| `KOMPOU0205` | error | the definition did not evaluate to an object (no `export default defineProduct(...)`) |
| `KOMPOU0206` | warning | a renamed function such as `harvestDirectory` (now `importDirectory`) |
| `KOMPOU0207` | warning | `importDirectory` found `kompou-out`, the folder of the packages that kompou-gui builds: its files are left out, or the import is of that folder itself |
| `KOMPOU0211` | error | the deferred scripts or the native action settings could not be embedded in the CA host |
| `KOMPOU0212` | error | the `--cahost` DLL is too old for deferred script actions or native actions |

### Cultures and strings files (`KOMPOU0300`–`0399`)

See also [localization.md](localization.md#diagnostics).

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU0300` | error | `loc()` is used but there is no strings file for the culture |
| `KOMPOU0301` | error | a `loc()` id is not in the strings file (with the closest id) |
| `KOMPOU0302` | error | a strings file is not valid, or cannot be written (`kompou strings`) |
| `KOMPOU0303` | error | unknown culture |
| `KOMPOU0304` | error | the culture has no ANSI code page; set `product.codepage` |
| `KOMPOU0305` | error | a `loc()` text cannot be written in the code page |
| `KOMPOU0306` | error | a strings file has an unknown key, or is for another culture |
| `KOMPOU0307` | warning | `product.language` or `product.codepage` differ from `--culture` |

### Code signing (`KOMPOU0400`–`0499`)

See [signing.md](signing.md).

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU0400` | error | `signing.json` was not found or is not valid JSON, or the package of `kompou sign --stage pkg` or `rpm` was not found |
| `KOMPOU0401` | error | `signing.json` has an unknown key (with the closest key) |
| `KOMPOU0402` | error | `signing.json` holds a secret (a `password`, `token`, ... key), or an `...Env` key holds something that is not a variable name |
| `KOMPOU0403` | error | a value in `signing.json` has the wrong type, or the signer and the keystore type do not go together; for macOS packages, a Developer ID certificate or `notarization` that the signer cannot use, notarization without both certificates or without timestamps, a `.pkg` to sign without `developerIdInstaller`; for the `gpg` signer, no `gpg` section, or a `timestamp` or `keystore` that it does not use |
| `KOMPOU0404` | error | `signing.json` gives no timestamp servers (`"timestamp": "none"` must be explicit) |
| `KOMPOU0405` | warning | `"timestamp": "none"`: the signatures get no timestamp (test builds only) |
| `KOMPOU0406` | error | an environment variable named in `signing.json` is not set |
| `KOMPOU0407` | error | the signing tool, Java, the jsign jar, the PFX, the `.p12`, the dlib or the folder of the GPG keyring was not found, the tool could not be started, or the `apple` signer runs on a machine that is not a Mac |
| `KOMPOU0408` | error | the signing tool is a `.bat` or `.cmd` file (Windows would run it through cmd.exe) |
| `KOMPOU0409` | error | the signing tool failed (exit code not 0) |
| `KOMPOU0410` | error | adding the timestamp failed with every server |
| `KOMPOU0411` | error | a command template has an unknown placeholder, or lacks `{file}`/`{files}` or `{timestampUrl}` |
| `KOMPOU0412` | error | a file is not signed after signing, or the finished package contains a file that was to be signed unsigned |
| `KOMPOU0413` | error | the `verify` command of `signing.json` rejected a signed file |
| `KOMPOU0414` | error | `signing.include` names a file that is neither a PE file nor a script (in a macOS package: neither a Mach-O file nor a bundle) |
| `KOMPOU0415` | warning | `alreadySigned: "replace"` keeps the signature of a kernel-mode driver |
| `KOMPOU0416` | warning | a PE file to sign has data after its last section (self-extracting or packed programs) |
| `KOMPOU0417` | error | the staging folder is not empty and not a staging folder, or cannot be written; or its plan or a link in it leads outside the folder |
| `KOMPOU0418` | error | the staging folder does not match the definition (a file was added or removed, or its source changed after staging, or a symbolic link of a bundle is gone), or it was made for the other target (`.msi` or `.pkg`) |
| `KOMPOU0419` | error | the package is built with `--payload` before `kompou sign --stage payload` |
| `KOMPOU0420` | error | the signer certificate of an external cabinet could not be read, or could not be recorded in the package |
| `KOMPOU0421` | error | the signer cannot sign this kind of file or this target (jsign and signtool sign Windows files, rcodesign and apple macOS code and packages, quill Mach-O files only, gpg `.rpm` packages), cannot notarize, `alreadySigned: "append"` meets signed macOS code, or the `.pkg` or `.rpm` to sign is signed already |
| `KOMPOU0422` | error | notarization failed: Apple rejected the package, or submitting, waiting or stapling failed |
| `KOMPOU0423` | warning | a macOS package that is not ready for release: its code is signed ad hoc, the `.pkg` is not signed (no `developerIdInstaller`), or it is signed but not notarized |
| `KOMPOU0424` | warning | a `signing.include` or `signing.exclude` pattern matches no file |
| `KOMPOU0425` | warning | signtool gets the PFX password on its command line |
| `KOMPOU0426` | warning | macOS code had entitlements and lost them when it was signed ([signing.md](signing.md#entitlements)) |
| `KOMPOU0427` | error | an external cabinet of the package to sign is not a file in the package's folder (its name leads elsewhere, or it is a link) |
| `KOMPOU0428` | error | the file to sign is not an `.rpm`, or it is damaged |
| `KOMPOU0429` | error | gpg made a signature that rpm cannot read: not of version 4, with SHA-1 or MD5, with an unknown algorithm, or more than one ([linux.md](linux.md#signing)) |

### Product, directories, features and components (`KOMPOU1000`–`1099`)

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU1001` | error | `product.name` or `product.manufacturer` is empty |
| `KOMPOU1002` | error | `product.version` is not a Windows Installer version |
| `KOMPOU1003` | warning | the fourth version field is ignored when versions are compared |
| `KOMPOU1004` | error | `product.upgradeCode` is not a GUID |
| `KOMPOU1005` | error | `properties` sets a property derived from `product` (ProductName, …) |
| `KOMPOU1006` | error | `properties` sets SecureCustomProperties (use `secureProperties`) |
| `KOMPOU1007` | error | a secure property is not a public (UPPERCASE) property |
| `KOMPOU1008` | error | a property has an empty value |
| `KOMPOU1009` | error | `properties` sets MsiHiddenProperties (use `hiddenProperties`) |
| `KOMPOU1010` | error | a directory id is not an identifier |
| `KOMPOU1011` | error | a standard folder is redefined |
| `KOMPOU1012` | error | a directory is defined twice |
| `KOMPOU1013` | error | the parent of a directory does not exist, or is a macOS folder in a `.msi` build |
| `KOMPOU1014` | error | a directory is its own ancestor |
| `KOMPOU1015` | error | a directory name is not a valid folder name |
| `KOMPOU1016` | error | an x86 package uses a 64-bit folder |
| `KOMPOU1020` | error | a feature id is not an identifier of at most 38 characters (a `.pkg` has no limit of the length) |
| `KOMPOU1021` | error | a feature is defined twice |
| `KOMPOU1022` | error | the parent of a feature does not exist |
| `KOMPOU1023` | error | `configurableDirectory` is not one of your directories with an UPPERCASE id |
| `KOMPOU1024` | error | `display` is not `expand`, `collapse` or `hidden` |
| `KOMPOU1025` | error | a feature condition level is out of range |
| `KOMPOU1026` | error | a feature has two conditions for one level |
| `KOMPOU1027` | warning | a level-0 condition is still true on maintenance and uninstall |
| `KOMPOU1030` | error | there are components but no features |
| `KOMPOU1031` | error | a component id is not an identifier |
| `KOMPOU1032` | error | a component is defined twice |
| `KOMPOU1033` | error | the directory of a component does not exist, or is a macOS folder in a `.msi` build |
| `KOMPOU1034` | error | a component is not part of any feature |
| `KOMPOU1035` | error | a feature of a component does not exist |
| `KOMPOU1036` | error | a component marks more than one key path |
| `KOMPOU1037` | error | a component has several files but no key path |
| `KOMPOU1038` | error | a component has several registry values but no key path |
| `KOMPOU1039` | error | a `win64` component in an x86 package |
| `KOMPOU1040` | error | a component in a per-user folder needs a HKCU registry value as key path |
| `KOMPOU1041` | error | a component `guid` is not a GUID |
| `KOMPOU1042` | error | two components have the same GUID |
| `KOMPOU1043` | error | a source file was not found |
| `KOMPOU1044` | error | an installed file name is not valid |
| `KOMPOU1045` | error | a file is larger than 2 GB |
| `KOMPOU1046` | warning | a shared component (`sharedDllRefCount`) without an explicit `guid` |
| `KOMPOU1050` | error | a registry key is empty or starts or ends with `\` |
| `KOMPOU1051` | error | a registry key without a value cannot be a key path |
| `KOMPOU1052` | error | a `removeRegistry` name is `-`, `+` or `*` |
| `KOMPOU1060` | error | the directory of a shortcut does not exist, or is a macOS folder |
| `KOMPOU1061` | error | the target file of a shortcut does not exist |
| `KOMPOU1062` | error | a shortcut has no target |
| `KOMPOU1070` | error | the directory of a `removeFiles` entry does not exist |
| `KOMPOU1071` | error | the directory of a `createFolders` or `duplicateFiles` entry does not exist, or is a macOS folder in a `.msi` build |
| `KOMPOU1080` | error | an icon file was not found |
| `KOMPOU1081` | warning | an icon id does not end in `.ico`, `.exe` or `.dll` |
| `KOMPOU1082` | error | `arp.icon` is not defined under `icons` |
| `KOMPOU1083` | error | the icon of a shortcut is not defined under `icons` |
| `KOMPOU1084` | error | a binary file was not found |
| `KOMPOU1090` | error | unknown `majorUpgrade.schedule` |
| `KOMPOU1091` | error | a launch condition needs both `condition` and `message` |

### Files, services, .ini files, file types, COM, searches, permissions, fonts, type libraries (`KOMPOU1100`–`1199`)

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU1100` | error | a file id is not an identifier |
| `KOMPOU1101` | error | a file id is used twice |
| `KOMPOU1110` | error | a component installs a service but its key path is not a file |
| `KOMPOU1111` | error | a per-user package installs a service |
| `KOMPOU1120` | error | the directory of an .ini entry does not exist |
| `KOMPOU1121` | error | the .ini file name is not valid |
| `KOMPOU1130` | error | a component registers a file extension but its key path is not a file |
| `KOMPOU1131` | error | a file extension is not valid |
| `KOMPOU1132` | error | a ProgId is defined twice |
| `KOMPOU1133` | error | the icon of a file extension is not defined under `icons` |
| `KOMPOU1134` | error | a file extension is registered twice |
| `KOMPOU1135` | error | `description` or `icon` of a file extension without a `progId` |
| `KOMPOU1140` | error | a component registers a COM class but its key path is not a file |
| `KOMPOU1141` | error | the icon of a COM class is not defined under `icons` |
| `KOMPOU1142` | error | `versionIndependentProgId` without `progId` |
| `KOMPOU1143` | error | `threadingModel` on a class that is not `inprocServer32` |
| `KOMPOU1150` | error | a search property is not a public (UPPERCASE) property |
| `KOMPOU1151` | error | a search registry key is empty or starts or ends with `\` |
| `KOMPOU1170` | error | `permissions` is not a valid security descriptor (SDDL) |
| `KOMPOU1171` | warning | a protected access list gives SYSTEM no access |
| `KOMPOU1172` | warning | users may change a registry key, and also the keys above it that Windows Installer has to create |
| `KOMPOU1173` | warning | users may change a registry key below the key of a company that every new Windows has (Microsoft, Intel, Google), which may not be your own |
| `KOMPOU1174` | warning | users may change a registry key where administrators set policies (`Software\Policies`, `Software\Microsoft\Windows\CurrentVersion\Policies`), in HKLM or HKCU |
| `KOMPOU1180` | error | a font is not installed into FontsFolder |
| `KOMPOU1181` | error | a per-user package installs a font |
| `KOMPOU1182` | error | a component registers a type library but its key path is not a file |
| `KOMPOU1183` | error | a type library is registered twice for one language |
| `KOMPOU1184` | error | the `helpDirectory` of a type library does not exist |
| `KOMPOU1190` | error | the file of a `duplicateFiles` entry does not exist |
| `KOMPOU1191` | error | a copy would replace the file itself |
| `KOMPOU1192` | error | a folder of `duplicateFiles` / `moveFiles` is neither a directory nor a property |
| `KOMPOU1193` | error | `destName` with a wildcard `sourceName` |

### Installer dialogs (`KOMPOU1200`–`1299`)

See also [ui.md](ui.md#diagnostics).

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU1201` | error | the directory the user may change is unknown or not defined |
| `KOMPOU1202` | error | the directory the user may change does not have an UPPERCASE id |
| `KOMPOU1203` | error | the `scope` dialogs need `product.scope: "perUserOrMachine"` |
| `KOMPOU1204` | error | with the `scope` dialogs, the install directory must be below Program Files |
| `KOMPOU1205` | error | unknown text id in `ui.strings` or the strings file (with the closest id) |
| `KOMPOU1206` | error | a dialog text cannot be written in the database code page |
| `KOMPOU1207` | error | the `ui.launch` file is not installed by the package |
| `KOMPOU1208` | error | the license file was not found or is not usable |
| `KOMPOU1209` | error | `bannerBitmap` or `dialogBitmap` is not a .bmp file |
| `KOMPOU1210` | error | `ui.language` was removed; the culture of the build decides |
| `KOMPOU1211` | error | dialog texts are missing for the culture |
| `KOMPOU1212` | warning | a renamed dialog set or text id |
| `KOMPOU1213` | error | a page of `ui.pages` has an invalid id or follows a page it cannot follow |
| `KOMPOU1214` | error | a control of `ui.pages` has an invalid property or choice |
| `KOMPOU1215` | error | the controls of a page do not fit |
| `KOMPOU1220` | warning | the first control of a dialog is created hidden |
| `KOMPOU1221` | warning | a bitmap paints over a control |
| `KOMPOU1222` | warning | a text does not fit its control |
| `KOMPOU1223` | warning | a transparent text over a bitmap has no colour of its own (contrast themes) |

### Custom actions (`KOMPOU1300`–`1399`)

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU1300` | error | the custom action host DLL for the platform is not available |
| `KOMPOU1301` | error | a custom action id is not an identifier of at most 60 characters |
| `KOMPOU1302` | error | a custom action is defined twice |
| `KOMPOU1303` | error | unknown `execute` |
| `KOMPOU1304` | error | `impersonate: false` on an immediate action |
| `KOMPOU1305` | warning | `data` on an immediate action |
| `KOMPOU1306` | warning | a custom action is never scheduled |
| `KOMPOU1307` | error | a deferred action outside InstallExecuteSequence |
| `KOMPOU1308` | error | a custom action `sequence` without `after`, `before` or `sequence` |
| `KOMPOU1309` | error | a deferred action outside InstallInitialize … InstallFinalize |
| `KOMPOU1310` | warning | `hideData` on an immediate action |

### Sequences (`KOMPOU1400`–`1499`)

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU1401` | error | an action is scheduled twice in one sequence table |
| `KOMPOU1402` | error | two actions have the same sequence number |
| `KOMPOU1403` | error | the anchor action is not in the sequence (lists the valid ones) |
| `KOMPOU1404` | error | no free sequence number next to the anchor |
| `KOMPOU1405` | error | unknown sequence table |
| `KOMPOU1406` | error | a `sequences` entry without `after`, `before` or `sequence` |

### Media (`KOMPOU1500`–`1599`)

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU1500` | error | unknown `media.compression` |
| `KOMPOU1501` | error | the cabinet name is not an 8.3 name |
| `KOMPOU1502` | error | `maxCabinetSize` is not 1–2047 |
| `KOMPOU1503` | error | `maxCabinetFiles` is not 1–65535 |
| `KOMPOU1504` | warning | cabinet settings with `layout: "uncompressed"` |
| `KOMPOU1505` | error | more than 32767 cabinets |

### Firewall rules, configuration edits, scheduled tasks, closeApplications (`KOMPOU1600`–`1699`)

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU1600` | error | an `id` is not an identifier of at most 50 characters |
| `KOMPOU1601` | error | an `id` is used twice |
| `KOMPOU1602` | error | a firewall rule without `program` or `port` |
| `KOMPOU1603` | error | a port with protocol `any` |
| `KOMPOU1604` | error | a firewall rule in a per-user package |
| `KOMPOU1610` | error | a JSON pointer without a leading `/`, or an empty XPath |
| `KOMPOU1611` | error | a `type: "json"` value that is not JSON |
| `KOMPOU1620` | error | a task as LocalSystem, a service account or all users in a per-user package |
| `KOMPOU1621` | error | a task without triggers |
| `KOMPOU1622` | error | a trigger time that is not `HH:MM` |
| `KOMPOU1623` | error | `repeat`, `delay` or `timeLimit` is not an ISO 8601 duration |
| `KOMPOU1624` | error | `every` is not 1–365, or `days` is empty or has an unknown day |
| `KOMPOU1625` | error | a boot trigger on a task for the installing user |
| `KOMPOU1630` | error | a `closeApplications` entry with an empty `target` |

### macOS packages (`KOMPOU1700`–`1799`)

Reported by `kompou build --target pkg` and `--target dmg` ([macos.md](macos.md)). The rules that a .msi has too
keep their codes there: `KOMPOU1011` (a macOS folder is redefined), `KOMPOU1013`, `KOMPOU1014`, `KOMPOU1015`
(directories), `KOMPOU1022` (features), `KOMPOU1030`, `KOMPOU1033`, `KOMPOU1034`, `KOMPOU1035` (components),
`KOMPOU1043` (a source file was not found) and `KOMPOU1071` (`createFolders`).

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU1700` | error | `macos.pkg.identifier` is missing |
| `KOMPOU1701` | error | `macos.pkg.identifier` is not a reverse-DNS identifier (`com.example.product`) |
| `KOMPOU1702` | error | a key of `macos.pkg.installLocations` is not a macOS folder |
| `KOMPOU1703` | error | a path of `macos.pkg.installLocations` is not an absolute macOS path |
| `KOMPOU1704` | error | a folder of Windows (`ProgramFiles64Folder`, …) is used where a macOS folder is needed |
| `KOMPOU1705` | error | a Windows-only declaration (registry values, services, custom actions, conditions, …) |
| `KOMPOU1706` | error | a declaration that the macOS targets do not support yet (`duplicateFiles`, `configurableDirectory`) |
| `KOMPOU1707` | error | `macos.pkg.minimumSystemVersion` is not a macOS version |
| `KOMPOU1708` | error | a folder of the whole computer (`MacLaunchDaemonsFolder`, `MacUsrLocalBinFolder`) in a per-user package |
| `KOMPOU1709` | error | a file of `macos.pkg` or `macos.dmg` (a page, a picture, a script) was not found, or an `.rtfd` page has no `TXT.rtf` |
| `KOMPOU1710` | error | two features (or a feature and a script of `macos.pkg`) would have the same package identifier: ids that differ only in case, or `preinstall` / `postinstall` / `uninstaller`, or an entry of `macos.pkg.packageIdentifiers` that another package has. Also two features whose ids differ only in `.` and `_`, which the installer of macOS takes for one choice |
| `KOMPOU1711` | error | a symbolic link points to something that the package of its feature does not install or that has another name there in upper and lower case, has an absolute path, or points to a folder that it is in; or a framework has a file in the place of its link `Versions/Current` ([macos.md](macos.md#features-components-and-files)) |
| `KOMPOU1712` | error | `macos.pkg.preinstall`, `postinstall` or `uninstaller.script` has Windows line endings (CR LF) |
| `KOMPOU1713` | warning | there is a `macos.pkg.postinstall`, but no `uninstaller.script` that undoes what it does |
| `KOMPOU1714` | error | an entry of `macos.pkg.previousFeatures` is not a feature id, is a feature of this definition or is listed twice, or it names a feature that does not exist or has no components |
| `KOMPOU1715` | warning | a file is in the place of a symbolic link: a text file that Git wrote instead of the link (a `.dylib` or `.so`, or in a framework), or a folder `Versions/Current` of a framework, which a tool copied without its links ([macos.md](macos.md#features-components-and-files)) |
| `KOMPOU1716` | error | the version of a macOS package (`macos.pkg.version`, else `product.version`) is not one to four numbers separated by `.` |
| `KOMPOU1717` | error | a culture is listed twice in `macos.pkg.cultures` |
| `KOMPOU1718` | error | a `loc()` text changes what a package with several languages installs: a directory, a component, an identifier or a script ([macos.md](macos.md#several-languages)) |
| `KOMPOU1719` | error | a page of the installer or its background has files of different types in the languages of `macos.pkg.cultures`, or none in some |
| `KOMPOU1720` | warning | an `.html` page of the installer has an `<img>`, which Installer does not show ([macos.md](macos.md#pages-and-pictures)) |
| `KOMPOU1721` | error | an entry of `macos.pkg.packageIdentifiers` names no feature with components and none of `previousFeatures`, or is not an identifier that Kompou writes ([macos.md](macos.md#packages-of-another-tool)) |

### Linux packages (`KOMPOU1800`–`1899`)

Reported by `kompou build --target deb` and `rpm` ([linux.md](linux.md)). The rules that a .msi has too keep their codes there:
`KOMPOU1011` (a Linux folder is redefined), `KOMPOU1013`, `KOMPOU1014`, `KOMPOU1015` (directories), `KOMPOU1022` (features),
`KOMPOU1030`, `KOMPOU1033`, `KOMPOU1034`, `KOMPOU1035` (components), `KOMPOU1043` (a source file was not found) and `KOMPOU1071`
(`createFolders`).

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU1800` | error | `linux.packageName` is missing |
| `KOMPOU1801` | error | `linux.packageName` is not a package name (two or more lowercase letters, digits, `+`, `-` and `.`) |
| `KOMPOU1802` | error | the version of a Linux package (`linux.version`, else `product.version`) does not start with a digit or has other characters than letters, digits, `.`, `+` and `~` |
| `KOMPOU1803` | error | `linux.maintainer` is missing or is not `Name <address>` |
| `KOMPOU1804` | error | a folder of Windows or macOS (`ProgramFiles64Folder`, `MacApplicationsFolder`, …) is used where a Linux folder is needed |
| `KOMPOU1805` | error | a Windows-only declaration (registry values, services, custom actions, conditions, …) |
| `KOMPOU1806` | error | a declaration that the Linux targets do not support (`duplicateFiles`, `configurableDirectory`) |
| `KOMPOU1807` | error | `product.scope` is `perUser`: a Linux package installs for the whole computer |
| `KOMPOU1808` | error | a script of the `linux` section was not found |
| `KOMPOU1809` | error | a script of the `linux` section has Windows line endings (CR LF) or does not start with `#!/bin/sh` |
| `KOMPOU1810` | error | a path of `linux.links` is not absolute, or a symbolic link leads to something that the package does not have |
| `KOMPOU1811` | error | an entry of `linux.configFiles` is not a file of the package |
| `KOMPOU1812` | error | an entry of `linux.deb.depends`, `recommends`, `conflicts` or `replaces`, or of `linux.rpm.requires`, `recommends`, `conflicts` or `obsoletes`, does not name a package as the format writes it |
| `KOMPOU1813` | warning | a feature that is not installed by default (`level`) is installed: a Linux package has the files of all features |
| `KOMPOU1814` | warning | a program or library is for another processor than the package (`product.platform`) |
| `KOMPOU1815` | warning | the programs load libraries that the package does not have, and `linux.deb.depends` is empty (`--target deb`; [linux.md](linux.md#dependencies)) |
| `KOMPOU1816` | error | `linux.summary`, `linux.homepage` or `linux.rpm.license` has a line break, or `linux.deb.section` is not a section |
| `KOMPOU1817` | error | `linux.rpm.license` is missing (`--target rpm`) |
| `KOMPOU1818` | warning | an `.rpm` has the same name in `/usr/sbin` and `/usr/bin` (or in `/usr/local/sbin` and `/usr/local/bin`), which Fedora 42 and later refuse to install (`--target rpm`; [linux.md](linux.md#folders)) |
| `KOMPOU1819` | error | `linux.epoch` is not a whole number from 0 to 2147483647, or `linux.revision` has other characters than letters, digits, `.`, `+` and `~` (in an `.rpm` also `_` and `^`) |
| `KOMPOU1820` | error | `linux.modes` has permissions that are not three or four octal digits, or the path of something that is not a file or folder of the package: a link, a folder of the system, or a path that the package does not have ([linux.md](linux.md#permissions)) |

### Table rows (`KOMPOU2000`–`2099`)

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU2001` | error | internal: a table that is not in the schema |
| `KOMPOU2002` | error | a NOT NULL column has no value |
| `KOMPOU2003` | error | a cell has the wrong type for its column |
| `KOMPOU2004` | error | a value does not fit a 16-bit column |
| `KOMPOU2005` | error | a string is longer than its column allows |
| `KOMPOU2006` | error | a primary key is used twice |
| `KOMPOU2007` | error | a foreign key refers to a row that does not exist |
| `KOMPOU2010` | error | `columns` declared for a standard table |
| `KOMPOU2011` | error | a table in `tables` is not a standard table and has no `columns` |
| `KOMPOU2012` | error | a custom table name is not an identifier of at most 31 characters |
| `KOMPOU2013` | error | a column type is not in IDT notation (`s72`, `I2`, …) |
| `KOMPOU2014` | error | a row has a column that the table does not have |
| `KOMPOU2015` | error | an integer does not fit in 32 bits |
| `KOMPOU2016` | error | the file of a binary cell was not found |

### Writing the database (`KOMPOU3000`–`3099`)

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU3000` | error | a Windows Installer database call failed |
| `KOMPOU3001` | error | a text cannot be written in the database code page (set `product.codepage`) |
| `KOMPOU3002` | error | Windows Installer refused a row |
| `KOMPOU3003` | error | reading a package: its tables have more than 256 MB of text, which a package of a few KB can be made to have |

### Cabinets and files next to the package (`KOMPOU4000`–`4099`)

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU4001` | error | more than 65535 files in one cabinet |
| `KOMPOU4002` | error | the cabinet path is too long |
| `KOMPOU4003` | error | the cabinet library could not start |
| `KOMPOU4004` | error | a file could not be added to a cabinet |
| `KOMPOU4005` | error | a cabinet could not be written |
| `KOMPOU4006` | error | the embedded cabinets exceed 2 GB (use `layout: "external"`) |
| `KOMPOU4007` | error | a cabinet, a file next to the package, or a `--dump-tables` / `--dump-ir` file could not be written |

### Writing macOS packages (`KOMPOU4100`–`4199`)

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU4101` | error | a file of 8 GiB or more, which a `.pkg` cannot carry |
| `KOMPOU4102` | error | two files, or a file and a folder, install to the same path in one package, or to paths that are the same to a Mac: they differ only in upper and lower case or in how a letter with an accent is written |
| `KOMPOU4103` | error | the `.pkg` could not be written (a source file cannot be read, the output folder cannot be made or is not writable) |
| `KOMPOU4104` | error | `SOURCE_DATE_EPOCH` is not a number of seconds since 1970 |
| `KOMPOU4105` | error | the `.dmg` could not be written (a file for the volume cannot be read, the output folder is missing or not writable) |
| `KOMPOU4106` | error | a name on the disk image is empty or longer than 255 UTF-16 code units (`macos.dmg.volumeName`, `product.name`, the picture of `macos.dmg.background`) |
| `KOMPOU4107` | warning | two features install different files, or a file and a folder, to the same path, or to paths that are the same to a Mac |

### Writing Linux packages (`KOMPOU4200`–`4299`)

A `SOURCE_DATE_EPOCH` that is not a number is `KOMPOU4104` here too.

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU4201` | error | a file that the package cannot carry: of 8 GiB or more in a `.deb`, of 4 GiB or more in an `.rpm` |
| `KOMPOU4202` | error | two files, or a file and a folder, install to the same path |
| `KOMPOU4203` | error | the package could not be written (a source file cannot be read, the output folder cannot be made or is not writable) |

### ICE validation setup (`KOMPOU5000`–`5099`)

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU5001` | error | the `--cub` file was not found |
| `KOMPOU5002` | error | darice.cub was not found (install the Windows SDK or set `KOMPOU_CUB`) |
| `KOMPOU5004` | error | the package brings ICE checks of its own (a table `_ICE…`, or a custom action or binary named like one of the `.cub`), which validation would run |

On macOS and Linux, `kompou validate` and `kompou build --validate` stop with the error `KOMPOU5003`: ICE validation
needs Windows Installer ([platforms.md](platforms.md)). It is not in the table because only those builds report it.

### Upgrade checks (`KOMPOU6000`–`6099`)

`kompou diff` and `kompou build --baseline`; see also [cli.md](cli.md#diff).

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU6001` | warning | the UpgradeCode changed |
| `KOMPOU6002` | warning | the version is lower than the baseline |
| `KOMPOU6003` | warning | the version equals the baseline (in the first three fields) |
| `KOMPOU6004` | warning | the version changed but the ProductCode did not |
| `KOMPOU6010` | error | a component GUID now describes another key path |
| `KOMPOU6011` | warning | a key path has a new component GUID |
| `KOMPOU6012` | warning | a file version went down |
| `KOMPOU6020` | error | `kompou diff`: a `.pkg`, `.deb` or `.rpm` cannot be read, or the files are disk images, which are not compared |
| `KOMPOU6021` | error | `kompou diff`: the two files are not packages of the same kind (a `.msi` and a `.pkg`, or a `.deb` and an `.rpm`) |

### `kompou preview` (`KOMPOU7000`–`7099`)

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU7001` | error | the package has no dialogs |
| `KOMPOU7002` | error | unknown `--dialog` |
| `KOMPOU7003` | error | `--dpi` is out of range |
| `KOMPOU7004` | error | a file of the preview cannot be written, or is a link, or the name of a dialog is not one of a file (`..`, `/`, `\`, `:`, a device of Windows such as `NUL`) |

### `kompou import` (`KOMPOU8000`–`8099`)

See also [cli.md](cli.md#import).

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU8001` | error | the file cannot be read as a package, or the files of a `.pkg`, `.deb` or `.rpm` are far larger than it, or have a path or link that leads elsewhere, or no definition can build a `.deb` or `.rpm` like it, which is for another processor for one ([linux.md](linux.md#importing-a-package-of-another-tool)) |
| `KOMPOU8002` | error | the definition exists (use `--force`) |
| `KOMPOU8003` | warning | files could not be extracted, the package names files outside of its own folder or links, which are not read, or its files are far larger than the package |
| `KOMPOU8004` | error | a file or folder of the output cannot be written, or would be outside of the output folder (through `..` in a name, a link, or a name that Windows takes as a path or a device, or does not allow), or two files of the package are the same file on this disk |
| `KOMPOU8005` | error | the package installs no files that a definition can have: a `.pkg` has only scripts, or names packages that are not in the file; a `.deb` or `.rpm` has them outside of the [folders](linux.md#folders) of a definition |
| `KOMPOU8006` | error | the `.dmg` holds no installer package (an application to drag into a folder, for one) |
| `KOMPOU8007` | warning | the uninstaller of the `.pkg` was not found, cannot be read or is that of another product: the definition gets the default one |
| `KOMPOU8008` | error | the `.pkg` is the uninstaller of a product: import its installer package |
| `KOMPOU8009` | warning | a symbolic link of the package cannot be made in the output folder |
| `KOMPOU8010` | error | the disk image cannot be read: APFS, compressed other than with zlib, encrypted, or damaged |
| `KOMPOU8011` | warning | the scripts of a package of another tool are in `macos/scripts/` (`.pkg`) or `linux/scripts/` (`.deb`, `.rpm`), and the definition does not run them |
| `KOMPOU8012` | warning | items of a package of another tool are left out: special files, files at the root of the disk (`.pkg`) or outside of the folders of a definition (`.deb`, `.rpm`), links to something that is not in the same package |
| `KOMPOU8013` | warning | a `.pkg` of another tool names packages that are not in the file |
| `KOMPOU8014` | warning | packages of a `.pkg` of another tool get another version: they have different ones, or one that is not one to four numbers, and a definition has one for all; or a `.deb` or `.rpm` gets another name, version or processor, because a definition cannot have that of the original |
| `KOMPOU8015` | warning | relations and other properties of a `.deb` or `.rpm` of another tool have no key in a definition, and are left out |
| `KOMPOU8016` | warning | files of a `.deb` or `.rpm` of another tool have owners or capabilities, which a definition does not have |

### Internal errors (`KOMPOU9000`–`9099`)

Please report them with the command line and the definition.

| Code | Severity | Meaning |
| ---- | -------- | ------- |
| `KOMPOU9000` | error | an unexpected error |
| `KOMPOU9001` | error | Kompou wrote a column that its table does not have |

### Retired codes

| Code | Was | Retired in |
| ---- | --- | ---------- |
| `KOMPOU0210` | the `--sign-command` failed | 0.13.0: `--sign-command` was replaced by `--signing` (`KOMPOU0400`–`0499`) |
| `KOMPOU4100` | writing a `.dmg` is not implemented yet | never released: `--target dmg` writes disk images |
