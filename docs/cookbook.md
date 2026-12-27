# Cookbook

Recipes for Windows Installer packages (.msi) of common products. For macOS packages see
[macos.md](macos.md) and the [examples](../examples/README.md). Each recipe is a complete definition in
[cookbook/](cookbook/) that builds with 0 ICE errors and 0 warnings (the test suite builds all of them):

```console
> kompou build docs/cookbook/service-product.ts -o out/service.msi --validate
> kompou inspect out/service.msi
```

The recipes install placeholder files from [samples/payload/](samples/payload/), and the desktop
application, the service and the COM server install small real programs that the test suite builds
(`sample-app.exe`, `sample-service.exe`, `sample-com-server.dll` in `build\x64\tests\Release`; set
`SAMPLE_BIN_DIR` to that folder). Replace them with your program. Every key is described in
[definition.md](definition.md).

| Recipe | Definition | What it shows |
| ------ | ---------- | ------------- |
| [Desktop application](#desktop-application) * | [desktop-app.ts](cookbook/desktop-app.ts) | Start menu and desktop shortcuts, a file type, wizard with license and folder, "Launch" on the last page |
| [Service product](#service-product) * | [service-product.ts](cookbook/service-product.ts) | A Windows service with its account and permissions, a protected data folder |
| [COM server](#com-server) * | [com-server.ts](cookbook/com-server.ts) | An in-process server registered by Windows Installer (Class and ProgId tables) |
| [Per-user product](#per-user-product) * | [per-user-product.ts](cookbook/per-user-product.ts) | Installs without administrator rights |
| [Multi-feature product](#multi-feature-product) * | [multi-feature-product.ts](cookbook/multi-feature-product.ts) | A feature tree with optional, conditional and relocatable features |
| [VC++ runtime](#vc-runtime) | [vcredist-check.ts](cookbook/vcredist-check.ts) | Three ways to deliver the runtime; a check that stops when it is missing or too old |
| [Conditional install](#conditional-install) | [conditional-install.ts](cookbook/conditional-install.ts) | Parts installed only with another application, on Windows Server, or on Windows 11 |
| [Shared components](#shared-components) | [shared-product-a.ts](cookbook/shared-product-a.ts), [shared-product-b.ts](cookbook/shared-product-b.ts), [_shared-runtime.ts](cookbook/_shared-runtime.ts) | Two products that install the same library, with one component GUID |
| [Keep the install folder on upgrades](#keep-the-install-folder-on-upgrades) | [keep-install-folder.ts](cookbook/keep-install-folder.ts) | An upgrade installs into the folder that the user chose before |

The five with * are complete products of a common shape: start from the one closest to yours. CI installs
and uninstalls each of them ([tests/smoke/roundtrip.ps1](../tests/smoke/roundtrip.ps1)) and checks what they
install and that nothing is left behind.

[What Kompou does not build](#what-kompou-does-not-build) lists what is out of scope and what to use instead.

## VC++ runtime

A program built with Visual C++ needs the C/C++ runtime (`vcruntime140.dll`, `vcruntime140_1.dll`,
`msvcp140.dll`, …). Kompou builds one .msi and does not chain other installers (no bootstrapper,
see [below](#what-kompou-does-not-build)), so pick one of these ways:

| | How | Good | Watch out |
| - | --- | ---- | --------- |
| 1. Prerequisite check | The package stops with a message when the runtime is missing or too old ([vcredist-check.ts](cookbook/vcredist-check.ts)) | Microsoft's recommendation (central deployment): Windows Update keeps the runtime up to date | Someone installs `vc_redist.x64.exe` first: the user, a setup folder with an `install.cmd`, or your deployment tool. Needs administrator rights |
| 2. App-local DLLs | Install the runtime DLLs next to your .exe | No prerequisite; works without administrator rights (per-user products) | Not updated by Windows Update: ship a new version of your product for runtime security fixes |
| 3. Static linking | Build with `/MT` (CMake: `set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")`) | Nothing to install or check; one .exe | Larger binaries; every DLL of yours has its own runtime copy (do not pass CRT objects such as `FILE*` or heap memory across DLLs) |

Per-machine products usually take 1, per-user products 2 or 3. The merge modules
(`Microsoft_VC14x_CRT_x64.msm`) are deprecated by Microsoft and not supported by Kompou.

`extras/vcredist` in the release zip does the rest: `find-dependency.bat` tells which runtime
DLLs, architecture and minimum version your programs need and which way suits your package;
`make-template.bat` writes the check, the app-local components or a setup folder (the .msi,
`vc_redist` and an `install.cmd` that skips `vc_redist` when the runtime is new enough);
`try-vcredist.bat` shows each way in Windows Sandbox. See `extras/vcredist/README.md`.

**Prerequisite check.** The Visual C++ v14 redistributable (one package for Visual Studio 2017 to
2026) writes the `Version` value (e.g. `v14.44.35211.00`) under
`HKLM\SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64`, in the 32-bit registry view for every
architecture. [vcredist-check.ts](cookbook/vcredist-check.ts) reads it with `searches` and stops in
`launchConditions` when the runtime is missing or older than the build tools the program was built
with: the runtime must be the same or newer (a program built with 14.44 runs with 14.44 or 14.52,
not with 14.29). `Installed OR …` keeps repair and uninstall working after the runtime was
removed.

Choose the runtime of the program's architecture, not of the PC: an x64 program on an Arm64 PC
needs the x64 runtime (read the `x86` or `arm64` key for those programs). The x64 package contains
the ARM64 runtime too. The packages are at `https://aka.ms/vc14/vc_redist.x64.exe`,
`vc_redist.x86.exe` and `vc_redist.arm64.exe`.

**App-local DLLs.** The DLLs are in the Visual Studio installation, e.g.
`%VCToolsRedistDir%x64\Microsoft.VC145.CRT` in a Developer Command Prompt (`VC143` for Visual
Studio 2022). Give each DLL its own component (one versioned file per component, so Windows
Installer compares versions file by file):

```ts
components: {
  App: { directory: "INSTALLFOLDER", feature: "Main", file: "bin/app.exe" },
  VcRuntime: { directory: "INSTALLFOLDER", feature: "Main", file: "redist/vcruntime140.dll" },
  VcRuntime1: { directory: "INSTALLFOLDER", feature: "Main", file: "redist/vcruntime140_1.dll" },
  MsvcP: { directory: "INSTALLFOLDER", feature: "Main", file: "redist/msvcp140.dll" },
},
```

Ship only the DLLs your program loads (`dumpbin /dependents app.exe`, or `find-dependency.bat`),
never the debug DLLs (`vcruntime140d.dll`, `ucrtbased.dll`: not redistributable). Do not install
them into `System64Folder`: that is the redistributable's place, and two installers would fight over
the files.

## Desktop application

[desktop-app.ts](cookbook/desktop-app.ts): a program for all users of the computer, with the
wizard most desktop products show.

- The program, a Start menu folder with two shortcuts, and a desktop shortcut. The Start menu and
  the desktop are user profile folders for Windows Installer, so each shortcut component has a HKCU
  key path (`shortcutComponent()`).
- The desktop shortcut is a feature of its own. `DESKTOP_SHORTCUT=0` on the command line leaves it
  out (a feature condition with level 0, on the first install only); `REMOVE=DesktopShortcut`
  removes it later.
- `extensions` makes `.kompounote` files open with the program (`"%1"` is the file's path).
- `icons` takes the icon from the program file itself (`"app.exe"`: Icon table names need the
  `.exe` or `.ico` extension). The shortcuts, the file type and Add/Remove Programs (`arp.icon`)
  use it.
- `ui: { dialogs: "folder" }` with a license, and `ui.launch`: a check box on the last page that
  starts the program.

## Service product

[service-product.ts](cookbook/service-product.ts): a per-machine product whose main part is a
Windows service.

- The service executable is the key path of its component; `services` installs it, starts it after
  the install, stops it before its file is replaced or removed, and deletes it on uninstall.
- It runs as `NT AUTHORITY\LocalService`, not LocalSystem. Use `NT AUTHORITY\NetworkService` when it
  authenticates to other machines.
- `permissions` on the service lets Users start and stop it (`RP`, `WP`).
- The data folder in ProgramData gets its own DACL through `createFolders` (`permissions`): SYSTEM
  and administrators keep full control, the service account may modify, other users have no
  access. `removeFiles` deletes the logs the service wrote on uninstall.
- The settings file is `neverOverwrite`: repairs and upgrades keep the administrator's changes.
- `majorUpgrade.schedule: "afterInstallExecute"` removes the old version after the new files are in
  place, so unchanged files are not copied twice.

To check the result without installing: `kompou inspect service.msi` lists the service, its
account and the permissions of the service and the folder.

## COM server

[com-server.ts](cookbook/com-server.ts): an in-process COM server (a .dll) that programs create
by CLSID or ProgId.

- `classes` on the DLL's component writes the registration: `CLSID\{…}\InprocServer32` with the
  `ThreadingModel`, the versioned ProgId and the version-independent ProgId (with `CurVer`).
  Windows Installer removes it on uninstall and restores it on repair.
- Do not run `regsvr32` or `DllRegisterServer` from the package (self-registration): Windows
  Installer cannot roll it back or repair it. The DLL needs no registration code at all.
- An x64 package registers the class for 64-bit programs. 32-bit programs need the 32-bit DLL: an
  x86 package, or a second component in `ProgramFilesFolder` with `win64: false` in the x64
  package.
- An out-of-process server (an .exe) uses `context: "localServer32"`; see
  [samples/09-service-file-types.ts](samples/09-service-file-types.ts). A type library goes into
  `typeLibs` ([samples/13-fonts-typelib.ts](samples/13-fonts-typelib.ts)).

## Per-user product

[per-user-product.ts](cookbook/per-user-product.ts): installs without administrator rights.

- `product.scope: "perUser"` sets `ALLUSERS=2` and `MSIINSTALLPERUSER=1`. `ProgramFiles64Folder`
  becomes `%LOCALAPPDATA%\Programs` and the product appears in Add/Remove Programs for this user
  only.
- Registry values go under `HKMU`, which is `HKCU` in a per-user install.
- Start menu shortcuts in a per-user folder need a HKCU key path; `shortcutComponent()` adds it.
- Do not write to `HKLM`, Program Files (the real one), `System64Folder` or `CommonAppDataFolder`:
  those need elevation and the install fails. `services` and fonts need a per-machine package.

A product that users install either for themselves or for everyone uses
`scope: "perUserOrMachine"` with `ui: { dialogs: "scope" }` (the scope page), see
[definition.md](definition.md#product--property-table-summary-information).

## Multi-feature product

[multi-feature-product.ts](cookbook/multi-feature-product.ts): parts of a product that the user
picks in the feature tree (`ui: { dialogs: "features" }`).

- `parent` builds the tree. Core has `allowAbsent: false`, so it cannot be left out.
- Samples has `level: 2`: installed only when chosen (the default `INSTALLLEVEL` is 1). The
  `setupType` dialogs install it with "Complete".
- The Server plug-in has a feature condition on `MsiNTProductType` and is hidden on workstations.
- Tools has `configurableDirectory`: its folder can be changed in the tree, or with
  `TOOLSFOLDER=…` on the command line.
- A component in two features (`feature: ["ClientPlugin", "ServerPlugin"]`) is installed with
  either and removed with the last one.
- `majorUpgrade.migrateFeatures` installs the features of the old version on an upgrade.

Unattended installs pick features by id:

```console
> msiexec /i multi-feature-product.msi /qn ADDLOCAL=Core,Samples,Tools TOOLSFOLDER="D:\Tools"
> msiexec /i multi-feature-product.msi /qn ADDLOCAL=ALL
> msiexec /i multi-feature-product.msi /qn REMOVE=Samples
```

`ADDLOCAL` lists what to install (features not listed stay out on a first install); `REMOVE`
removes features of an installed product.

## Conditional install

[conditional-install.ts](cookbook/conditional-install.ts) installs parts of a product depending on
the machine:

- **Only when another application is installed.** A `searches` entry reads the host application's
  folder from its registry key. A feature condition (`conditions: [{ level: 0, … }]`) turns the
  plug-in feature off when nothing was found. The plug-in's folder is a directory whose id is a
  search property, so the search result becomes the target folder.
- **Only on Windows Server.** A component `condition` on `MsiNTProductType > 1`.
- **Only on Windows 11.** `VersionNT` and `WindowsBuild` report Windows 8.1 on later versions, so the
  build number comes from a registry search (`CurrentBuildNumber`).

Choices made on the command line (`msiexec /i app.msi MODE=server`) are in
[samples/11-conditions.ts](samples/11-conditions.ts), with `secureProperties` and `transitive`.
`kompou inspect app.msi --set NAME=value` shows which features and components a value selects,
without installing:

```console
> kompou inspect out/conditional-install.msi --set WINDOWS_BUILD=22631
```

Use `NOT Installed AND …` in feature conditions that set level 0: a feature with level 0 is never
removed, so the condition must be false during uninstall.

## Shared components

[shared-product-a.ts](cookbook/shared-product-a.ts) and [shared-product-b.ts](cookbook/shared-product-b.ts)
install the same file into `Common Files\Kompou cookbook\Shared`. Windows Installer removes it only
with the last product that uses it, because both products install the same component:

- a fixed `guid` (a derived GUID differs between products),
- the same directory and key path file,
- defined once in a module ([_shared-runtime.ts](cookbook/_shared-runtime.ts)) that both definitions
  import, so the two cannot drift apart.

When the shared file changes incompatibly, add a new component with a new GUID and a new file or
folder name; never change the files of an existing GUID. See
[definition.md](definition.md#shared-components) for `sharedDllRefCount` and `permanent`.

## Keep the install folder on upgrades

[keep-install-folder.ts](cookbook/keep-install-folder.ts): the user chooses the folder in the
`folder` dialogs; the next version installs into the same folder.

- A registry value stores `[INSTALLFOLDER]`.
- A search whose property is `INSTALLFOLDER` reads it back before the folders are resolved. On the
  first install nothing is found and the default folder is used.
- AppSearch runs after the command line is read: on an upgrade, the remembered folder wins over
  `INSTALLFOLDER=…` on the command line.

## What Kompou does not build

Kompou builds one .msi per product (one per language), a .pkg or .dmg for macOS, and a .deb for Debian and Ubuntu. These are out of scope
([architecture.md](architecture.md#out-of-scope)):

| Not built | Instead |
| --------- | ------- |
| Bundles / bootstrappers (a setup.exe that installs prerequisites and several packages) | [VC++ runtime](#vc-runtime): static linking, app-local DLLs or a prerequisite check; deployment tools (Intune, Configuration Manager, winget) install prerequisites |
| Consuming merge modules (.msm) | Install the files as your own components; for shared files see [Shared components](#shared-components) |
| Patches (.msp) | Major upgrades: a new version replaces the old one ([samples/07-upgrade.ts](samples/07-upgrade.ts)) |
| Transforms (.mst), multi-language `.msi` packages | One package per language: `kompou build --culture en-US,de-DE` with strings files ([localization.md](localization.md)). A `.pkg` can have several ([macos.md](macos.md#several-languages)) |
| Embedded UI handlers | The built-in dialog sets ([ui.md](ui.md)) or a silent install |
| MSIX | A separate backend later (the IR is shared) |
