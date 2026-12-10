# extras

Tools that come with the release zip and run next to its `kompou.exe`, but are not part of the
`kompou` command line. They are not covered by the compatibility promise of 1.x
([docs/compatibility.md](../docs/compatibility.md)): their scripts, options and output may change in
a minor version. Files that other tools read carry their own version in a `format` field.

| Folder | What it does |
| ------ | ------------ |
| [sandbox-e2e](sandbox-e2e/README.md) | Installs a package in a disposable Windows Sandbox, checks what it installed, uninstalls it and lists what was left behind. Double-click `try-sandbox-e2e.bat`, or drop a `.msi` or a scenario on it. |
| [vcredist](vcredist/README.md) | The Visual C++ runtime your programs need, delivered with your product: `find-dependency.bat` tells what they load and which way suits, `make-template.bat` writes the prerequisite check, the app-local DLLs or a setup folder with `vc_redist`, and `try-vcredist.bat` shows each way in Windows Sandbox. |
| `lib` | PowerShell modules shared by the tools: the console output in English or Japanese (`Console.psm1`), and starting, watching and closing Windows Sandbox (`Sandbox.psm1`). |

The scripts run on Windows PowerShell 5.1, which every Windows has, and on PowerShell 7. They are
saved as UTF-8 with a byte order mark: Windows PowerShell 5.1 reads a script without one in the
ANSI code page, which breaks its Japanese texts. Keep the mark when you edit them.
