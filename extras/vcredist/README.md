# Visual C++ runtime

A program built with Visual C++ (`/MD`, the default of Visual Studio and CMake) needs the Visual C++
runtime: `vcruntime140.dll`, `msvcp140.dll` and others. Windows does not have it. Without it the
program does not start (`0xC0000135`, *a DLL was not found*), even though its package installed
without an error. These tools find what your programs need, write what delivers the runtime with
your product, and show each way in a disposable Windows Sandbox.

| File | Does |
| ---- | ---- |
| `find-dependency.bat` | drop programs, DLLs, a folder or a `.msi` on it: the runtime DLLs they load, the redistributable package, the minimum version and the ways that suit your package |
| `make-template.bat` | writes the files of one way: the check for your definition, the app-local components, a setup folder, the fragments for winget and Intune |
| `try-vcredist.bat` | runs each way in Windows Sandbox and explains what happened |
| `templates\vcruntime.ts` | the helpers your definition imports (`vcRuntimeCheck`, `vcRuntimeAppLocal`) |
| `knowledge\vcredist.json` | what these tools know about the runtime, each fact with its source and the date it was checked |

The scripts need nothing but Windows (Windows PowerShell 5.1 or PowerShell 7). `try-vcredist.bat`
needs Windows Sandbox (see [../sandbox-e2e/README.md](../sandbox-e2e/README.md#requirements)).

- [The ways](#the-ways)
- [find-dependency.bat](#find-dependencybat)
- [make-template.bat](#make-templatebat): [the prerequisite check](#the-prerequisite-check), [the setup folder](#the-setup-folder)
- [try-vcredist.bat](#try-vcredistbat)
- [Sources](#sources)

## The ways

![The tools of extras/vcredist and the five ways to deliver the Visual C++ runtime](../../docs/images/vcredist.svg)

| | How | Good | Watch out | Suits |
| - | --- | ---- | --------- | ----- |
| Prerequisite check | the package reads the runtime's version and stops with a message when it is missing or too old | Microsoft's recommendation (central deployment): Windows Update keeps the runtime up to date | someone installs `vc_redist` first, which needs administrator rights | per-machine products |
| Setup folder | the `.msi` (with the check), `vc_redist` and an `install.cmd` in one folder | one double-click; `vc_redist` is skipped when the runtime is new enough | a folder or zip to hand out instead of one `.msi` | per-machine products handed out as files |
| Deployment tool | winget or Intune installs `vc_redist` as a dependency of your package | nothing for the user to do | needs the tool | managed PCs |
| App-local DLLs | the runtime DLLs next to your `.exe` | no prerequisite, no administrator rights | Windows Update does not update them: ship a new version of your product for runtime fixes | per-user products |
| Static linking | build with `/MT`: the runtime is inside your `.exe` | nothing to install or check | larger files; runtime fixes need a new build | small tools |

Kompou builds one `.msi` per product and does not chain installers, so it has no bootstrapper
(`setup.exe`) that installs `vc_redist` itself; the setup folder and the deployment tools do that.
Merge modules (`.msm`) are deprecated by Microsoft and not supported.

What decides:

- **The runtime of the program's architecture**, not of the PC: an x64 program on an Arm64 PC needs
  the x64 runtime. The x64 package contains the ARM64 runtime too.
- **The same or a newer runtime** than the build tools that built the program: a program built with
  14.44 (Visual Studio 2022 17.14) runs with 14.44 or 14.52, not with 14.29. One package covers the
  v14 build tools of Visual Studio 2017 to 2026.
- **Release builds only**: the debug DLLs (`vcruntime140d.dll`, `ucrtbased.dll`) may not be
  redistributed and are not on users' PCs.
- The Universal CRT (`ucrtbase.dll`, `api-ms-win-crt-*.dll`) is part of Windows 10 and later.

## find-dependency.bat

Drop `.exe` and `.dll` files, a folder or a `.msi` on it, or from a command line:

```console
> extras\vcredist\find-dependency.bat build\Release
> powershell -ExecutionPolicy Bypass -File extras\vcredist\scripts\Find-VcRuntimeDependency.ps1 out\app.msi -Json deps.json
```

It reads the import tables of the programs (no program is run) and shows, for each file, its
architecture, the build tools that linked it and the runtime DLLs it loads; then the package to
install (`vc_redist.x64.exe`, 14.44 or later), the runtime DLLs already in the folder, the debug
DLLs, and the ways that suit. With a `.msi` it takes the files out with `kompou import` and the scope
(per-machine or per-user) from `kompou inspect`.

| Option | Meaning |
| ------ | ------- |
| *paths* | files, folders or one `.msi` |
| `-Scope auto\|perMachine\|perUser` | the package's scope, for the recommendation (default: from the `.msi`, otherwise both) |
| `-Json <file>` | also write the result (format `kompou-vcrt-deps/1`) |
| `-Kompou <path>` | the `kompou.exe` for a `.msi` (default: the one at the root of the zip) |

Exit code 0 when nothing is wrong, 1 when a program loads debug DLLs, 2 when the input could not be
read. The minimum version is the newest linker version among the programs: a static library linked
into a program may need a newer runtime than that.

## make-template.bat

Asks for the way, or from a command line:

```console
> extras\vcredist\make-template.bat -Strategy prerequisite-check -Path build\Release
> extras\vcredist\make-template.bat -Strategy layout -Path out\app.msi
```

| Way | Writes (in `.\vcredist-<way>`, or `-Out <folder>`) |
| --- | ------ |
| `prerequisite-check` | `vcruntime.ts` and `vcruntime-usage.ts` with the `vcRuntimeCheck` call for your architecture and minimum version |
| `app-local` | `vcruntime.ts`, `vcruntime-usage.ts` with `vcRuntimeAppLocal`, and the DLLs your programs load in `redist\`, copied from Visual Studio (the PC needs Visual Studio with the C++ build tools) |
| `layout` | a setup folder for a `.msi`, in a subfolder named after the product and its version: `install.cmd`, `install.ps1`, `uninstall.cmd`, `setup.json`, `README.txt`, the `.msi` and `redist\vc_redist.<arch>.exe` |
| `deploy` | `winget-dependencies.yaml` (the dependency of a winget manifest) and `intune-detect-vcruntime.ps1` (the detection script of a Win32 app) |
| `static` | shows how to build with `/MT`; no files |

`-Arch x64|x86|arm64` and `-MinVersion 14.44` take the place of `-Path`. `vc_redist` comes from the
cache, from Microsoft (`https://aka.ms/vc14/vc_redist.<arch>.exe`, after asking; the download must
have a valid Microsoft signature) or from Visual Studio (after asking), or `-Redist <file>`.
`scripts\Get-VcRedist.ps1 -Arch x64` gets it alone, into
`%LOCALAPPDATA%\kompou-e2e\cache\vcredist\<arch>`.

### The prerequisite check

Copy `vcruntime.ts` next to your definition:

```ts
import { defineProduct } from "kompou";
import { vcRuntimeCheck } from "./vcruntime";

const vc = vcRuntimeCheck({ arch: "x64", minVersion: "14.44" });

export default defineProduct({
  // ...
  searches: { ...vc.searches },
  launchConditions: [...vc.launchConditions],
});
```

It reads the `Version` value of `HKLM\SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64` (32-bit
registry view) and stops the installation with *"… needs the Microsoft Visual C++ Redistributable
(x64). Install it from https://aka.ms/vc14/vc_redist.x64.exe …"* when the runtime is missing, or
*"… needs version 14.44 or later …"* when it is older. Repairs and uninstallations are not stopped.
`language: "ja"` gives Japanese messages, `messages` your own (`loc()` works). The recipe in
[docs/cookbook/vcredist-check.ts](../../docs/cookbook/vcredist-check.ts) writes the same check by
hand.

`vcruntime.ts` is an extra, not part of the `kompou` module: it returns ordinary `searches`,
`launchConditions` and `components`, and is not covered by the compatibility promise of 1.x.

### The setup folder

`install.cmd` installs `vc_redist` unless the runtime is new enough, then the `.msi`, and asks for
administrator rights once:

| Command | Does |
| ------- | ---- |
| `install.cmd` | installs with the basic progress UI |
| `install.cmd -Quiet` | without UI (`/qn`) |
| `install.cmd -Properties "INSTALLFOLDER=D:\Apps\Me"` | passes properties to the `.msi` (no `\` before the closing quote: the command line would read `\"` as a quote) |
| `uninstall.cmd` | removes the product; the runtime stays (other programs use it) |

Logs go to `%TEMP%\<msi name>-setup-<time>` (or `-LogDir <folder>`). Exit code: 0, 3010 (Windows must restart), or the code of the
step that failed (`vc_redist` or `msiexec`). `setup.json` holds the product, the minimum version and
the exit codes of `vc_redist` taken as success (0, 1638) and as restart (3010).

## try-vcredist.bat

Builds the demo products of `demo\` from the demo programs in `demo\bin`, and runs them in one
Windows Sandbox:

| | Scenario | Shows |
| - | -------- | ----- |
| V1 | a fresh sandbox | no VC++ runtime (a precondition: the run stops if the sandbox has one) |
| V2 | prerequisite check, no runtime | the package stops with its message (exit code 1603) |
| V3 | prerequisite check, old runtime (the `Version` value of 14.29) | the package asks for the newer version |
| V4 | app-local DLLs | the program loads the DLLs next to it; uninstalling removes them (needs Visual Studio on the PC) |
| V5 | static linking | the program loads no runtime DLL |
| V6 | no check | the package installs, the program does not start (`0xC0000135`) |
| V7 | setup folder | `install.cmd` installs `vc_redist` and the `.msi`; the second time `vc_redist` is skipped; `uninstall.cmd` leaves the runtime |
| V8 | prerequisite check after `vc_redist` | the package installs; the program loads the runtime from System32 |

The menu chooses a way (1–5) or all of them (A). V7 and V8 need `vc_redist.<arch>.exe`, which it gets
after asking; without it V1 to V6 still run. Each scenario ends with what was installed, what
happened, why, and which products the way suits. The packages, scenarios and results are in
`%LOCALAPPDATA%\kompou-e2e\vcredist\<time>`; the scenarios are ordinary
[sandbox E2E scenarios](../sandbox-e2e/README.md#scenarios).

```console
> extras\vcredist\try-vcredist.bat -Ways A -Yes -NoPrompt
```

## Sources

`knowledge\vcredist.json` names a source for every fact (Microsoft Learn pages, winget-pkgs, and
what was observed on a PC) and the date it was checked. Re-check them before each release of Kompou:
the package links, the winget identifiers, the build tools' folders and the exit codes.

- [Latest supported Visual C++ Redistributable downloads](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist)
- [Redistributing Visual C++ files](https://learn.microsoft.com/en-us/cpp/windows/redistributing-visual-cpp-files)
- [Determining which DLLs to redistribute](https://learn.microsoft.com/en-us/cpp/windows/determining-which-dlls-to-redistribute)
- [Deployment in Visual C++](https://learn.microsoft.com/en-us/cpp/windows/deployment-in-visual-cpp)
