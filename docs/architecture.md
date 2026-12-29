# Architecture and design decisions

How Kompou works inside, for changing its code: the way from a definition to a package, what each source
folder holds, the libraries, and the reasons for the design.

- [Pipeline](#pipeline)
- [Dependencies](#dependencies)
- [Design decisions](#design-decisions): [definition API](#definition-api),
  [identity and upgrades](#identity-and-upgrades), [package defaults](#package-defaults),
  [custom actions](#custom-actions), [validation](#validation), [build](#build),
  [feature tables](#feature-tables), [installer dialogs](#installer-dialogs),
  [dependencies](#dependencies-1), [desktop app](#desktop-app)
- [Out of scope](#out-of-scope)
- [Limitations / future work](#limitations--future-work)

## Pipeline

![kompou build pipeline](images/pipeline.svg)

The same pipeline with the source folders:

```
installer.ts ──esbuild──▶ CJS bundle ──QuickJS──▶ definition (JSON)
                                                      │  src/frontend
                                                      ▼
                                              ir::Package          src/ir   (backend-independent model)
                                                      │
                                         lint (custom action scripts)       src/lint
                                                      ▼
                                       middle layer: msi::lower()  src/msi/Lower.cpp
                     GUIDs · key paths · sequences · short names · Upgrade · _Validation checks
                     installer dialogs (ui)                       src/msi/Ui.cpp
                                                      ▼
                                 msi::Database (tables, streams, summary)
                                         │                   │
                               cabinet.dll FCI        msi.dll writer       src/msi/Cabinet.cpp, Writer.cpp
                                         └──── _Streams ─────┘
                                                      ▼
                                                 package.msi ──▶ ICE (darice.cub)   src/msi/Validate.cpp
```

For macOS (`--target pkg`, `--target dmg`, [macos.md](macos.md)) the same `ir::Package` goes to a
second backend, which uses no API of the OS:

```
ir::Package ──▶ pkg::check (macOS folders, features → packages) ──▶ pkg::lower()   src/pkg/Check.cpp, Lower.cpp
                                                      ▼
                  Distribution · PackageInfo · Bom · cpio Payload · xar (miniz)    src/pkg
                                                      ▼
                                                 package.pkg
                                                      │  --target dmg
                                                      ▼
                     HFS+ volume (the .pkg, .background, .DS_Store) · UDIF (UDZO)   src/dmg
                                                      ▼
                                                 package.dmg
```

For Linux (`--target deb`, `--target rpm`, experimental, [linux.md](linux.md)) a third backend, which uses no API of the OS either:

```
ir::Package ──▶ linuxpkg::check (Linux folders) ──▶ linuxpkg::lower()   src/linuxpkg/Check.cpp, Lower.cpp
                                                      ▼
              scripts · tar.gz (miniz) · ar   or   header · cpio.gz      src/linuxpkg/Scripts.cpp, Tar.cpp, Deb.cpp, Rpm.cpp
                                    ▼                     ▼
                               package.deb           package.rpm
```

| Directory | Contents |
| --------- | -------- |
| `src/cli` | the commands of `kompou` |
| `src/gui` | `kompou-gui`: the window and its native parts, and the page (`web/`) |
| `src/pipeline` | the steps of `kompou build`, shared by `kompou` and `kompou-gui` |
| `src/frontend` | esbuild invocation, QuickJS evaluation, `runtime.js` (the `"kompou"` module) |
| `src/js` | the QuickJS engine, shared by `kompou`, `kompou-gui` and the custom action host |
| `src/ir` | the product model (`Model.h`), JSON → model conversion with key checking, and the strings of each language (`Localization.cpp`) |
| `src/lint` | custom action lint rules |
| `src/msi` | the `.msi` backend: schema (generated from the Windows Installer `_Validation` table), in-memory tables, lowering, writer, cabinet, ICE runner, installer dialogs (`Ui.cpp`, texts in `UiStrings.cpp`). Also what reads packages: dump/snapshots, package comparison and upgrade checks (`Compare.cpp`), `kompou import` (`Import.cpp`), `kompou inspect` (`Inspect.cpp`), dialog preview (`Preview.cpp`) |
| `src/pkg` | the macOS installer package: checks of a definition for macOS, lowering to component packages, the Distribution and PackageInfo XML, Bom, cpio and xar, the uninstaller ([macos.md](macos.md)), and reading packages back (`Read.cpp`, `Import.cpp`) |
| `src/dmg` | the disk image: the HFS+ volume (TN1150), the `.DS_Store` of its Finder window, UDIF (UDZO), and reading them back (`Read.cpp`) |
| `src/linuxpkg` | the packages for Linux: checks of a definition for Linux, lowering to files and links, the scripts, tar and ar of a `.deb`, header and cpio of an `.rpm` ([linux.md](linux.md)), and reading packages back (`DebReader.cpp`, `RpmReader.cpp`, `Import.cpp`) and comparing them (`Compare.cpp`) |
| `src/sign` | code signing: `signing.json`, what to sign, the staging folder, the signing tools ([signing.md](signing.md)) |
| `src/practice` | the practices, and the definitions that `kompou init --practice` writes from them |
| `src/project` | the example definition that `kompou init` and the **New installer…** of `kompou-gui` write |
| `src/core` | UTF-8/UTF-16 text, the JSON tree of a definition, UUID v5/v4 (BCrypt SHA-1), compression (miniz), diagnostics, process spawning |
| `cahost` | the custom action host DLL (0BSD) |
| `porting` | the macOS and Linux builds ([porting/README.md](../porting/README.md), in Japanese) |
| `practices` | the practices of Kompou, as JSON ([practices/README.md](../practices/README.md)) |
| `extras` | tools that ship with the release: the Windows Sandbox E2E test and the VC++ runtime tools for Windows, the VM test of a `.pkg` or `.dmg` for macOS ([extras/README.md](../extras/README.md)) |
| `types` | `msi.d.ts`, the TypeScript API (its `StandardTables` part is generated by `tools/gen-dts.py`), and `signing.schema.json`, the JSON Schema of `signing.json` |
| `tools` | generators and release scripts, below |

The scripts of `tools` that a change most often needs:

- `harvest-schema.py` regenerates `StandardSchema.generated.inc`, and `gen-dts.py` the generated part of `msi.d.ts`.
- `api-surface.mjs` and `check-practices.mjs` check the API and the practices ([Tests](build.md#tests)).
- `bundle-codemirror.mjs` and `bundle-typescript.mjs` make the committed bundles of kompou-gui.
- `package-release.ps1`, `resolve-esbuild.bat` and `make-sbom.mjs` make the release zips ([build.md](build.md)).
- `check-scripts.ps1` checks that the scripts of `extras` parse and have a BOM.
- `make-ui-previews.mjs` draws the dialog pictures in docs/images/ui, and `make-icon.mjs` makes
  `src/res/kompou.ico`, the icon of both executables, from the logo in docs/images/logo.

The IR does not depend on MSI table layout, so another backend (for example MSIX) can consume it
later. MSI-only escape hatches (`tables`, `sequences`) live in `Package::msi`.

## Dependencies

- Windows: `msi.dll`, `cabinet.dll`, `bcrypt.dll`, `ole32.dll`, `windowscodecs.dll` (WIC, used by
  `kompou preview` to embed bitmaps as PNG); all part of Windows.
- [choc](https://github.com/Tracktion/choc) (ISC), which includes QuickJS (MIT). It is fetched by
  CMake at a pinned commit. It is the source of QuickJS and also provides the engine wrapper and
  JSON code (see "Dependencies" under Design decisions).
- [miniz](https://github.com/richgel999/miniz) (MIT): deflate, inflate and CRC-32 for the macOS
  and Linux packages ([macos.md](macos.md), [linux.md](linux.md)), fetched by CMake as a pinned release. SHA-1 (the checksums of a
  `.pkg`, the header of an `.rpm`) is Kompou's own code (`src/core/Sha1.cpp`), so it does not need an OS API on macOS and Linux.
- [XZ Embedded](https://github.com/tukaani-project/xz-embedded) (0BSD) and the decoder of
  [zstd](https://github.com/facebook/zstd) (BSD): decompressing `.deb` and `.rpm` files for `kompou import` and `kompou diff`, fetched by
  CMake only with `KOMPOU_LINUX_TARGETS` ([linux.md](linux.md)).
- esbuild is an external executable. It is not linked and is found at run time.
- kompou-gui's code editor is [CodeMirror 6](https://codemirror.net/) (MIT), npm packages pinned by
  `package-lock.json` and bundled into `src/gui/web/codemirror.js` by `tools/bundle-codemirror.mjs`.
  The bundle is committed and embedded like the rest of the page, so the C++ build needs no Node.js.
- Its code completion is the language service of [TypeScript](https://www.typescriptlang.org/) (Apache-2.0), pinned and
  committed the same way: `src/gui/web/typescript.js`, made by `tools/bundle-typescript.mjs`.
- macOS and Linux ([platforms.md](platforms.md)): the same sources, built from `porting/` with a layer that
  implements the Windows functions Kompou calls. The database and the cabinets are written by the msi and cab Rust
  crates (pinned in `porting/common/rust`), and what Kompou asks Windows comes from tables made on Windows
  (`porting/common/data`). The root's build and its dependencies do not change for it.

## Design decisions

The original task left these decisions open. They were made while implementing and are listed here
so they can be reviewed.

### Definition API

1. **`export default defineProduct({...})`.** The CLI is named `kompou`, and the module that
   definitions import is `"kompou"`. `defineProduct` returns a handle with `table(name).add(row)`
   for the escape hatch. A definition is one plain object whose keys mirror MSI tables.
2. **Ids are object keys** (`directories: { INSTALLFOLDER: {...} }`). TypeScript infers the
   id unions, so a misspelled directory or feature id is a compile error. The same check also runs
   at build time.
3. **Definitions run in QuickJS, not Node.js.** Builds are hermetic: they read no files except
   through `importDirectory` and `importRegFile`, and the only environment access is `env()`. The build machine needs
   no Node runtime beyond esbuild itself. Plain CommonJS `.js` and `.json` definitions work
   without esbuild.
4. **Unknown keys are errors** with an edit-distance suggestion. A typo is never silently
   ignored.

### Identity and upgrades

![Identity and upgrades](images/upgrades.svg)

5. **Component GUIDs are UUID v5** in a fixed namespace. The name is
   `kompou-component|<UpgradeCode>|<kind>|<key path location>`, where the location is the
   lowercased directory path plus the file name, or the registry root, key, name and bitness. The
   GUID only changes when the key path's location changes, which is what the component rules
   require. `guid:` overrides it, and `guid: null` makes an unmanaged component.
6. **The ProductCode is UUID v5 of upgradeCode + version + platform**, so builds are reproducible.
   Each version is a new product, and every release is a major upgrade. Rebuilding the same version
   gives the same ProductCode with a new PackageCode. Windows Installer then treats it as the same
   product, so bump the version to ship a fix. This follows the major-upgrade-only release model.
7. **Major upgrade is on by default.** RemoveExistingProducts runs after InstallValidate by
   default, which is the most robust placement. Downgrades are blocked by a LaunchCondition on
   `KOMPOU_DOWNGRADE_DETECTED`. The 4th version field triggers a warning because Windows Installer
   ignores it.
8. **The PackageCode is random** on every build, as Windows Installer requires. `kompou dump` omits
   it so dumps can be diffed.

### Package defaults

9. **Per-machine by default.** `scope: "perUser"` produces a per-user package with
   ALLUSERS=2 + MSIINSTALLPERUSER=1. `ProgramFiles64Folder` then resolves to
   `%LOCALAPPDATA%\Programs`, and the Summary Information "no elevation" bit (Word Count 8) is
   set.
10. **Schema 500** (Windows Installer 5.0, Summary Page Count). Windows 7 and later ship 5.0, and
    some Shortcut columns need schema ≥ 400 (ICE66).
11. **Code page 1252 by default.** Text that the chosen code page cannot represent is an error
    rather than being written as `?`.
12. **Dialogs are opt-in.** Without `ui`, packages show the basic progress UI and
    `ARPNOMODIFY=1`, because there is no maintenance UI to modify with. With a dialog set that has
    a feature tree, Modify is offered (see "Installer dialogs" below).
13. **Cabinets are embedded by default** (`#product.cab` in `_Streams`), with MSZIP compression,
    so a package is one file. `media.layout` writes them next to the package instead (packages
    over 2 GB) or leaves the files uncompressed. Cabinets are split at file boundaries by size and
    file count, never across a file, so each cabinet can be read on its own.
14. **Only the standard actions a package needs are sequenced**, at the numbers from the Windows
    Installer reference ("Suggested … Sequence"). Custom actions are placed by `after`/`before` and
    get a free number. Chained actions keep their declaration order, and conflicts are errors that
    list the valid anchors.
15. **Profile-folder rules are enforced at build time** (`KOMPOU1040`), not left to ICE38/ICE43. The
    `shortcutComponent()` helper produces the HKCU key path those rules require. Kompou adds
    RemoveFile rows for profile folders (ICE64).
16. **Rows are validated before msi.dll sees them** (`_Validation`: NOT NULL, types, widths,
    foreign keys, duplicate keys). Errors therefore point at the definition and not at an opaque
    msi.dll error code.

### Custom actions

![A script custom action, end to end](images/custom-actions.svg)

17. **One host DLL, one entry point for scripts.** `RunScript` runs scripts; the DLL is embedded as
    `KompouCaHost` only when a package has script or native actions. An immediate action learns
    which script to run from a preceding Type 51 action that sets `KompouCurrentAction`. A DLL
    custom action cannot otherwise learn its own name.
18. **Deferred data is carried as `X|~|<data>`** in the action's CustomActionData, set by a Type 51
    action `X_Schedule` that Windows Installer runs itself: no code of the user's session prepares
    it. The deferred action therefore needs no database access. This works for deferred, rollback
    and commit actions alike, including when they run as LocalSystem.
19. **Deferred code never travels in CustomActionData.** The deferred action may run as
    LocalSystem, so whoever could tamper with CustomActionData must not be able to choose the code
    that runs elevated. `kompou build` embeds the bundled code of every
    deferred, rollback and commit action in a private copy of the host DLL (RCDATA resource
    `KOMPOU_DEFERRED_SCRIPTS`, JSON action → code) before it signs and stores it, and `RunScript`
    takes the code from there. The host declares this with its `KOMPOU_CAHOST_PROTOCOL` resource
    (`4`); Kompou refuses an older `--cahost` (`KOMPOU0212`). See [security.md](security.md).

    **Native actions follow the same rule.** Firewall rules, configuration edits, scheduled tasks
    and `closeApplications` are native code in the host (`cahost/Native.cpp`, `RunNative` and
    `CloseApplications`; protocol `3`). Their settings are embedded as the RCDATA resource
    `KOMPOU_NATIVE`. CustomActionData only names the entry and carries the values of its settings
    that contain [references], and it is set by a Type 51 action right before each deferred
    action: Windows Installer resolves the references, no user code runs in between. Settings
    without references cannot change at install time; referenced values are still input (a public
    property can come from the command line).
20. **Scripts are synchronous.** The session API is property get/set, format, condition and log.
    There are no file-system or network bindings. A script needing those should probably be a
    standard table or a proper DLL.
21. **The host only executes code from the package itself:** the Binary table (immediate) or its
    own resources (deferred).
22. **License split:** the tool is MIT. The host DLL is 0BSD so that packages carry no attribution
    duty from Kompou, and the QuickJS/choc license texts are embedded in the DLL as resources.
23. **Lint is advisory.** It tokenizes the bundled script and matches only function-call names and
    string/template literal contents, so comments and variable names do not trigger it. It never
    fails a build, and every message names the table or definition key to use instead.

### Validation

24. **`darice.cub` comes from the Windows SDK.** Kompou extracts it from the SDK's `MsiVal2` package
    (using the external cabinet with FDI), without installing anything, then caches it under
    `%LOCALAPPDATA%\kompou`. ICE validation needs COM initialised and must not use
    `IGNOREMACHINESTATE`, or ICE custom actions do not run.
25. **Merging tables that differ from the cub's schema.** Some tables (CustomAction's
    ExtendedType column, for example) have newer schemas than the cub. Kompou removes them while it
    merges the ICE tables, then restores them. Only the validation copy is modified.

### Build

![The custom action host](images/cahost.svg)

26. **Static CRT** (`/MT`) for both `kompou.exe` and the host DLL, so packages do not depend on a VC
    runtime being installed.

27. **Every `kompou.exe` builds packages for every platform.** `kompou.exe` is built for x64, x86
    and ARM64 (one release zip each). Each one builds the host DLL for its own CPU and embeds the
    other two, built in their own trees, as resources (`KOMPOU_CAHOST_X64` / `KOMPOU_CAHOST_X86` /
    `KOMPOU_CAHOST_ARM64`, or the `x64-all-hosts`, `x86-all-hosts` and `arm64-all-hosts` presets).
    The package's `platform` selects the host. CI and releases embed all three hosts in all three
    `kompou.exe`; a local x64 build embeds only its own host unless configured otherwise
    (`KOMPOU1300` says how). [build.md](build.md) shows the build order, the build and user
    environments, and the release files.
28. **Kompou decides what is signed and in which order; a signing tool signs** (`--signing`,
    [signing.md](signing.md)). The definition's `signing` says what (PE files by their headers,
    scripts, include/exclude); `signing.json` says who (jsign, signtool or any command, without a
    shell), so that any certificate or cloud signing service works and Kompou never holds a key.
    Copies of the payload and the CA host are signed in a staging folder before the cabinets are
    built, external cabinets before the database is written (their certificates go into
    `MsiDigitalSignature`), the package last; then Kompou reads every signature back and compares
    the files in the package with the signed copies. `kompou stage` and `kompou sign` run the same
    steps one by one for CI jobs that hold the credentials.

### Feature tables

29. **Services, file types and COM classes hang off the component that installs the executable.**
    The key path file is the service binary, the document handler and the COM server, which is
    what the ServiceInstall, Extension/Verb and Class tables expect. ProgId, MIME and Verb rows are
    derived, and the Register*/Unregister* actions are only sequenced when those tables have rows.
30. **AppSearch properties are always public and secure.** `searches` keys must be UPPERCASE and
    are added to SecureCustomProperties so their values reach the elevated execute sequence.
    Registry searches use the 64-bit view by default in 64-bit packages.
31. **Upgrade checks compare what key paths point at.** `kompou diff` / `--baseline` resolve each
    component's key path to a directory path (standard folders by id) plus file name or registry
    location, so renaming ids is not reported but reusing a GUID for a different resource is.

### Installer dialogs

![The pages of each dialog set](images/ui-flows.svg)

32. **Dialog sets are generated by code, not copied from templates** (`src/msi/Ui.cpp`). The
    layouts, texts and default bitmaps were written for Kompou. A set is a chain of pages; each
    page's Back/Next targets come from that chain, so the five sets share one implementation and
    the pages a set does not use are never emitted.
33. **One ready page for every mode.** VerifyReadyDlg holds the Install, Change, Repair and Remove
    titles and buttons and shows the right ones through ControlCondition rows on `KompouUIMode`.
    The maintenance and setup-type pages only set `KompouUIMode` / `KompouUISetupType` and move on.
34. **ICE-clean by construction.** ErrorDlg, FilesInUse and MsiRMFilesInUse use the names and
    controls Windows Installer looks up; the first control is always in the tab cycle (ICE23);
    texts never contain square brackets except property references (ICE03), so Japanese texts
    quote with 「」. Every showcase package is ICE-validated in CI.
35. **Assets are optional.** The banner and background bitmaps are generated (24-bit BMP) when
    none are given. License `.txt`/`.md` files are converted to RTF with `\uN` escapes; `.rtf`
    files must be ASCII so they do not depend on the package code page.
36. **Dual-purpose packages switch the folder, not only the scope.** The scope page sets
    `MSIINSTALLPERUSER` and the install directory to one of two paths computed by Type 51 actions
    (`%LOCALAPPDATA%\Programs\…` or Program Files), because Windows Installer resolves
    `ProgramFiles64Folder` before the user chooses.
37. **Previews render the tables.** `kompou preview` draws SVG from the Dialog/Control tables with
    a condition evaluator, so it runs anywhere (CI, docs, machines where installing is not
    allowed). Text is measured with GDI and the geometry follows the Windows Installer units;
    `tests/tools/compare-preview.py` compares the result with the real dialogs (shown by
    `kompou_dialogshot` without installing; the `ui-walk` CI job fails above 2.5 % differing
    pixels), and the same job clicks through the real dialogs with `tests/smoke/uiwalk.ps1`.

### Dependencies

38. **choc and miniz are the only C++ dependencies of a release, and QuickJS comes from choc.** QuickJS is not fetched
    separately. `choc/javascript/choc_javascript_QuickJS.h` contains the QuickJS sources (version
    2021-03-27) in a single header, compiled as C++ inside a namespace and patched to build with
    MSVC, which upstream QuickJS does not support. `src/js/QuickJS.cpp` is the only translation
    unit that includes it (the `kompou_quickjs` library shared by the CLI and the host DLL). choc
    also provides the code around the engine:
    - `choc::javascript::Context`: host function registration (`__kompou_host_*` in
      `src/frontend`, `__s_*` in `cahost`), argument conversion and JavaScript exceptions.
      `src/js/QuickJS.cpp` replaces the call of a host function: a C++ exception from one becomes a
      JavaScript `Error`, because it must not unwind through the interpreter (its values would leak);
    - `choc::value` and `choc::json`: the CustomActionData envelope in the host DLL, strings files,
      `signing.json` and other small documents. The definition has a tree of its own
      (`src/core/Json.h`), which reads and writes the same JSON with the same errors: a
      `choc::value` object finds each member by going through those before it, which took minutes
      for a definition with 300,000 components;
    - `choc::ui::WebView`, `DesktopWindow` and `choc::messageloop`: the window of `kompou-gui.exe`
      (see below).

    The commit and the SHA-256 of its archive are pinned by `KOMPOU_CHOC_COMMIT` and
    `KOMPOU_CHOC_SHA256` in `cmake/Dependencies.cmake`. Removing choc would
    mean fetching an engine that builds with MSVC (quickjs-ng, for example), writing a C++ wrapper
    over its C API and replacing the JSON code. That is only worth doing to get a newer engine.

    miniz (version 3.1.2, pinned by `KOMPOU_MINIZ_VERSION` and `KOMPOU_MINIZ_SHA256`) compresses
    the parts of the macOS packages (zlib and gzip streams) and computes CRC-32. It is a single C
    file, built as `kompou_miniz` without its archive, stdio and time APIs, and used only through
    `src/core/Compress.h`. No API for zlib and gzip streams exists on Windows, macOS and Linux alike,
    so a library is needed; miniz is small, has no dependencies and builds the same with MSVC, Clang
    and GCC.

    A build with the experimental `KOMPOU_LINUX_TARGETS` has two more, for reading packages alone (`src/linuxpkg/Unpack.cpp`):
    XZ Embedded and the decoder of zstd, because the tools of the distributions compress with xz and zstd. Kompou does not write
    these formats. XZ Embedded is five C files and reads all that `dpkg-deb` and `rpmbuild` write; liblzma would bring an encoder
    and a build of its own. Of zstd, only `lib/common` and `lib/decompress` are taken out of the archive and built, without assembly and
    with hidden symbols, so that they cannot clash with a zstd that another library brings. Both decoders refuse data that asks for
    more memory than the usual tools do: 64 MB for xz (`xz -9`) and 128 MB for zstd.

### Desktop app

39. **The GUI is a separate executable.** `kompou-gui.exe` is a WIN32 program, so it does not open a
    console. `kompou.exe` stays a console program whose output and exit codes scripts depend on.
    Both link `kompou_lib` and embed the same custom action hosts, so a build from the Editor
    produces the same package as `kompou build`. `KOMPOU_BUILD_GUI=OFF` leaves the app out.
40. **The window is WebView2 through choc, and the page is embedded.** choc loads WebView2 with
    the `WebView2Loader.dll` it embeds and loads from memory, but it has that DLL for x64 and ARM64
    only. The x86 build embeds the x86 loader from the WebView2 SDK's NuGet package (the same
    version, downloaded at configure time with a fixed hash). choc's `CHOC_FIND_WEBVIEW2LOADER_DLL`
    hook takes only a DLL on disk, so `src/gui/WebView2Loader.cpp` writes the loader to
    `%LOCALAPPDATA%\Kompou\` and loads it from there. Before it opens the window, the app asks the
    loader for the runtime version. A missing loader and a missing runtime get different messages.
    The page (`src/gui/web`) is
    plain HTML, CSS and JavaScript with no bundler, embedded in the executable the same way as the
    type definitions. Short calls (read a file, find esbuild) are synchronous bindings. Builds,
    reports, dialogs and table dumps run on one worker thread. When one finishes, the page fetches
    its result from `/data/<id>`, so large JSON does not pass through `ExecuteScript`.
41. **The build pipeline is shared.** `src/pipeline/BuildPipeline.cpp` holds the steps of
    `kompou build` (bundle, evaluate, lower, write, validate, sign). The CLI prints its log lines on
    stderr, and the GUI shows them in the build pane. Each build uses its own work folder.
42. **The Previewer is a report on the tables.** `kompou inspect` (`src/msi/Inspect.cpp`) reads the
    tables of any package and resolves them the way Windows Installer would on this PC: Directory
    rows with the known folders, the per-user redirection of dual-purpose packages, Type 51/35
    actions before CostFinalize, formatted strings, HKMU, WOW6432Node, and conditions with feature
    and component states. Nothing is installed and no custom action runs, so the report works on
    machines where installing is not allowed. The GUI renders the same JSON, which can be tested
    from the command line.
43. **`kompou import` is checked by rebuilding.** `src/msi/Import.cpp` reads a package as a
    snapshot (the same one `kompou diff` compares) and writes the declarations that lowering turns
    back into the same rows. It mirrors the defaults of lowering: a value equal to the default is
    left out (a file id equal to the component id, a short name Kompou would generate itself in the
    same order, a feature title equal to its id), anything else is written out. A row that a
    declaration cannot reproduce exactly stays in `tables`; standard actions that Kompou schedules
    are left to it, other actions keep their sequence numbers. The ctest `import.*` imports every
    package the tests build, rebuilds it and requires `kompou diff` to report no differences, so a
    change to lowering that the import does not follow fails there.
    A `.pkg` or `.dmg` that Kompou built is read back the same way (`src/pkg/Import.cpp`), as the
    inverse of `pkg::lower`. The readers (`src/pkg/Read.cpp` with xar and cpio, `src/dmg/Read.cpp` for
    UDIF, HFS+ and `.DS_Store`) are separate from the writers: a package can be of anyone, so they
    check sizes and checksums, have limits, and refuse what they do not know. The import reads each
    payload twice: first to check every name, link and size, then to write the files. The rebuild must
    have the same bytes, so the ctest `import.pkg-*` and `import.dmg-*` compare files. This import is
    experimental ([macos.md](macos.md#enabling-the-import)): only `KOMPOU_MACOS_IMPORT=ON` compiles the readers, and nothing
    but the command line calls them (the test `macos.import-separation`).
    A `.deb` or `.rpm` that Kompou built comes back as the inverse of `linuxpkg::lower` (`src/linuxpkg/Import.cpp`), with
    `KOMPOU_LINUX_TARGETS=ON`. Nothing in these packages says that Kompou built them, and a mark would be one more thing that can be
    wrong: the import writes the control archive, or the header of the `.rpm`, again from what it understood, and compares the bytes.
    When they differ, the package is read again as one of another tool (`src/linuxpkg/OtherTools.cpp`): the definition installs the same
    files under the same package name, and every difference is a warning or a note. Both imports write through `src/core/OutputFolder.cpp`, which keeps files and links inside the
    output folder.

## Out of scope

Kompou builds one Windows Installer package (.msi) per product, for macOS one installer package
(.pkg) and the disk image that carries it (.dmg), and for Linux, as an experiment, one package per format (.deb, .rpm). These are out of scope;
[cookbook.md](cookbook.md#what-kompou-does-not-build) lists what to do instead.

- **Bundles / bootstrappers** (a setup.exe that installs prerequisites and chains packages). This is
  a product of its own (download, chaining, reboots, its own UI). Prerequisites such as the VC++
  runtime: static linking, app-local DLLs or a launch condition
  ([cookbook](cookbook.md#vc-runtime)).
- **Merge modules**: neither consuming nor creating .msm files. Shared files are shared components
  with a fixed GUID ([cookbook](cookbook.md#shared-components)). The VC++ merge modules are
  deprecated by Microsoft.
- **Patches (.msp)**: major upgrades replace a product; a patch would need the exact tables of the
  previous release (`kompou diff` could be the base for it later).
- **Transforms (.mst)**: one package per language (`--culture`, [localization.md](localization.md))
  instead of a base package with language transforms. Windows Installer does not apply a language
  transform by itself, so it needs a setup program or `TRANSFORMS=` on the command line, and each
  language has to be tested through that path.
- **Embedded UI handlers**: the dialog sets of `ui`, or a silent install.
- **MSIX**: planned as a separate backend that shares the IR.

The macOS installer package and disk image (`--target pkg`, `--target dmg`, [macos.md](macos.md))
are a second backend on the same IR: `src/pkg` checks a definition for macOS and writes the product
archive (xar, Bom, cpio and the Distribution XML, in plain C++ with miniz for deflate), and `src/dmg`
writes the disk image (an HFS+ volume with the `.pkg`, its uninstaller and a `.DS_Store`, compressed into UDIF), so that
every platform builds the same bytes. Signing and notarization go through the macOS signers of
`src/sign` (rcodesign, apple, quill).

The Linux packages (`--target deb`, `--target rpm`, [linux.md](linux.md)) are a third one, `src/linuxpkg`. They are experimental: only `KOMPOU_LINUX_TARGETS=ON` compiles it, and nothing of the
other two depends on it (the test `linux.separation`). It writes the archives itself, so that no
`dpkg-deb` or `rpmbuild` is needed and every platform builds the same bytes. An `.rpm` is signed without `rpmsign`: `gpg` signs the header, and
`src/sign/RpmPackage` puts the signature into the package.

## Limitations / future work

- Dialog texts are built in for English and Japanese only; other languages give every text in
  their strings file (`kompou strings <culture>` writes it in English, to translate). There is no
  dialog designer: extra pages or controls go through `product.table()`.
- No dedicated API for ODBC: use `product.table(...)`. Permissions use MsiLockPermissionsEx only
  (the older LockPermissions table through `product.table(...)`).
- Install/uninstall round trips in CI cover the x64 runner (x64 and x86 packages) and, on the
  Arm64 runner, one ARM64 package with script custom actions (tests/platforms) and the ARM64 packages of
  the [lifecycle tests](build.md#lifecycle-tests); the other ARM64 packages are built and ICE-validated
  but not installed.
- Localisation: one `.msi` per language; multi-language packages (transforms) are not supported. A `.pkg` can have several languages (`macos.pkg.cultures`).
- One version for all component packages of a `.pkg` (`product.version` or `macos.pkg.version`). A `.pkg` of another tool can have
  one for each, which `kompou import` cannot keep: it takes the highest and warns (`KOMPOU8014`). If a product needs them, a
  setting like `macos.pkg.packageIdentifiers` could give them, for example `macos.pkg.packageVersions` (feature id → version). What it
  touches: the PackageInfo and the `pkg-ref` of each package, the check for a newer release, which compares every receipt with
  one version today, the packages that remove a feature, and the import. Without an entry, a package would keep the version of the product, so
  that existing definitions give the same bytes.
