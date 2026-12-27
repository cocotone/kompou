# Installer dialog showcase

Eight small packages, one per dialog set plus three customisation examples. They all install the
same four features (one of them with a folder you can change in the feature tree), so you can
compare the wizards side by side.

| Package | `ui.dialogs` | What it shows |
| ------- | ------------ | ------------- |
| [simple.ts](simple.ts) | `"simple"` | license and Install button on the first page |
| [folder.ts](folder.ts) | `"folder"` | destination folder with a Browse dialog, launch box unchecked, `exitText` |
| [features.ts](features.ts) | `"features"` | feature tree with a per-feature folder (`configurableDirectory`) and Disk Usage |
| [setup-type.ts](setup-type.ts) | `"setupType"` | Typical / Custom / Complete; Samples (level 2) only in Complete and Custom |
| [scope.ts](scope.ts) | `"scope"` | `scope: "perUserOrMachine"`: just for you, or everyone (UAC shield on Install) |
| [japanese.ts](japanese.ts) | `"setupType"` | built-in Japanese texts (`language: 1041` = culture ja-JP, code page 932), license from UTF-8 text |
| [branded.ts](branded.ts) | `"folder"` | your own bitmaps, Segoe UI, replaced texts (`strings`) |
| [pages.ts](pages.ts) | `"setupType"` | pages of your own (`ui.pages`): an edition choice after the license, connection settings before Install |

[_shared.ts](_shared.ts) holds the directories, features and components they share; the
[assets](assets) folder has the license files and the bitmaps of the branded package.

![The pages of each dialog set](../../docs/images/ui-flows.svg)

## Build, look, install

```console
> npm ci                                    # esbuild (once, at the repository root)
> kompou build examples/ui-showcase/setup-type.ts -o out/setup-type.msi --validate
> kompou preview out/setup-type.msi -o out/setup-type-preview      # every dialog as SVG + index.html
> kompou preview out/setup-type.msi --state remove -o out/setup-type-remove
> msiexec /i out/setup-type.msi                  # the real thing
> msiexec /x out/setup-type.msi                  # uninstall (or run /i again for the maintenance pages)
```

The pictures on this page come from `kompou preview`, which renders the Dialog and Control tables
without installing anything. Text is measured with the Windows fonts and the controls follow the
Windows 11 look, so the pictures match the real dialogs closely (anti-aliasing aside). To regenerate them, run
`node tools/make-ui-previews.mjs` after building kompou. The full test run also walks through the real dialogs of these
packages (`ui-walk` job) and uploads screenshots.

## simple

One page with the license and an **Install** button, then progress and finish. The license page
needs `ui.license`; without it the first page is a plain welcome page.

<p>
<img src="../../docs/images/ui/simple/WelcomeLicenseDlg.svg" width="360" alt="simple: license and Install">
<img src="../../docs/images/ui/simple/ProgressDlg.svg" width="360" alt="simple: progress">
<img src="../../docs/images/ui/simple/ExitDlg.svg" width="360" alt="simple: finish with launch check box">
</p>

```ts
ui: { dialogs: "simple", license: "assets/LICENSE.rtf", launch: { file: "README", text: "&View the README" } }
```

## folder

Welcome → license → destination folder → ready. **Change…** opens the Browse dialog for the
folder named by `ui.installDirectory` (default: `INSTALLFOLDER`).

<p>
<img src="../../docs/images/ui/folder/WelcomeDlg.svg" width="360" alt="folder: welcome">
<img src="../../docs/images/ui/folder/FolderDlg.svg" width="360" alt="folder: destination folder">
<img src="../../docs/images/ui/folder/BrowseDlg.svg" width="360" alt="folder: browse for a folder">
<img src="../../docs/images/ui/folder/VerifyReadyDlg.svg" width="360" alt="folder: ready to install">
</p>

## features

The feature tree lets the user switch features on and off. **Browse…** changes the folder of a
feature that has `configurableDirectory` (here *Command-line tools*); **Disk Usage** shows the
space needed on each drive.

<p>
<img src="../../docs/images/ui/features/CustomizeDlg.svg" width="360" alt="features: custom setup">
<img src="../../docs/images/ui/setup-type/DiskCostDlg.svg" width="360" alt="disk usage">
</p>

## setupType

**Typical** installs the features whose level is at most `INSTALLLEVEL` (1), **Complete**
installs everything, and **Custom** opens the feature tree. With a feature tree, the maintenance
pages also offer **Change**.

<p>
<img src="../../docs/images/ui/setup-type/WelcomeDlg.svg" width="360" alt="setupType: welcome">
<img src="../../docs/images/ui/setup-type/LicenseDlg.svg" width="360" alt="setupType: license">
<img src="../../docs/images/ui/setup-type/SetupTypeDlg.svg" width="360" alt="setupType: setup type">
<img src="../../docs/images/ui/setup-type/CustomizeDlg.svg" width="360" alt="setupType: custom setup">
<img src="../../docs/images/ui/setup-type/VerifyReadyDlg.svg" width="360" alt="setupType: ready to install">
<img src="../../docs/images/ui/setup-type/ExitDlg.svg" width="360" alt="setupType: finish">
</p>

Run the package again once it is installed (`kompou preview --state change`, `repair`, `remove`):

<p>
<img src="../../docs/images/ui/setup-type/MaintenanceWelcomeDlg.change.svg" width="360" alt="maintenance welcome">
<img src="../../docs/images/ui/setup-type/MaintenanceTypeDlg.change.svg" width="360" alt="change, repair or remove">
<img src="../../docs/images/ui/setup-type/VerifyReadyDlg.repair.svg" width="360" alt="ready to repair">
<img src="../../docs/images/ui/setup-type/VerifyReadyDlg.remove.svg" width="360" alt="ready to remove (UAC shield)">
</p>

## scope

A dual-purpose package (`product.scope: "perUserOrMachine"`). The scope page decides whether the
product goes to `%LOCALAPPDATA%\Programs` (no administrator rights needed) or to Program Files
for every user; the folder page follows that choice, and Install shows the UAC shield only for
the per-machine choice.

<p>
<img src="../../docs/images/ui/scope/ScopeDlg.svg" width="360" alt="scope: installation scope">
<img src="../../docs/images/ui/scope/FolderDlg.svg" width="360" alt="scope: destination folder">
<img src="../../docs/images/ui/scope/VerifyReadyDlg.svg" width="360" alt="scope: ready to install">
</p>

```ts
product: { ...product("scope", "{A829DAA6-4594-4547-AD95-D57539B50554}"), scope: "perUserOrMachine" },
ui: { dialogs: "scope", license: "assets/LICENSE.rtf" },
```

## pages

Two pages of our own (`ui.pages`) in the `setupType` wizard: an edition page after the license
(radio buttons and a drop-down list) and a connection page in front of the ready page (edit boxes,
a password box and a check box; Next stays disabled while the server name is empty). Typical and
Complete skip the feature tree and go straight to the connection page. The values are written to
the registry.

<p>
<img src="../../docs/images/ui/pages/EditionDlg.svg" width="360" alt="pages: edition">
<img src="../../docs/images/ui/pages/ConnectionDlg.svg" width="360" alt="pages: connection">
</p>

```ts
pages: {
  EditionDlg: { after: "LicenseDlg", title: "Edition", controls: [{ type: "radioButtons", property: "EDITION", choices: [...] }, ...] },
  ConnectionDlg: { title: "Connection", nextCondition: 'SERVER <> ""', controls: [{ type: "edit", property: "SERVER", ... }, ...] },
},
```

## japanese

`product.language: 1041` selects the culture ja-JP: the built-in Japanese texts, the MS UI Gothic
font and the database code page 932. (`kompou build --culture ja-JP` does the same without
`product.language`; see [localization.md](../../docs/localization.md).) A UTF-8 `.txt` license is
converted to RTF for you.

<p>
<img src="../../docs/images/ui/japanese/WelcomeDlg.svg" width="360" alt="Japanese: welcome">
<img src="../../docs/images/ui/japanese/LicenseDlg.svg" width="360" alt="Japanese: license">
<img src="../../docs/images/ui/japanese/SetupTypeDlg.svg" width="360" alt="Japanese: setup type">
<img src="../../docs/images/ui/japanese/CustomizeDlg.svg" width="360" alt="Japanese: custom setup">
<img src="../../docs/images/ui/japanese/ProgressDlg.svg" width="360" alt="Japanese: progress">
<img src="../../docs/images/ui/japanese/ExitDlg.svg" width="360" alt="Japanese: finish">
</p>

## branded

Your own 493 × 58 banner and 493 × 312 background (`bannerBitmap`, `dialogBitmap`), another font,
and replaced texts. Every built-in text has an id (see [docs/ui.md](../../docs/ui.md#texts)).

<p>
<img src="../../docs/images/ui/branded/WelcomeDlg.svg" width="360" alt="branded: welcome">
<img src="../../docs/images/ui/branded/LicenseDlg.svg" width="360" alt="branded: license">
<img src="../../docs/images/ui/branded/FolderDlg.svg" width="360" alt="branded: destination folder">
<img src="../../docs/images/ui/branded/ExitDlg.svg" width="360" alt="branded: finish">
</p>

```ts
ui: {
  dialogs: "folder",
  license: "assets/LICENSE.rtf",
  bannerBitmap: "assets/banner.bmp", // 493 x 58
  dialogBitmap: "assets/dialog.bmp", // 493 x 312, text starts 180 px from the left
  font: { face: "Segoe UI", size: 8 },
  strings: { WelcomeTitle: "Let's set up [ProductName]", ExitTitle: "All done!" },
  exitText: "Thanks for trying the Kompou UI showcase.",
},
```

## The dialogs every set contains

Progress, the end pages, and the small dialogs Windows Installer opens by itself.

<p>
<img src="../../docs/images/ui/setup-type/PrepareDlg.svg" width="360" alt="preparing">
<img src="../../docs/images/ui/setup-type/ProgressDlg.svg" width="360" alt="installing">
<img src="../../docs/images/ui/setup-type/ResumeDlg.resume.svg" width="360" alt="resuming an interrupted installation">
<img src="../../docs/images/ui/setup-type/UserExitDlg.svg" width="360" alt="cancelled">
<img src="../../docs/images/ui/setup-type/FatalErrorDlg.svg" width="360" alt="failed">
<img src="../../docs/images/ui/setup-type/FilesInUse.svg" width="360" alt="files in use">
<img src="../../docs/images/ui/setup-type/MsiRMFilesInUse.svg" width="360" alt="files in use (Restart Manager)">
<img src="../../docs/images/ui/setup-type/OutOfDiskDlg.svg" width="360" alt="out of disk space">
<img src="../../docs/images/ui/setup-type/OutOfRbDiskDlg.svg" width="360" alt="out of disk space, rollback can be disabled">
<img src="../../docs/images/ui/setup-type/CancelDlg.svg" width="240" alt="cancel?">
<img src="../../docs/images/ui/setup-type/WaitForCostingDlg.svg" width="240" alt="waiting for costing">
<img src="../../docs/images/ui/setup-type/ErrorDlg.svg" width="240" alt="error message">
</p>
