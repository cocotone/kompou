# kompou-gui: Editor and Previewer

`kompou-gui.exe` is the desktop app for Kompou. It has two modes:

- **Editor**: make a package definition or open one (`installer.ts`, `.js` or `.json`), edit it, build it into a `.msi`,
  a `.pkg` or `.dmg` for macOS or a `.deb` or `.rpm` for Linux, and read the diagnostics. A `.msi` you build opens in the Previewer.
- **Previewer**: open any `.msi`, either one you just built or one from somewhere else, and see what
  it would do to this PC, without installing it. It does not open `.pkg`, `.dmg`, `.deb` and `.rpm` files.

```console
> kompou-gui                      # start with the last mode
> kompou-gui installer.ts         # open a definition in the Editor
> kompou-gui path\to\package.msi  # open a package in the Previewer
```

You can also drop a file or a folder on the window.

![kompou-gui: the Editor with its Project, Code, Build and Diagnostics panes](images/gui.svg)

- [The window](#the-window): shortcuts, panes, settings, what opens, new installer, examples, practices, help
- [Editor](#editor): the panes, completion, [where the package goes](#where-the-package-goes),
  [macOS packages](#macos-packages), [Linux packages](#linux-packages), [finding esbuild](#finding-esbuild)
- [Previewer](#previewer): the sections of the report, and [what it cannot know](#what-the-previewer-cannot-know)
- [Building](#building): how to build kompou-gui itself

The app is a separate executable from `kompou.exe`, so no console window opens. It has the same
custom action hosts embedded, so builds are the same as `kompou build`.

| System | What the app is |
| ------ | --------------- |
| Windows | `kompou-gui.exe`. It needs the Microsoft Edge WebView2 Runtime, which is part of Windows 11 and current Windows 10. If the runtime is missing, the app says so and offers the download page. The WebView2 loader (`WebView2Loader.dll`) is inside the executable; the x86 build writes it to `%LOCALAPPDATA%\Kompou\` and loads it from there. |
| macOS | `kompou-gui.app`: WKWebView instead of WebView2, ⌘ instead of Ctrl, Finder instead of Explorer ([what differs](platforms.md#kompou-gui-on-macos)). |
| Linux | `kompou-gui` with the distribution's WebKitGTK, in the `-gui` `tar.gz`, the `.deb` and the `.rpm` ([platforms.md](platforms.md#kompou-gui-on-linux)). |

## The window

| Shortcut | What it does |
| -------- | ------------ |
| Ctrl+1, Ctrl+2 | switch to the Editor, to the Previewer |
| Ctrl+3, Ctrl+4 | hide or show the left pane, the right pane |
| Ctrl+O, Ctrl+Shift+O | open a definition, a package |
| Ctrl+W | close the project or the package shown |
| Ctrl+S, Ctrl+B | save the file, build the package |
| Ctrl+, | settings |

**Closing.** Ctrl+W, or the × next to the project's or the package's name at the top of the left pane, goes back to the
start page of the mode; the other mode keeps what it has open. The app asks first when the project has unsaved changes,
and so it does when you open another definition or close the window. A build that runs goes on, but its result is not
shown.

**Recent files.** Before a file is open, each mode lists the files opened last (up to eight definitions and eight
packages); click one to open it again. A right click on one opens it, shows it in Explorer, copies its path or removes it
from the list, and **Clear** empties the list. The files themselves are not touched.

**Panes.** The panes beside the code and the report can be hidden and resized: Project (left) and Build with its
diagnostics (right) in the Editor, the list of sections (left) in the Previewer. The two pane buttons in the top
bar, or Ctrl+3 (left) and Ctrl+4 (right), hide a pane and show it again. Drag the edge of a pane to change its width, or
move it with the arrow keys when it has the focus; a double click gives the first width back, and an edge dragged to the
side of the window hides the pane. The app keeps the panes and their widths for the next start. In a window too
narrow for these widths, the panes are shown narrower.

While the Build pane is hidden, Ctrl+B still builds, and the status bar below the code
shows the result; click it to show the pane.

**Settings.** The gear in the top bar (Ctrl+,) has what is for every project, and the app keeps it for the next start. **Theme**
is the light theme, the dark theme or the system's (the default, which also follows a change while the app runs). **esbuild**
is the program that compiles TypeScript definitions ([below](#finding-esbuild)). What is for one project, such as the package it
is built into, is in its panes.

**What opens.** The app opens package definitions (`.ts`, `.mts`, `.cts`, `.js`, `.mjs`, `.cjs` and
`.json`) in the Editor and `.msi` packages in the Previewer. The Open dialogs show only these files.
Other files, dropped or given on the command line, are refused with a message. So are the project's
other files: `tsconfig.json`, `package.json`, `msi.d.ts`, and the `.tables.json` and `.ir.json` that a
build writes. A folder, dropped or given on the command line, opens its `installer.ts` (or another `installer.*`, or its only
definition). If the folder has several definitions, the Open dialog starts in it. A recent file that
no longer exists is removed from the list when you click it.

**Where the Open dialogs start.** Definitions and packages each have their own folder: the folder of
the last file of that kind that you opened yourself (with the dialog, from the recent list, by
dropping it, or on the command line). A package that a build opens does not count. Before there is
one, the dialog starts at the open project or package, or at the folder of the latest recent file. If
the folder no longer exists, the dialog starts in the nearest folder above it. On Windows (and with
GTK's own dialog on Linux), the folders of the recent files are also listed in the dialog's navigation
pane. The esbuild dialog starts in the folder of the esbuild in use.

**New installer.** **New installer…** in the top bar, and on the Editor's start page, starts a project. It asks for:

- **Project name** and **Location**: the app makes a folder with the project's name in the location, and writes only into
  that folder. The form shows its path. A folder of that name with files in it is not used: the form says so. The name is one that
  Windows, macOS and Linux all take. The location stays for the next project.
- **Package**: one definition for Windows and macOS (`.msi`, `.pkg` and `.dmg`), or one for a single package, as
  `kompou init` and its `--target` ([cli.md](cli.md#init)). A kompou-gui with the experimental
  [Linux targets](linux.md#enabling-the-linux-targets) offers `.deb` and `.rpm` too, and one without the
  [macOS targets](macos.md#a-kompou-without-the-macos-targets) no macOS packages.

The app writes `installer.ts` with a new `upgradeCode`, `msi.d.ts`, `tsconfig.json` and the `README.txt` that the
definition installs, and opens the definition. It does not write `package.json`, which only projects that use
Node.js need. A definition for every package opens with `.msi` chosen as the package to build on Windows and Linux, and `.pkg` on macOS.

For a kind of product that a practice describes, start from the practice instead (below).

**Examples.** The **Examples** menu in the top bar, and the Editor's start page, list the examples
that come with Kompou (`examples/` in the release), each with the first paragraph of its comment. Opening
one copies its folder to `Documents\Kompou Examples\<name>`, with the `msi.d.ts` of this version
next to it for the copy's `tsconfig.json`, and opens the copy. The copy is yours to edit and build;
the release's folder can be read-only and stays as it was shipped. If you copied the example before,
the app asks whether to open that copy (with your changes) or to make a new copy (`<name> 2`, ...).
What each example shows: [examples/README.md](../examples/README.md).

The app finds the examples next to the program, or in a folder above it: in the Windows zip,
`kompou-gui.app/Contents/Resources` on macOS, the Linux `tar.gz`, `/usr/share/kompou/examples` for the
`.deb` and `.rpm` packages, and the source tree. `KOMPOU_EXAMPLES` sets another folder. Without examples, the menu
is not shown.

![kompou-gui: opening an example copies it to Documents\Kompou Examples first](images/examples-workspace.svg)

**Practices.** **Practices** in the top bar opens a dialog that lists the practices: how a kind of product is
installed, with the sources of each fact ([practices.md](practices.md)). Kompou's own
come with it. Yours are read first, and one with the same id is used instead of Kompou's. Add a
practice file or a folder of them with **Add a practice…** or **Add a folder…** (the same list as
`kompou practices add`), or put them in `Documents\Kompou Practices` (**Open my folder**). The dialog
also lists the practices that are not used and the files it could not read, with the reason.

**New installer…** on a practice, in this dialog, asks its questions, and the project name and location as above: the names, the formats, the scope, and a
folder only an SDK documents when that format is chosen. A format of another platform, such as Audio Unit in a
practice for Windows, is not offered, and the form says why. The app then writes `installer.ts`, `msi.d.ts` and
`tsconfig.json` into the project's folder, as `kompou init --practice` does (without its `package.json`), and opens the definition. A definition from a practice for macOS (`audio-plugin-macos`)
opens with `.pkg` chosen as the package to build, and one from a practice for Linux (`audio-plugin-linux`) with `.deb` in a kompou-gui that has the
experimental [Linux targets](linux.md#enabling-the-linux-targets).

![kompou-gui: Practices › New installer…, the form, and the new installer.ts in the Editor](images/gui-new-installer.svg)

**Help.** The **?** menu at the right end of the top bar opens the documentation, the official repository, the
release notes and the issues on GitHub in your browser. **About Kompou** shows the version, the system and CPU this
kompou-gui is built for, and the license.

**Check for updates…** asks GitHub for the latest release (one anonymous request to `api.github.com`) and compares it
with this version. When there is a newer one, it names the package for your system, says so if that package is not on
the release yet, and has a button for the release page. It does not download or install anything. kompou-gui makes this
request only when you choose the command, never on its own.

## Editor

**Project** (left) shows the name of the entry's folder, its path, and its files as a tree, without the names that start
with a dot. A click opens and closes a folder; the ones with files to edit are open at first.

- The definition files (`.ts`, `.js` and the like, in the entry's folder and two levels below it, without
  `node_modules`) open in the code editor. The other files are dimmed and only to be seen.
- The tree follows the disk; to add, rename, move or delete files, use Explorer (Finder on macOS).

**Code** is a code editor ([CodeMirror 6](https://codemirror.net/)) with TypeScript, JavaScript and JSON highlighting,
line numbers, bracket matching, folding, search and replace (Ctrl+F), multiple cursors and undo per file.

- Tab indents, Enter keeps the indentation. Files keep their line ends (CRLF or LF) when saved.
- The diagnostics of the last build are underlined in the code and marked next to the line numbers; hover over them to
  read them.
- **Text** sets how the code looks, in every file: the size (also Ctrl++ and Ctrl+-, and Ctrl+0 for the first size), the
  space between letters, the line height, whether long lines are wrapped, and whether spaces are shown as dots and tabs
  as arrows, with trailing whitespace marked.
- **Open in external editor** opens the file in VS Code at the cursor line (`code -g`). Without VS Code, it uses the
  file's default editor.

**Build** (right) runs the same pipeline as `kompou build` and writes `<entry name>.msi`
([where](#where-the-package-goes)).

- The list next to **Build** chooses the package, as `--target` does: `.msi`, `.pkg` or `.dmg` ([macOS](#macos-packages)),
  and `.deb` or `.rpm` in a kompou-gui that has these experimental targets ([Linux](#linux-packages)).
- **ICE validation** adds `--validate` (`.msi` only, on Windows only). It is off at first.
- With **Build on save**, every save rebuilds the package, including changes saved in another editor. It is on at first.
- The package and these two choices are kept for each definition.
- After a build, **Show in Previewer** switches to the package (`.msi` only) and **Show in Explorer** selects it in a
  folder window.
- **Log**, closed by default, holds the full output of the build.

**Diagnostics** (below Build) lists every error and warning, with its code, location, message and fix. **Line N** jumps to
the line it is about. For esbuild errors that line comes from the message. For definition errors the app searches the
entry file for the keys in the location, such as `directories.BINFOLDER.parent`.

**Completion.** The Code pane offers names while you type, and with Ctrl+Space, in TypeScript, JavaScript and JSON
definitions: the keys an object can have, with the required ones first, the values of a string such as `directory` or
`feature`, with the directories and features of your definition, the `session` of a custom action, and the names of the
project files you import. After the colon of a key it offers what the value can be: the strings its type names, `true`
and `false`, and the brackets of an object or a list, which open the list again for what goes between them. For a
GUID, such as `upgradeCode`, it offers a new one, as long as the value is empty. A value that is free text, such as a
name, has no suggestions. In JSON, names are inserted in quotes.

The type and the comment of the selected entry are shown next to the list. Enter or Tab takes the entry, Esc closes the
list. On macOS, where Ctrl+Space can be the shortcut that switches the input source, Option+I opens the list too.

In the path of a file (`file`, `files`, `source`, `icons`, `binaries`, `script`, the pictures and texts of `ui` and
`macos`, the scripts of `linux`, `importDirectory()` and `importRegFile()`), the list shows the folder typed so far, from the definition's folder,
one level at a time; taking a folder goes into it, and `../` leaves the project. Files of the usual type come first, such
as `.ico` for an icon. Absolute paths and paths written with `\` are not completed.

The list button above the code turns completion off, or parts of it: opening the list while you type (when off, only Ctrl+Space
opens it), opening it after a colon, the files and folders in paths, new GUIDs, and the description next to the list.
Everything is on at first. A change applies at once, to every definition, and is kept for the next start.

The names come from TypeScript's own language service and the `msi.d.ts` of this
kompou-gui, so completion needs no Node.js, no `npm install` and no `msi.d.ts` in the project. npm packages and files
outside the project's folder are not read: names imported from them have no completion.

Unsaved edits are kept per file while you switch files. A build saves every changed file first. If
a file changes on disk while you have unsaved edits in it, a banner offers **Reload** or **Keep my
changes**. Files you have not edited are reloaded silently.

### Where the package goes

A build of the Editor writes the package to a folder `kompou-out` next to the definition, one per kind of package:
`kompou-out\msi\installer.msi` or `kompou-out\rpm\installer.rpm` for `installer.ts`. **Output** in the Build pane shows
the path. **Change…** next to it chooses another folder, which is kept for the definition and used for all of its packages;
**Reset** goes back to the first one. A build makes the folder when it is not there, and replaces the package of the build
before. `importDirectory()` leaves `kompou-out` out ([definition.md](definition.md#importdirectory)), but not a folder that
you choose: do not choose one that the definition installs, or the next package has this one in it.

`kompou build` without `-o` still writes the package next to the definition, as the Editor did up to v1.4.0: an
`installer.msi` there is not the one the Editor builds now.

### macOS packages

With `.pkg` or `.dmg` chosen next to **Build**, the Editor builds the macOS installer package or the disk image of the
definition, on Windows, macOS and Linux alike, as `kompou build --target pkg` or `dmg` does ([macos.md](macos.md)). The
choice is kept for each definition; a definition without one is built into a `.msi`. The definition has to be written for
macOS too: it needs `macos.pkg.identifier` and macOS folders, with `target()` for what differs from Windows. What it
lacks is in the diagnostics.

- A `.pkg` gets its uninstaller next to it, `Uninstall <entry name>.pkg`. In a `.dmg`, both are inside.
- The packages are not signed. Sign them on the command line, with `--signing` ([signing.md](signing.md#macos-packages)).
- The Previewer does not read them. **Show in Explorer** (Finder on macOS) selects the file.
- A kompou-gui built without the macOS targets ([macos.md](macos.md#a-kompou-without-the-macos-targets)) does not list them.

### Linux packages

The Linux targets are experimental: the released kompou-gui is built without them and does not list them
([linux.md](linux.md#enabling-the-linux-targets)).

With `.deb` or `.rpm` chosen, the Editor builds the package for Debian and Ubuntu or for Fedora, RHEL and openSUSE, on Windows, macOS
and Linux alike, as `kompou build --target deb` or `rpm` does ([linux.md](linux.md)). The definition needs `linux.packageName`,
`linux.maintainer` and Linux folders, and for an `.rpm` also `linux.rpm.license`.

- The packages are not signed. Sign an `.rpm` on the command line, with `--signing` ([linux.md](linux.md#signing)).
- The Previewer does not read them. **Show in Explorer** selects the file.

### Finding esbuild

The search is the same as for the CLI ([cli.md](cli.md#build)): `KOMPOU_ESBUILD`, then the `node_modules` of the
project, then `esbuild.exe` next to `kompou-gui.exe` (in the release zip, and copied there by `scripts/build-gui.bat`),
then `node_modules` above the executable, then `PATH`.

The Settings menu shows which `esbuild.exe` it found for the open definition. **Change…** next to it sets another one, for every definition; **Reset** goes back to the one that the
search finds. When a definition needs one and none is found, the Build pane says so, and **Choose…** there sets one.

## Previewer

The Previewer reads the tables of the package and shows the result per topic. It uses the same
report as `kompou inspect` (see [cli.md](cli.md#inspect)). Paths are resolved the way Windows
Installer would resolve them on this PC, for this user.

| Section | Shows |
| ------- | ----- |
| Overview | counts, the folders the package creates, the Programs and Features entry, scope and admin rights, upgrade behaviour, custom actions, and launch conditions that would stop the installation on this PC |
| Files & folders | a folder tree of every file, shortcut, INI file, duplicated, moved or copied file (DuplicateFile, MoveFile) and font, with folders created even when empty and files deleted on install or uninstall (RemoveFile) |
| Registry | a key tree of every value, with the type, the resolved data, the 32-bit or 64-bit view (WOW6432Node), key creation and deletion, and RemoveRegistry rows |
| Shortcuts, Environment variables, Services, File types & COM, INI files | one row or card per entry (COM: classes and type libraries), with resolved paths and what happens on uninstall |
| Custom actions | what each action is (for example "DLL stored in the package" or "Kompou JavaScript custom action"), whether it runs immediate, deferred, rollback or commit, whether it runs as SYSTEM, where it is scheduled, its condition, and whether it runs on a first installation and on uninstall. The script is shown for Kompou, JScript and VBScript actions. **Hide the N Kompou helper action(s)** hides the small actions Kompou adds next to its script actions (they pass the data of a script to its deferred action), so that the list shows your own actions. |
| Sequences | the InstallUISequence and InstallExecuteSequence actions, with a description of each standard action. You can filter them to what runs on install or on uninstall. |
| Conditions & searches | launch conditions with whether they pass on this PC, and AppSearch entries with what they look for |
| Upgrades | the Upgrade table rows: what is removed, what is detected, whether a downgrade is blocked, and when RemoveExistingProducts runs |
| After uninstall | what stays on the PC: permanent components, components without a GUID, environment variables that are not removed, services that are not deleted, deferred custom actions, plus Windows Installer's own records |
| Dialogs | the installer dialogs for each state (install, change, repair, remove, resume), drawn like `kompou preview` |
| Tables | every table and row, with a filter. Tables that no other section covers are marked **raw**. |

**Features.** The feature tree on the left starts with the features a default installation gets
(Level ≤ INSTALLLEVEL, after the Condition table). Clear or set a check box to see what changes.
Entries that would not be installed are grey. Their component's condition is also evaluated.

**Install for.** For a dual-purpose package (`ALLUSERS=2`), **All users** and **Current user**
switch between Program Files and `%LOCALAPPDATA%\Programs`, the common and per-user Start menu, and
HKLM and HKCU for `HKMU` registry values. Packages that are per-machine or per-user only show their
fixed scope.

**Folders & properties.** This dialog lists the folders whose id is a public property (for
example `INSTALLFOLDER`), so you can try another location. You can also set any other property, as
you would with `msiexec PROPERTY=value`. Every section then shows the result.

### What the Previewer cannot know

The report comes from the tables. Some things are only known while an installation runs:

- Values found by AppSearch are unknown, so conditions that use them are evaluated without them
  (marked "depends on a search").
- Custom actions are listed, not run. What a DLL or EXE action changes is not shown.
- Feature and component states in conditions (`&Feature`, `$Component`) assume a full installation
  (install) or a full removal (uninstall).
- `VersionNT` and similar properties describe this PC. Windows Installer reports Windows 8.1 and
  later as `VersionNT` 603.

## Building

`scripts/build-gui.bat` builds `kompou-gui.exe` and copies it to `.out\gui\x64\`, with `esbuild.exe` and
its license from `node_modules` (run `npm ci` first; without it, esbuild is skipped with a warning;
on an ARM64 PC the x64 `esbuild.exe` is downloaded, see `tools/resolve-esbuild.bat`). The app is built with the
rest of the tree (`cmake --build --preset x64-release`). To skip it, configure with
`-DKOMPOU_BUILD_GUI=OFF`.

The page is in `src/gui/web` (`index.html`, `style.css`, `app.js`, `editor.js`, `completion.js`,
`completion-worker.js`, `previewer.js`, `codemirror.js` and `typescript.js`), and it is embedded in the
executable. `codemirror.js` is the code editor, bundled from the CodeMirror packages that `package-lock.json`
pins by `node tools/bundle-codemirror.mjs`, which also writes their license texts to
`third_party/licenses/CodeMirror.txt`. Both files are committed, so building kompou-gui needs no Node.js; after
changing the CodeMirror packages (or what `editor.js` takes from them, listed in the script), run it again and
commit both. `typescript.js`, the TypeScript language service with the type definitions of ES2020 (4 MB), is
made the same way by `node tools/bundle-typescript.mjs`, with `third_party/licenses/TypeScript.txt`; run it
after changing the version of TypeScript. It runs in a worker (`completion-worker.js`), so the editor does not
wait for it. The C++ side is in `src/gui`. `GuiApp.cpp` is the bridge between the page and Kompou: short calls
are answered directly, and builds, reports, dialogs and table dumps run on a worker thread. Setting
`KOMPOU_GUI_DEVTOOLS=1` turns on the WebView2 developer tools in a Release build.

The look follows the [Windows 11 design guidelines](https://learn.microsoft.com/windows/apps/design/)
(Fluent): Segoe UI Variable and its type ramp, 4px corners for controls and 8px for the content
layer and dialogs, spacing on a 4px grid, and the WinUI 3 light and dark theme colours. The accent
colour is the user's Windows accent colour, and the title bar follows the app's light or dark theme
with the same colour as the app's top bar. The comment at the top of `style.css` lists the rules.
