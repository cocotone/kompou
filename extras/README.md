# extras

Tools that come with the releases and run next to `kompou`, but are not part of the `kompou` command
line. Two install a package on a clean system and check it; one helps to deliver the Visual C++ runtime.
Each folder is one tool, and each package has the tools that run on its system.

| Folder | Runs on | In the package for | What it does |
| ------ | ------- | ------------------ | ------------ |
| [sandbox-e2e](sandbox-e2e/README.md) | Windows 11 | Windows | Installs a package in a disposable Windows Sandbox, checks what it installed, uninstalls it and lists what was left behind. Double-click `try-sandbox-e2e.bat`, or drop a `.msi` or a scenario on it. |
| [vcredist](vcredist/README.md) | Windows | Windows | Finds which Visual C++ runtime your programs need, writes what delivers it with your product (a prerequisite check, app-local DLLs or a setup folder with `vc_redist`), and shows each way in Windows Sandbox. |
| `lib` | Windows | Windows | PowerShell modules shared by the Windows tools: the console output in English or Japanese (`Console.psm1`), and starting, watching and closing Windows Sandbox (`Sandbox.psm1`). |
| [tart-e2e](tart-e2e/README.md) | macOS, Apple silicon | macOS | Installs a `.pkg` or the package of a `.dmg` in a disposable macOS VM ([Tart](https://tart.run)), checks its files, uninstalls it and lists what was left behind. |

The tools are not covered by the compatibility promise of 1.x
([docs/compatibility.md](../docs/compatibility.md)): their scripts, options and output may change in
a minor version. Files that other tools read carry their own version in a `format` field.

The PowerShell scripts run on Windows PowerShell 5.1, which every Windows has, and on PowerShell 7. They are
saved as UTF-8 with a byte order mark: Windows PowerShell 5.1 reads a script without one in the
ANSI code page, which breaks its Japanese texts. Keep the mark when you edit them.
