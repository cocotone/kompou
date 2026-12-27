# Sandbox E2E test

Installs a Windows Installer package in a disposable Windows Sandbox, checks that it installed
what `kompou inspect` says it installs, uninstalls it, and lists what it left behind. The sandbox is a
clean Windows with nothing installed, deleted when it closes, so the test shows what the package
needs on a fresh PC. The PC itself is not changed.

```
Kompou sandbox E2E
[1/5] Checking this PC ............. ok (Windows 11 Pro 26200, Windows Sandbox 0.8.114.0)
[2/5] Preparing the packages ....... ok (1 scenario(s), 1 .msi)
[3/5] Starting Windows Sandbox ..... ok (14 s)
[4/5] Running the scenarios
      app
        1/2 install app.msi ............ ok (exit 0, 17 checked, 2.3 s)
        2/2 uninstall .................. ok (exit 0, 17 checked, 2 s)
        leftovers ...................... ok (none)
      Smart App Control turned off in the sandbox (it makes every installation wait 2 minutes there)
[5/5] Closing the sandbox .......... ok

PASSED  1 scenario(s), 2 step(s)   Results: C:\Users\me\AppData\Local\kompou-e2e\runs\20261207-101500
```

- [Requirements](#requirements)
- [Use](#use)
- [What is checked](#what-is-checked)
- [Scenarios](#scenarios)
- [Results](#results)
- [Limits](#limits)
- [Troubleshooting](#troubleshooting)
- [Sources](#sources)

## Requirements

- Windows 11 22H2 (build 22621) or later, Pro, Enterprise or Education, on x64 or Arm64. Windows
  Sandbox is not available on Home.
- The **Windows Sandbox** feature: Windows Features (`optionalfeatures.exe`) → Windows Sandbox, or in
  an elevated PowerShell `Enable-WindowsOptionalFeature -Online -FeatureName Containers-DisposableClientVM`,
  then restart Windows.
- Virtualization turned on in the firmware (Intel VT-x or AMD-V).
- No other Windows Sandbox running: only one can run at a time.

The test checks these first. When one is missing it says what is missing, how to fix it, and another
way to test, and ends with exit code 2.

Nothing else is needed: the scripts run on the Windows PowerShell 5.1 of Windows (PowerShell 7 works
too), and `kompou.exe` is the one at the root of the zip.

## Use

| To test | Do |
| ------- | -- |
| the examples of the zip | double-click `try-sandbox-e2e.bat` (it builds `examples\hello` and `examples\full` and runs `scenarios\hello.json` and `scenarios\full.json`) |
| a package | drop the `.msi` on `try-sandbox-e2e.bat`: install it, check it, uninstall it, check for leftovers |
| several steps (upgrade, repair, …) | write a scenario (below) and drop the `.json` on `try-sandbox-e2e.bat` |
| several packages or scenarios | drop them together: they run one after the other in the same sandbox |

From a command line, `try-sandbox-e2e.bat` passes its arguments on to `Invoke-SandboxE2E.ps1`:

```console
> extras\sandbox-e2e\try-sandbox-e2e.bat out\app.msi
> powershell -ExecutionPolicy Bypass -File extras\sandbox-e2e\Invoke-SandboxE2E.ps1 my-scenario.json -NoPrompt
```

| Option | Meaning |
| ------ | ------- |
| *paths* | `.msi` files and scenarios (`.json`); without them, the examples |
| `-Msi <file>[,...]` | `.msi` files, the same as giving them as *paths* |
| `-Scenario <file>[,...]` | scenarios, the same as giving them as *paths* |
| `-Kompou <path>` | the `kompou.exe` to use (default: the one at the root of the zip, or `build\<x64\|arm64>\src\Release\kompou.exe` in the repository, for the CPU of this PC) |
| `-KeepOpen never\|always\|onFailure` | leave the sandbox open after the test (default `never`) |
| `-TimeoutMinutes <n>` | give up after this long (default 30) |
| `-Networking` | turn networking on in the sandbox (off by default) |
| `-KeepSmartAppControl` | leave Smart App Control as it is in the sandbox (see below) |
| `-Force` | close a Windows Sandbox that is already running instead of stopping |
| `-OutDir <folder>` | where the results go (default `%LOCALAPPDATA%\kompou-e2e\runs`) |
| `-KeepRuns <n>` | how many earlier results to keep (default 20) |
| `-NoPrompt` | do not ask to open the results folder |

The output is in Japanese when Windows is; set `KOMPOU_E2E_ENGLISH=1` for English.

Exit code: `0` passed, `1` a check failed or the test timed out, `2` a problem of the PC, of the input
(a scenario with mistakes, a missing file) or of the sandbox, or a failed `precondition` step; the
message says what to fix.

### What happens in the sandbox

![Sandbox E2E: what runs on this PC and what runs in Windows Sandbox](../../docs/images/sandbox-e2e.svg)

The sandbox sees the packages and the scripts read-only and writes its results to the results
folder; networking is off unless asked for. Its logon command runs as an administrator, so
per-machine packages install too. Before the first step it turns **Smart App Control** off inside
the sandbox: Windows Sandbox starts it in evaluation mode, and Windows Installer then waits two
minutes for the reputation of every package it installs. This changes only the sandbox, which is
deleted afterwards; `-KeepSmartAppControl` leaves it on.

When the steps are done the sandbox shuts down by itself. If the test is stopped (Ctrl+C) or fails
on the PC's side, the sandbox is closed too, unless `-KeepOpen always`.

## What is checked

Without a scenario, and for every step with `"expect": "auto"` (the default), the test runs
`kompou inspect` on the package in the sandbox, with the step's properties, and asks Windows Installer
which components it installed. After an installation, a repair or a change:

- the product is registered, and its Add/Remove Programs entry is there (unless the package hides it);
- every component that Windows Installer installed has its files, shortcuts, fonts, created folders,
  registry values and keys, environment variables and `PATH` entries, services (running, when the
  package starts them), COM classes, ProgIds, file associations and their verbs, type libraries and
  `.ini` files; the folders and keys of the package that hold them exist;
- the files and registry values of components that are not installed are absent.

After an uninstallation, all of that is gone except what the package keeps on purpose (permanent
components, values not removed on uninstall), which must still be there. A key of a `createKey` entry
goes with the package's last value in it or below it; it stays when the package has no value there,
or when it still holds something else.

When a step is expected to fail (`expectExitCode` 1603, for example a custom action that fails), the
rollback must leave nothing of the package. An earlier version stays installed when the package
removes it inside its own transaction (`majorUpgrade.schedule` `afterInstallInitialize` or later);
otherwise it was removed before the failure and must be gone.

Not derived from the package, so not checked automatically: firewall rules and scheduled tasks,
permissions, file contents, files that `moveFiles` brings from an older installation, and interfaces
that a type library registers. Check them with an `expect` object in a scenario.

### Leftovers

Before a scenario and after its last step, the test lists the files and folders under Program Files,
ProgramData, the user's AppData and desktop, and the Fonts folder; the registry under
`HKLM\SOFTWARE`, the services' keys and `HKCU\Software`; services, scheduled tasks, firewall rules,
environment variables and `PATH` entries. What is new at the end and not in
[guest/noise.json](guest/noise.json) (what Windows and Windows Installer change on their own) is a
leftover. Only the topmost new folder or key is shown. Leftovers are a warning; a scenario with
`"failOnLeftovers": true` fails on them.

Windows changes some things in the background at random times. If a leftover is clearly not the
package's (a key of Windows itself), add a regular expression for it to `noise.json`.

## Scenarios

A scenario is a JSON file ([schema/scenario.schema.json](schema/scenario.schema.json), format
`kompou-sandbox-scenario/1`) with steps that run in order in one sandbox.
[scenarios/example.json](scenarios/example.json) uses every action except `exec`. A shorter one:

```json
{
  "$schema": "../schema/scenario.schema.json",
  "format": "kompou-sandbox-scenario/1",
  "name": "my-product",
  "failOnLeftovers": true,
  "steps": [
    { "action": "install", "msi": "app-1.0.0.msi", "properties": { "INSTALLFOLDER": "C:\\Apps\\Sample\\" } },
    { "action": "run", "command": "\"C:\\Apps\\Sample\\app.exe\" --self-test" },
    { "action": "repair", "removeFirst": ["C:\\Apps\\Sample\\app.exe"] },
    { "action": "upgrade", "msi": "app-2.0.0.msi",
      "expect": { "auto": true, "registryValues": ["HKLM:\\Software\\Sample|^Version=2\\.0\\.0$"] } },
    { "action": "downgrade", "msi": "app-1.0.0.msi" },
    { "action": "uninstall" }
  ]
}
```

| Key | Meaning |
| --- | ------- |
| `name` | shown in the output and used for the results folder (default: the file name) |
| `description` | what the scenario is about, for the reader |
| `networking` | `true` turns networking on |
| `stopOnFailure` | stop at the first failing step (default: go on, so that the last uninstallation still runs) |
| `failOnLeftovers` | fail when leftovers are found (default: a warning) |
| `files` | files and folders (relative to the scenario) copied into the sandbox under their own names, in `%KOMPOU_E2E_IN%`: a setup folder, a program to run |
| `steps` | the steps below |

| Action | Runs | Keys besides `description` |
| ------ | ---- | -------------------------- |
| `install` | `msiexec /i <msi>` | `msi` (relative to the scenario), `properties`, `expect`, `expectExitCode`, `ui` |
| `upgrade` | `msiexec /i <msi>` of a newer version; the older one must be gone | the same |
| `downgrade` | `msiexec /i <msi>` of an older version; it must be refused (default exit code 1603, "newer version" in the log) and the installed version stays | the same |
| `repair` | `msiexec /f<mode> <product code>` | `mode` (default `amus`), `removeFirst` (files, folders, `HKCU:\…` keys, or `<key>\|<value name>` to delete before), `properties`, `expect`, `expectExitCode`, `ui` |
| `modify` | `msiexec /i <product code>` with the properties (`ADDLOCAL`, `REMOVE`) | `properties`, `expect`, `expectExitCode`, `ui` |
| `uninstall` | `msiexec /x <product code>` | `properties`, `expect`, `expectExitCode`, `ui` |
| `run` | a command line with `cmd.exe /c` (its output goes to `output.txt` and `errors.txt`) | `command`, `expectExitCode`, `outputPatterns` and `absentOutputPatterns` (regexes the output must (not) match), `expect` (lists only) |
| `exec` | a program | `command`, `arguments`, `allowedExitCodes`, `expect` (lists only) |

Every step can be a `precondition` (`true`): it checks what the scenarios assume about the sandbox,
such as a runtime that must not be installed yet. When it fails, the run stops there with exit code 2
and says which assumption did not hold, instead of failing every later step.

Programs the steps start show no error dialogs: a program whose DLL is missing ends with
`0xC0000135` (STATUS_DLL_NOT_FOUND), which `expectExitCode` can expect.

The sandbox has the language of the PC, and so has what programs print: a Japanese PC gives Japanese
output. The output of a `run` step is read as UTF-8 when it is valid UTF-8, otherwise in the console
code page. For `outputPatterns` that do not depend on the language, make the program print English
(the scripts of the extras do with `set "KOMPOU_E2E_ENGLISH=1" & …`).

`ui` is `none` (default, `/qn`), `basic` (`/qb`) or `full`. Exit codes are numbers or hexadecimal
strings (`"0xC0000135"`); 3010 (restart required) counts as success and is noted. Strings may use
environment variables (`%LOCALAPPDATA%`, `%ProgramFiles(x86)%`), which resolve in the sandbox.

`expect` is `"auto"` (default), `"none"`, or an object with the lists of
`tests/smoke/roundtrip.ps1` in camelCase, plus `"auto": true` to check the automatic expectation as
well:

| List | An item |
| ---- | ------- |
| `paths`, `absentPaths` | a file or folder |
| `registryKeys`, `absentRegistryKeys`, `keptRegistryKeys` | `HKLM:\Software\Me` |
| `registryValues` | `<key>\|<regex>` matching a value as `name=data` |
| `environmentVariables` | `User:NAME` or `Machine:NAME` |
| `pathEntries` | `User:C:\dir` or `Machine:C:\dir` |
| `services`, `runningServices` | a service name |
| `firewallRules` | a rule's display name |
| `scheduledTasks` | `\Folder\Name` |
| `comClasses` | a CLSID or ProgId that a new process can create |
| `fileContents` | `<file>\|<regex>` on the text of the file: UTF-8, UTF-16 with a byte order mark, or the ANSI code page of the sandbox |
| `acls` | `<file, folder or key>\|<regex>` on the SDDL, or `service:<name>\|<regex>` |
| `logPatterns`, `absentLogPatterns` | a regex the msiexec log of the step must (not) match |

After an uninstallation the lists name what must be gone (`keptRegistryKeys`: what must stay).

The scenario is checked before the sandbox starts. Mistakes are shown with their place and, for a
misspelled key, the likely one:

```
The scenario my-product.json has mistakes:
    stopOnFailur: unknown key; did you mean "stopOnFailure"?
    steps[1].msi: "app-1.0.1.msi" not found (relative to C:\work\out)
    steps[2].expect.path: unknown key; did you mean "paths"?
```

A failing custom action rolls back a per-user product's earlier version unreliably when the
upgrade removes it inside its transaction (`afterInstallInitialize`): Windows Installer can fail to
restore its upgrade code ("Error in rollback skipped. Return: 5" in the log), so such a scenario may
fail for reasons outside the package.

## Results

Each run has a folder under `-OutDir` (default `%LOCALAPPDATA%\kompou-e2e\runs\<date>-<time>`):

| File | Contents |
| ---- | -------- |
| `run.wsb` | the sandbox configuration |
| `in\` | the packages and `run.json` (the scenarios as the sandbox runs them) |
| `out\result.json` | the result ([schema/result.schema.json](schema/result.schema.json), format `kompou-sandbox-result/1`): each scenario's steps with exit code, checks and problems, and its leftovers |
| `out\environment.json` | the sandbox's Windows build, user, elevation, and whether Smart App Control was turned off |
| `out\progress.jsonl` | one line per event, as the console shows it |
| `out\steps\<scenario>\<nn>-<action>\` | `step.json`, `msiexec.log`, the `inspect` report, and `output.txt` of `run` steps |
| `out\snapshots\` | the lists of the leftover check before and after each scenario |
| `out\guest-transcript.txt` | everything the script in the sandbox printed |

## Limits

- The sandbox runs the Windows that Windows Sandbox ships for this PC; its build and edition can
  differ from the PC's (on Windows 11 Pro 26200 it was Enterprise 26100). `environment.json` records
  it. Other Windows versions need other PCs or virtual machines.
- Steps that need a restart (exit code 3010) are noted, but the test does not restart the sandbox.
- GitHub's hosted runners have no nested virtualization, so this does not run in their CI. A
  self-hosted runner on Windows 11 Pro with Windows Sandbox can run `Invoke-SandboxE2E.ps1 -NoPrompt`
  and use its exit code.
- Group Policy can turn off Windows Sandbox, its mapped folders or its logon command. Then the test
  reports that the sandbox did not start within 5 minutes.

## Troubleshooting

| Message | Cause and fix |
| ------- | ------------- |
| The Windows Sandbox feature is not turned on | see [Requirements](#requirements); restart after turning it on |
| Another Windows Sandbox is running | close its window, or run with `-Force` |
| Windows Sandbox did not start the test within 5 minutes | the sandbox window did not open, or a policy blocks mapped folders or the logon command; `-KeepOpen always` leaves it open to look inside |
| missing: path … | the package did not install something it declares; see the step's `msiexec.log` |
| left behind: … | the uninstallation left something it installed; a custom action or a permanent component is a usual cause |
| leftovers (warning) | something new that no component declares: a custom action's file or key, or Windows itself (then add it to `noise.json`) |

## Sources

- Windows Sandbox: https://learn.microsoft.com/en-us/windows/security/application-security/application-isolation/windows-sandbox/windows-sandbox-overview
- Configuration files (`.wsb`): https://learn.microsoft.com/en-us/windows/security/application-security/application-isolation/windows-sandbox/windows-sandbox-configure-using-wsb-file
- Command line (`wsb.exe`): https://learn.microsoft.com/en-us/windows/security/application-security/application-isolation/windows-sandbox/windows-sandbox-cli
- Installation and Arm64 support: https://learn.microsoft.com/en-us/windows/security/application-security/application-isolation/windows-sandbox/windows-sandbox-install
- FAQ: https://learn.microsoft.com/en-us/windows/security/application-security/application-isolation/windows-sandbox/windows-sandbox-faq
