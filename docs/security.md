# Security

What Kompou does so that the packages it builds do not open a way into the machines they are
installed on, what you still decide yourself, and how to check what you downloaded. To report a
vulnerability, see [SECURITY.md](../SECURITY.md).

- [The model](#the-model)
- [Script custom actions](#script-custom-actions)
- [Native actions](#native-actions)
- [Secrets in the install log](#secrets-in-the-install-log)
- [Signing](#signing)
- [License texts in packages](#license-texts-in-packages)
- [Third-party code and the SBOM](#third-party-code-and-the-sbom)
- [What is left to you](#what-is-left-to-you)

## The model

![Where Kompou draws the lines: build time, the package, install time](images/security.svg)

A per-machine installation runs in two halves. The immediate half runs in the user's session and
decides what to do; the deferred half (the install script) changes the machine, as LocalSystem
for actions with `impersonate: false` and for Kompou's native actions. The user who starts or
repairs an installation is not always an administrator: a standard user's repair of a
per-machine product runs its deferred half elevated too, and so do installations of advertised or
managed products.

So the rule Kompou follows: nothing that the user's session controls may choose **what code**
runs as LocalSystem or **which file** it changes. What the session may still choose (property
values, as far as Windows Installer lets them through) is input that the elevated part checks or
that you, the package author, decide to accept.

Build time is a separate matter: a definition is code that you run. It runs in QuickJS, not
Node.js, with no file or network access except `importDirectory()`, `importRegFile()` and `env()`
([architecture.md](architecture.md#definition-api)), but treat a definition from someone else like
any other build script.

## Script custom actions

- **The code comes from the package.** An immediate action reads its script from the Binary table.
  The code of every deferred, rollback and commit action is embedded in the package's private copy
  of the custom action host DLL when Kompou builds the package (`KOMPOU_DEFERRED_SCRIPTS`), and the
  host runs nothing else. CustomActionData names the action and carries its data, never code.
- **No code of the user's session prepares CustomActionData.** `X_Schedule` is a Type 51 action
  that Windows Installer runs itself; it formats the data from properties. Even a forged
  CustomActionData could only name another script of the same package.
  [tests/security/tamper.ps1](../tests/security/tamper.ps1) forges it in CI and checks that.
- **The host has no file, network or process functions.** A script gets the session's properties,
  formatting, conditions and the log ([custom-actions.md](custom-actions.md)).
- **`--cahost` is checked.** Kompou refuses a host DLL older than its own protocol (`KOMPOU0212`);
  omit `--cahost` to use the one inside kompou.exe.

`session.data` and properties remain input: a LocalSystem script should check them (that a path is
inside `[INSTALLFOLDER]`, say) before it acts on them.

## Native actions

Firewall rules, configuration edits and scheduled tasks
([definition.md](definition.md#firewall-configedits-and-scheduledtasks)) run in the host DLL, as
LocalSystem in per-machine installations.

- **Settings come from the package.** They are embedded in the host DLL (`KOMPOU_NATIVE`). Only
  settings that contain a `[reference]` are resolved at install time, by a Type 51 action that
  Windows Installer runs right before the deferred one. The host refuses CustomActionData with the
  wrong number of fields, so a resolved value that contains the field separator cannot move a
  value into another setting.
- **Configuration edits only touch files that a user cannot redirect.** As LocalSystem, the file
  must be on a local fixed drive, with no junction or symbolic link on its path, no second hard
  link, and SYSTEM, Administrators or TrustedInstaller as the owner of the file and of every folder
  above it. Otherwise the installation fails. Without these checks, a user who owns a folder on the
  path could swap the file for a link, and LocalSystem would edit, or restore a backup over, a file
  of the user's choice. The checks are repeated on the open file, which stays open until the edit is
  done, also for its backup and restore: what was checked is what is edited, even in a folder where
  users may rename or replace files.
- **Backups stay out of the user's reach.** The copy of an edited file that a rollback restores is
  kept in the registry (`Software\Kompou\ConfigEdits\<UpgradeCode>`, with the records of what each
  edit replaced), not next to the file. For per-machine installations the key is readable by SYSTEM
  and Administrators only, since an edited file may hold secrets: it is made with these rights, and an
  edit that needs a backup fails when they cannot be set. The copies are deleted when the installation
  succeeds.
- **Windows's own rules and tasks are left alone.** A firewall rule name that a rule of Windows
  has (a group that is an `@` resource string) fails the installation instead of replacing that
  rule; task folders under `\Microsoft` and names with `\`, `.` or `..` are refused.
- **A task is never registered over a user's.** Users can make tasks and folders in the Task
  Scheduler, and the owner of a task stays its owner when an installation registers it again: they
  could then change what runs as LocalSystem. In a per-machine installation, a task that is there
  already and every existing folder of its path must belong to SYSTEM, Administrators or
  TrustedInstaller; otherwise the installation fails and the log names the owner. A user can block an
  installation this way (an administrator deletes the task or the folder), but not take it over.
  Packages of Kompou 1.3.4 and earlier did not check this. An upgrade of such an installation removes
  a task that a user had taken over; when the folder holds another task of that user, or with
  `majorUpgrade.schedule` `"afterInstallExecute"` or `"afterInstallFinalize"`, the upgrade fails until
  an administrator has deleted the user's tasks and folder.
- **A rollback puts back what was there.** Before a firewall rule or a task (with its permissions) is
  replaced or removed, a copy is kept with the records of the configuration edits. When the installation, repair or
  uninstallation fails, that copy is restored; what a step refused before it changed anything is left
  alone. What cannot be put back fails the installation before anything changes: a firewall rule that is
  limited to some network interfaces, and a task that runs whether its user is signed in or not
  (Windows does not give out the password). An uninstallation goes on, and says so in the log.
- **An empty value does not widen a rule.** A firewall `program` or `port`, or a task `program`,
  that the definition gives but that resolves to nothing fails the installation, instead of a rule
  for every program or port.
- **Limits.** JSON configuration files may nest 256 levels at most, and a file with a rollback copy
  may be 4 MB at most.

## Secrets in the install log

A verbose log (`msiexec /l*v`) holds every property value. List secret properties in
`hiddenProperties`: Windows Installer then logs `**********` for them, and every custom action
and native action whose data references one of them gets the hidden-target bit
([custom-actions.md](custom-actions.md#secrets-and-the-install-log)). `session.log()` writes what
it is given.

## Signing

`kompou build --signing signing.json` signs the programs and scripts the package installs, the
package's copy of the custom action host DLL, the external cabinets and the finished `.msi`, in this
order, and then checks that nothing in the package is left unsigned ([signing.md](signing.md)).
Kompou writes resources into its copy of the host DLL, so that copy is always signed by this step;
a signature made earlier would no longer be valid.

What Kompou does and does not do with signing credentials:

- It holds no certificate, private key or cloud credential. The signing tool (jsign, signtool, rcodesign,
  gpg or a command of your choice) uses them.
- signing.json holds no secret: keys that would are refused (`KOMPOU0402`), and keys ending in `Env`
  name the environment variables that hold the secrets. Their values are masked (`***`) in every line
  Kompou prints.
- Signing tools run without a shell, with their arguments as an array; `.bat` and `.cmd` files are
  refused (`KOMPOU0408`). jsign reads passwords from the environment (`env:NAME`); signtool can only
  take a PFX password on its command line, which Kompou warns about (`KOMPOU0425`).
- No certificate store is changed, and the input files are never changed (Kompou signs copies).
- `kompou stage` and `kompou sign` let a CI job that holds the credentials run nothing but the
  signing: no definition, esbuild or custom action code runs there. What the build job hands over is
  not trusted with more than being signed: a staging folder or a package that leads to files outside
  itself is refused (`KOMPOU0417`, `KOMPOU0427`), and the placeholders of `signing.json`
  (`{env:NAME}`) are not replaced in texts that come from the definition.

The release files of Kompou itself are signed as follows, when the release workflow of the system has the certificate or key:

| Release files | Signature | Without the certificate or key |
| ------------- | --------- | ------------------------------ |
| Windows zips (release-windows.yml) | Authenticode, on `kompou.exe` and `kompou-gui.exe` | unsigned |
| macOS package (release-macos.yml) | Developer ID, notarized | signed ad hoc |
| Linux packages (release-linux.yml) | GPG: a detached signature (`.asc`) of each package and of `SHA256SUMS-linux.txt`, and one inside each `.rpm` | unsigned |

To check a download, compare it with `SHA256SUMS-windows.txt`, `SHA256SUMS-macos.txt` or `SHA256SUMS-linux.txt` of the release
([releasing.md](releasing.md#checking-a-release)). [install.md](install.md#checking-the-signature) says how to check the GPG
signatures. Each file of the releases after 1.3.2 also has an attestation that a release workflow of this repository made it
([install.md](install.md#trust)). `sbom.spdx.json` in each package lists what the binaries contain. The zips of test.yml are never
signed, and never published.

## License texts in packages

The custom action host is 0BSD, so the packages you ship carry no attribution duty from Kompou.
The license texts of the code inside it, QuickJS (MIT) and choc (ISC), travel with every package
that contains it, as resources of the DLL (`LICENSE_KOMPOU_RUNTIME`, `LICENSE_QUICKJS`,
`LICENSE_CHOC`). The release zips carry the license texts of everything they contain in
`licenses\`.

## Third-party code and the SBOM

- **choc** (which contains QuickJS) and **miniz** are the only C++ dependencies of a release. CMake downloads
  choc at a pinned commit and miniz as a pinned release, and checks the SHA-256 of each archive
  (`KOMPOU_CHOC_COMMIT`/`KOMPOU_CHOC_SHA256` and `KOMPOU_MINIZ_VERSION`/`KOMPOU_MINIZ_SHA256` in
  [cmake/Dependencies.cmake](../cmake/Dependencies.cmake)): a different download fails the build.
  To move to another version, change both. miniz (deflate and CRC-32 for the macOS and Linux packages,
  [macos.md](macos.md), [linux.md](linux.md)) is linked into `kompou` and `kompou-gui`, not into the custom action host.
- **XZ Embedded** and the decoder of **zstd** are pinned in the same way (`KOMPOU_XZ_EMBEDDED_COMMIT`, `KOMPOU_ZSTD_VERSION` and
  their hashes), and are only in a build with the experimental [Linux targets](linux.md#enabling-the-linux-targets), which the
  releases do not have. They decompress the packages given to `kompou import` and `kompou diff`, which can be of anyone: follow
  the security advisories of both. zstd is 1.6.0 or later because of CVE-2026-124851.
- **Unicode data.** For the names in the macOS packages, `kompou` contains two tables made from the Unicode
  Character Database, 3.2.0 and 13.0.0. They are committed (`src/dmg/HfsUnicodeTable.inc`, `src/pkg/NameTable.inc`), with
  the scripts that make them ([tools/gen-hfs-unicode.py](../tools/gen-hfs-unicode.py),
  [tools/gen-mac-names.py](../tools/gen-mac-names.py)). They are left out of a
  [build without the macOS targets](macos.md#a-kompou-without-the-macos-targets), and miniz of one without the macOS and the Linux
  targets.
- **WebView2Loader** (x86 `kompou-gui.exe` only) comes from the NuGet package at a pinned version
  with its SHA-256.
- **esbuild** is pinned by `package-lock.json`. When a release needs the esbuild.exe of another
  CPU than npm installed, `tools/resolve-esbuild.bat` downloads it with `npm pack` and
  [tools/verify-npm-tarball.mjs](../tools/verify-npm-tarball.mjs) checks it against the version
  and SHA-512 integrity in the lockfile.
- **CodeMirror** (MIT), the code editor of `kompou-gui.exe`, is a set of npm packages pinned by
  `package-lock.json`. [tools/bundle-codemirror.mjs](../tools/bundle-codemirror.mjs) bundles them into
  `src/gui/web/codemirror.js`, which is committed and embedded in `kompou-gui.exe`; the test
  `gui.codemirror` fails when the committed bundle is not what the lockfile gives.
- **TypeScript** (Apache-2.0), the code completion of `kompou-gui.exe`, is pinned, bundled
  ([tools/bundle-typescript.mjs](../tools/bundle-typescript.mjs), `src/gui/web/typescript.js`) and checked (the test
  `gui.typescript`) in the same way. It reads the definition as text and does not run it.
- **The actions of the GitHub workflows** are GitHub's own (`actions/*`) and, to sign on Windows, Microsoft's
  `azure/login`. [.github/workflows/actions.lock](../.github/workflows/actions.lock) pins each of them to a commit
  ([releasing.md](releasing.md#the-actions-of-the-workflows)).
- **The SBOM.** Each release zip contains `sbom.spdx.json` (SPDX 2.3, written by
  [tools/make-sbom.mjs](../tools/make-sbom.mjs)): Kompou, the custom action host, choc, QuickJS,
  miniz, the Unicode data, XZ Embedded and zstd in a build with the Linux targets, WebView2Loader, the CodeMirror packages and TypeScript inside `kompou-gui.exe` and esbuild, with versions,
  licenses, download locations and checksums, and the SHA-1 and SHA-256 of `kompou.exe`,
  `kompou-gui.exe` and `esbuild.exe`.

The macOS and Linux packages ([platforms.md](platforms.md)) have an SBOM of the same form, written by
[porting/common/tools/third-party.mjs](../porting/common/tools/third-party.mjs). Their custom action hosts are the
ones built on Windows (listed with their SHA-256), and they also contain the Rust crates that write the database and
the cabinets, pinned by `Cargo.lock` with their checksums, and the Rust standard library (and musl on Linux).

The npm packages that your custom action scripts import are bundled into your package and run at
install time, possibly as LocalSystem. Pin them with a lockfile and keep them few.

## What is left to you

- **Property values are input.** A public property can come from the command line, and a property
  listed as secure (`secureProperties`) also from a standard user's repair of a per-machine
  product. Before a referenced value decides a firewall port, a task's program or the file to edit,
  make sure that whoever can set the property may decide that.
- **Configuration edits in shared folders.** The checks keep users from redirecting an edit,
  but a folder that administrators own and that grants users write access (some applications set
  that up) lets users change the file's content before the edit. Edit files in folders that only
  administrators can change.
- **Registry keys that users may change.** A definition can give users write access to a key. Kompou
  warns when that reaches further than your own key (`KOMPOU1172`, `KOMPOU1173`, `KOMPOU1174`,
  [diagnostics.md](diagnostics.md)).
- **`closeApplications` closes programs by name.** A name without a folder matches every process of
  that name. Give a full path (`"[#app.exe]"`) to close only your program.
- **Same-name rules and tasks are replaced.** A firewall rule or a scheduled task with the name of
  one that another product made is replaced on install and removed on uninstall. Use names that
  are clearly yours, such as the product name.
- **Values that a repair needs.** Windows Installer does not remember property values. When a rule's
  `port` or `remoteAddresses` comes from a property without a default, a repair finds it empty and
  fails (the rule stays as it was). Store the value in the registry and read it back with a search.
- **Scripts as LocalSystem** run what you wrote, with the data the installation gives them; review
  them like any service code.
