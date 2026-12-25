# Kompou documentation

| Page | |
| ---- | - |
| [install.md](install.md) | installing Kompou with one line (`install.sh`, `install.ps1`): what goes where, options, CI, uninstalling |
| [getting-started.md](getting-started.md) | first package, build, install, upgrade |
| [definition.md](definition.md) | every key of `defineProduct()` and the MSI table it maps to |
| [cookbook.md](cookbook.md) | recipes: desktop application, service, COM server, per-user and multi-feature products, VC++ runtime, conditional install, shared components, keeping the install folder; what Kompou does not build |
| [ui.md](ui.md) | installer dialogs: dialog sets, options, branding, texts, `kompou preview` |
| [localization.md](localization.md) | one package per language: `--culture`, strings files, `loc()`, dialog texts for other languages |
| [custom-actions.md](custom-actions.md) | JavaScript/TypeScript custom actions |
| [cli.md](cli.md) | `kompou` commands and options |
| [signing.md](signing.md) | code signing: what is signed and in which order, signing.json, secrets, timestamps, signing in CI |
| [signing-agents.md](signing-agents.md) | code signing with a coding agent: secrets, pinned tool versions, what to confirm with the user before signing or notarizing, checking the result |
| [migration.md](migration.md) | moving a product built with another tool to Kompou (`kompou import`), without breaking upgrades |
| [gui.md](gui.md) | `kompou-gui`: the Editor (edit and build) and the Previewer (what a package does to the system); the Examples menu, the Practices dialog and the check for updates |
| [practices.md](practices.md) | practices: how a kind of product is installed, with sources; `installer.ts` from a practice (`kompou init --practice`, **New installer…**); audio plug-ins for Windows and macOS; your own practices |
| [diagnostics.md](diagnostics.md) | error codes, ICE validation policy, custom action lint rules |
| [compatibility.md](compatibility.md) | what stays compatible in 1.x, deprecated names, how the API may change |
| [security.md](security.md) | the security model: custom actions and native actions as LocalSystem, signing, license texts, pinned dependencies and the SBOM |
| [architecture.md](architecture.md) | how it works, design decisions, limitations |
| [build.md](build.md) | build and user environments, presets, release files of the three OSes, the tests and the cross test, local release scripts |
| [releasing.md](releasing.md) | how Kompou is released: the release workflows, and the signing secrets for Windows, macOS and Linux |
| [macos.md](macos.md) | macOS installer packages and disk images from the same definition: `--target pkg`/`dmg`, `target()`, the `macos` section, pages with pictures, several languages in one `.pkg`, macOS folders, what a `.pkg` cannot install, what is inside a `.pkg` and a `.dmg`, how they are checked |
| [macos-upgrades.md](macos-upgrades.md) | what happens when a `.pkg` is installed over another release: features and files that are kept, moved and removed, how it is implemented, compared with `.msi` and `.deb` |
| [uninstall.md](uninstall.md) | which package formats Windows, macOS and Linux can uninstall themselves, and what stays, with sources |
| [platforms.md](platforms.md) | Kompou on macOS and Linux: packages, what differs from Windows, building from source |
| [samples/](samples/) | short buildable samples |
| [llms.txt](llms.txt) | compact overview for AI assistants and tools |
| [../examples/](../examples/README.md) | complete sample projects and what each one shows, with [build-all.bat](../examples/build-all.bat) and [build-all.sh](../examples/build-all.sh); the [dialog showcase](../examples/ui-showcase/README.md) |
| [../practices/](../practices/README.md) | Kompou's practices and their format (`kompou-practice/1`) |
| [../extras/sandbox-e2e/](../extras/sandbox-e2e/README.md) | install, check and uninstall a package in Windows Sandbox, and list what stays |
| [../extras/tart-e2e/](../extras/tart-e2e/README.md) | install, check and uninstall a `.pkg` or `.dmg` in a macOS VM, and list what stays |
| [../extras/vcredist/](../extras/vcredist/README.md) | which Visual C++ runtime a program needs, and five ways to deliver it |
| [../porting/](../porting/README.md) | the macOS and Linux builds: how the Windows-only parts are replaced (in Japanese) |

The API itself is documented in [types/msi.d.ts](../types/msi.d.ts).

## Pictures

| | |
| - | - |
| [getting-started.svg](images/getting-started.svg) | the first package, step by step |
| [commands.svg](images/commands.svg) | the `kompou` commands and what each one reads and writes |
| [pipeline.svg](images/pipeline.svg) | how `kompou build` turns installer.ts into a package: a `.msi`, or a `.pkg` and a `.dmg` for macOS |
| [definition-to-tables.svg](images/definition-to-tables.svg) | which definition key writes which table |
| [sequences.svg](images/sequences.svg) | what runs when during an installation |
| [custom-actions.svg](images/custom-actions.svg) | how a script custom action is packaged and run |
| [cahost.svg](images/cahost.svg) | the custom action host for x64, x86 and ARM64 |
| [build-pipeline.svg](images/build-pipeline.svg) | the release build: presets, build trees and release files |
| [environments.svg](images/environments.svg) | build environments and user environments: what is built where, which zip runs where |
| [release-signing.svg](images/release-signing.svg) | signing in the release workflows: secrets, signed files, checks, and what happens without secrets |
| [signing-references.svg](images/signing-references.svg) | which job and step reads which secret and variable, from which signing environment |
| [workflows.svg](images/workflows.svg) | the workflows: what starts them, what they call, and where their results go |
| [release-flow.svg](images/release-flow.svg) | the jobs of a release, their runners, and the files they hand on |
| [release-draft.svg](images/release-draft.svg) | the draft release: filled by each OS, published when all three are on it |
| [release-files.svg](images/release-files.svg) | each release file: where it runs, what it needs, how it was checked |
| [test-flow.svg](images/test-flow.svg) | test.yml: the jobs, their runners, and the artifacts they hand on |
| [cross-test.svg](images/cross-test.svg) | the cross test: which consumer checks which producer, and the cells |
| [ci-runners.svg](images/ci-runners.svg) | the runners of every workflow, and what each one builds and checks |
| [cahost-embedding.svg](images/cahost-embedding.svg) | how the macOS and Linux builds embed the custom action hosts of the Windows build |
| [local-ci.svg](images/local-ci.svg) | the local commands, the files under `.out/`, and the artifacts of the same files |
| [macos-pkg.svg](images/macos-pkg.svg) | macos-pkg.yml: the `.pkg` and `.dmg` of every kompou, compared, read, installed and signed |
| [install-layout.svg](images/install-layout.svg) | what the install scripts put where, and the PATH entry, per system |
| [install-flow.svg](images/install-flow.svg) | how install.sh and install.ps1 work, step by step, and where they stop |
| [upgrades.svg](images/upgrades.svg) | product codes, major upgrades and component GUIDs |
| [macos-languages.png](images/macos-languages.png) | macOS Installer with one `.pkg` in Japanese and in English (examples/localized-pkg) |
| [macos-upgrade.svg](images/macos-upgrade.svg) | an upgrade of a `.pkg`: what becomes of each feature and file |
| [macos-upgrade-steps.svg](images/macos-upgrade-steps.svg) | the steps of an upgrade of a `.pkg`, in order |
| [macos-upgrade-choices.svg](images/macos-upgrade-choices.svg) | how a `.pkg` selects the features in an upgrade |
| [macos-removal-script.svg](images/macos-removal-script.svg) | how the script of a `.pkg` decides what to delete, and where it stops |
| [macos-removal-modes.svg](images/macos-removal-modes.svg) | the same script in the uninstaller and in an upgrade |
| [macos-same-file.svg](images/macos-same-file.svg) | why the script compares files by inode |
| [upgrade-formats.svg](images/upgrade-formats.svg) | an upgrade with `.msi`, `.pkg` and `.deb`, step by step |
| [upgrade-failures.svg](images/upgrade-failures.svg) | what is on the computer when an upgrade with `.msi`, `.pkg` or `.deb` fails |
| [scope.svg](images/scope.svg) | per-machine, per-user and dual-purpose packages |
| [ui-flows.svg](images/ui-flows.svg) | the pages of each dialog set |
| [ui-states.svg](images/ui-states.svg) | install, resume and maintenance paths through the dialogs |
| [ui-anatomy.svg](images/ui-anatomy.svg) | page layout, bitmap sizes, buttons |
| [ui-tables.svg](images/ui-tables.svg) | how the UI tables refer to each other |
| [localization.svg](images/localization.svg) | one definition and a strings file per culture, one package per language |
| [gui.svg](images/gui.svg) | `kompou-gui`: the Editor and the Previewer |
| [examples-catalog.svg](images/examples-catalog.svg) | the examples and what each one shows |
| [examples-workspace.svg](images/examples-workspace.svg) | `kompou-gui`: opening an example copies it to `Documents\Kompou Examples` |
| [practices-overview.svg](images/practices-overview.svg) | a practice and your answers make an `installer.ts` |
| [practices-anatomy.svg](images/practices-anatomy.svg) | the parts of a practice: sources, facts, and what refers to them |
| [practices-search.svg](images/practices-search.svg) | where Kompou finds practices, in order |
| [practice-installer.svg](images/practice-installer.svg) | the parts of the `installer.ts` made from a practice |
| [gui-new-installer.svg](images/gui-new-installer.svg) | `kompou-gui`: a new installer from a practice |
| [audio-plugin-folders.svg](images/audio-plugin-folders.svg) | where each audio plug-in format goes, per machine and per user |
| [migration.svg](images/migration.svg) | moving a released product to Kompou: import, rebuild and diff, next release |
| [diagnostics.svg](images/diagnostics.svg) | diagnostic codes by stage, and the parts of a diagnostic |
| [security.svg](images/security.svg) | the security model: build time, the package, install time |
| [signing-order.svg](images/signing-order.svg) | code signing: the payload, the cabinets and the package, in one process or split for CI |
| [platforms.svg](images/platforms.svg) | Windows, macOS and Linux: what each platform does |
| [sandbox-e2e.svg](images/sandbox-e2e.svg) | the Windows Sandbox end-to-end test of extras/sandbox-e2e |
| [vcredist.svg](images/vcredist.svg) | the tools of extras/vcredist and the ways to deliver the VC++ runtime |
| [images/ui/](images/ui/) | previews of the showcase dialogs (`kompou preview`) |
