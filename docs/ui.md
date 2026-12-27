# Installer dialogs

Without `ui`, a package shows Windows Installer's basic progress window (or nothing with `/qn`).
With `ui`, Kompou generates a complete wizard: welcome, license, folder or feature selection,
progress, finish, the maintenance pages (change / repair / remove) and every small dialog
Windows Installer opens by itself (cancel, files in use, out of disk space, errors).

```ts
export default defineProduct({
  product: { name: "My App", manufacturer: "My Company", version: "1.0.0", upgradeCode: "{…}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "My App" } },
  features: { Main: { title: "My App" } },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "bin/app.exe", id: "AppExe" } } },
  ui: {
    dialogs: "folder",
    license: "LICENSE.rtf",
    launch: { file: "AppExe" },
  },
});
```

The dialogs are original layouts and texts written for Kompou. Every dialog set passes ICE
validation with 0 errors and 0 warnings; the [UI showcase](../examples/ui-showcase/README.md)
builds one package per set and shows every page.

- [Dialog sets](#dialog-sets) and [options](#options): what to write in `ui`
- [Install, resume and maintenance](#install-resume-and-maintenance): which page comes when, and the properties the
  choices are kept in
- [Layout and branding](#layout-and-branding), [Texts](#texts) (with every text id)
- [Pages of your own](#pages-of-your-own)
- [Install scope](#install-scope)
- [What gets generated](#what-gets-generated): the tables
- [Previewing dialogs](#previewing-dialogs), [Layout checks](#layout-checks),
  [Testing the real dialogs](#testing-the-real-dialogs)
- [Diagnostics](#diagnostics)

## Dialog sets

![The pages of each dialog set](images/ui-flows.svg)

| `dialogs` | Pages | Use it when |
| --------- | ----- | ----------- |
| `"simple"` | license + Install on one page → progress → finish | there is nothing to choose |
| `"folder"` | welcome → license → folder (Browse) → ready | users may pick the folder |
| `"features"` | welcome → license → features (Browse, Disk Usage) → ready | users pick features; features with `configurableDirectory` get their own folder |
| `"setupType"` | welcome → license → Typical / Custom / Complete → (features) → ready | most users take the default, some customise |
| `"scope"` | welcome → license → scope → folder → features → ready | a dual-purpose package (`scope: "perUserOrMachine"`) |

The license page appears only when `ui.license` is set. The maintenance pages offer **Change**
only in the sets with a feature tree (`features`, `setupType`, `scope`), and for those sets
`arp.noModify` defaults to `false`, so *Apps & features* shows a Modify button.

The sets were called `minimal`, `installDir`, `featureTree`, `mondo` and `advanced` before
v0.4.1. The old names still build, with warning `KOMPOU1212`; so do the renamed text ids
`WelcomeEulaTitle` (now `WelcomeLicenseTitle`) and `InstallDirTitle`, `InstallDirDescription`,
`InstallDirLabel` (now `FolderTitle`, `FolderDescription`, `FolderLabel`).

## Options

| Key | Default | |
| --- | ------- | - |
| `dialogs` | required | one of the sets above |
| `license` | none (no license page) | `.rtf` (ASCII RTF, as WordPad and Word save it) or a UTF-8 `.txt` / `.md` file, converted to RTF |
| `installDirectory` | `INSTALLFOLDER`, else the only top-level directory | the directory id users may change (`folder`, `scope`); must be UPPERCASE |
| `bannerBitmap` | generated | 493 × 58 `.bmp` at the top of the inner pages |
| `dialogBitmap` | generated | 493 × 312 `.bmp` behind the welcome and finish pages; text starts 180 px from the left |
| `font` | the strings file's `font`, else Tahoma 8 (MS UI Gothic 9 for Japanese) | `{ face, size? }` for every text; titles are one point larger and bold |
| `launch` | none | finish-page check box that starts an installed file: `{ file, text?, arguments?, checked? }` |
| `exitText` | none | extra text on the finish page (formatted: `[ProductName]` works) |
| `strings` | built-in | replace any built-in text by id, see [Texts](#texts) |

`launch.file` is a file id (`id` on a file, or the id of a single-file component). An `.exe` is
started directly with `arguments`; any other file opens with its default program (for example a
README in the text editor). The box is checked unless `checked: false`, and nothing is launched
after a repair or removal.

## Install, resume and maintenance

![Which dialog Windows Installer shows first](images/ui-states.svg)

InstallUISequence picks the first page: the welcome page for a new install, ResumeDlg when an
interrupted install is resumed, and MaintenanceWelcomeDlg when the product is already installed.
Every path ends on ProgressDlg and one of three end pages: ExitDlg (success), UserExitDlg
(cancelled) or FatalErrorDlg (failed). AdminUISequence (`msiexec /a`) shows the progress and end
pages only.

What the user chose is kept in properties you can use in your own conditions and custom actions:

| Property | Values |
| -------- | ------ |
| `KompouUIMode` | `Change`, `Repair`, `Remove` (maintenance), `Install` (resume) |
| `KompouUISetupType` | `Typical`, `Custom`, `Complete` (`setupType`) |
| `KompouUIScope` | `perUser`, `perMachine` (`scope`) |
| `LicenseAccepted` | `1` once the license check box is ticked |
| `KompouUILaunch` | `1` when the launch box is checked |
| `KompouUIInstallDir` | the id of the directory the folder page changes |

## Layout and branding

![Anatomy of a page](images/ui-anatomy.svg)

Every page is 370 × 270 dialog units with Back / Next / Cancel at the bottom. Welcome and finish
pages draw `dialogBitmap` over the whole top area and put their text 135 dialog units (180 px)
from the left, so keep that part of your picture quiet. The other pages draw `bannerBitmap` as a
strip behind the title. Without your own bitmaps, Kompou generates a plain blue design.

Text styles are `KompouUI_Font_Normal`, `KompouUI_Font_Title` (bold, +1 pt), `KompouUI_Font_Bigger`
(bold, +4 pt) and `KompouUI_Font_OnBitmap` (the normal font in black, for texts over the bitmaps). A replaced text can pick one with a prefix, for example
`strings: { ExitTitle: "{\\KompouUI_Font_Bigger}All done!" }`.

## Texts

The dialog texts follow the culture of the build (`--culture`, else `product.language`, see
[localization.md](localization.md)). English and Japanese texts are built in; for any other
language, `strings/<culture>.json` gives all of them (`kompou strings de-DE -o strings/de-DE.json`
writes the file with every id, to translate). Each text has an id; the texts are taken, from
lowest to highest priority, from the built-in set, the `ui` section of the strings file, and
`ui.strings` of the definition.

The texts are formatted, so `[ProductName]` and other properties work. Keep the `&` that marks the
access key of buttons and check boxes, and give each control of a dialog a different key. Square
brackets are property references, which is why the Japanese texts quote button names with 「」.

`[ProductName]` and `[LogonUser]` are filled in by Windows Installer. Unknown ids are errors
(`KOMPOU1205`) with a suggestion; every text must fit the database code page (`KOMPOU1206`).

The texts Windows Installer itself shows in the feature tree, the disk space list and the progress
dialog (the UIText table: `bytes`, `MenuLocal`, `SelLocalLocal`, `TimeRemaining`, …) are built in
for English and Japanese too, and come from the `uiText` section of the strings file for other
languages.

<details>
<summary>All 105 text ids (English)</summary>

| Id | English text |
| -- | ------------ |
| **shared** | |
| `Title` | [ProductName] Setup |
| `Back` | &Back |
| `Next` | &Next |
| `Cancel` | Cancel |
| `Install` | &Install |
| `Change` | &Change |
| `Repair` | Re&pair |
| `Remove` | &Remove |
| `Finish` | &Finish |
| `OK` | OK |
| `Yes` | &Yes |
| `No` | &No |
| `Abort` | &Abort |
| `Retry` | &Retry |
| `Ignore` | &Ignore |
| `Exit` | E&xit |
| `Return` | &Return |
| `Browse` | B&rowse... |
| `ChangeFolder` | &Change... |
| `Up` | &Up |
| `NewFolder` | Ne&w |
| `Reset` | Re&set |
| `DiskUsage` | Disk &Usage |
| **welcome / prepare / resume** | |
| `WelcomeTitle` | Setting up [ProductName] |
| `WelcomeText` | This wizard puts [ProductName] on this computer. Select Next to start, or Cancel to quit without installing anything. |
| `WelcomeInstallText` | This wizard puts [ProductName] on this computer. Select Install to start, or Cancel to quit without installing anything. |
| `UpgradeText` | This version takes the place of the [ProductName] that is already on this computer. |
| `PrepareText` | Getting ready. This takes a moment. |
| `ResumeTitle` | Finish setting up [ProductName] |
| `ResumeText` | The last setup of [ProductName] did not get to the end. Select Install to complete it, or Cancel to quit. |
| **license** | |
| `LicenseTitle` | License terms |
| `LicenseDescription` | Read the terms below before you continue. |
| `LicenseAccept` | I &agree to these license terms |
| `WelcomeLicenseTitle` | License terms of [ProductName] |
| **install scope (scope)** | |
| `ScopeTitle` | Who will use it? |
| `ScopeDescription` | Choose who can use [ProductName] on this computer. |
| `ScopePerUser` | Only &me ([LogonUser]) |
| `ScopePerUserText` | Goes into your own user folders. No administrator rights are needed. |
| `ScopePerMachine` | Everyone who &uses this computer |
| `ScopePerMachineText` | Goes into Program Files for all accounts. Administrator rights are needed. |
| **destination folder / browse** | |
| `FolderTitle` | Where to install |
| `FolderDescription` | Keep the folder below, or select Change to pick another one. |
| `FolderLabel` | Folder for [ProductName]: |
| `BrowseTitle` | Pick a folder |
| `BrowseDescription` | Find the folder to install into. |
| `BrowseLookIn` | &Look in: |
| `BrowseFolderName` | &Folder name: |
| **setup type (setupType)** | |
| `SetupTypeTitle` | How much to install |
| `SetupTypeDescription` | Pick one of the three choices below. |
| `Typical` | &Typical |
| `TypicalText` | The features most people use. A good choice when in doubt. |
| `Custom` | C&ustom |
| `CustomText` | You decide which features go on the computer, and into which folders. |
| `Complete` | C&omplete |
| `CompleteText` | Every feature there is. Takes up the most disk space. |
| **custom setup (features, setupType, scope)** | |
| `CustomizeTitle` | Pick the features |
| `CustomizeDescription` | Decide what to install. |
| `CustomizeText` | Open the menu of a feature's icon to include it, leave it out, or choose how it runs. |
| `CustomizeLocation` | Location: |
| **ready** | |
| `VerifyInstallTitle` | All set to install |
| `VerifyInstallText` | Select Install to begin. Back takes you to the earlier pages if you want to check something; Cancel quits. |
| `VerifyChangeTitle` | All set to apply your changes |
| `VerifyChangeText` | Select Change to apply what you picked. Back takes you to the earlier pages if you want to check something; Cancel quits. |
| `VerifyRepairTitle` | All set to repair |
| `VerifyRepairText` | Select Repair to put back the files and settings of [ProductName]. Back returns to the previous page; Cancel quits. |
| `VerifyRemoveTitle` | All set to remove |
| `VerifyRemoveText` | Select Remove to take [ProductName] off this computer. Back returns to the previous page; Cancel quits. |
| **progress** | |
| `ProgressInstallingTitle` | Installing [ProductName] |
| `ProgressInstallingText` | [ProductName] is being copied to this computer. This may take a few minutes. |
| `ProgressChangingTitle` | Changing [ProductName] |
| `ProgressChangingText` | Your choices are being applied to [ProductName]. |
| `ProgressRepairingTitle` | Repairing [ProductName] |
| `ProgressRepairingText` | The files and settings of [ProductName] are being put back. |
| `ProgressRemovingTitle` | Removing [ProductName] |
| `ProgressRemovingText` | [ProductName] is being taken off this computer. |
| `ProgressStatus` | Status: |
| **finish** | |
| `ExitTitle` | Done |
| `ExitText` | Everything went through. Select Finish to close this window. |
| `LaunchText` | &Start [ProductName] |
| `UserExitTitle` | Setup was canceled |
| `UserExitText` | Nothing on this computer was changed. You can run this setup again whenever you like. Select Finish to close this window. |
| `FatalErrorTitle` | Setup could not finish |
| `FatalErrorText` | An error stopped setup, and what it had done so far was undone. A log (msiexec /l*v log.txt) shows the cause. Select Finish to close this window. |
| **maintenance** | |
| `MaintenanceWelcomeText` | [ProductName] is already on this computer. You can add or drop features, repair it, or remove it. Select Next to go on, or Cancel to quit. |
| `MaintenanceWelcomeTextNoChange` | [ProductName] is already on this computer. You can repair it or remove it. Select Next to go on, or Cancel to quit. |
| `MaintenanceTypeTitle` | What would you like to do? |
| `MaintenanceTypeDescription` | Pick one of the actions below. |
| `MaintenanceChangeText` | Add features or drop ones you no longer need. |
| `MaintenanceRepairText` | Puts back missing or damaged files, shortcuts and registry values. |
| `MaintenanceRemoveText` | Takes [ProductName] off this computer. |
| **small dialogs** | |
| `CancelText` | Stop setting up [ProductName]? |
| `WaitForCostingText` | Still working out how much disk space is needed. One moment, please. |
| `DiskCostTitle` | Disk space |
| `DiskCostDescription` | Space the chosen features take on each drive. |
| `DiskCostText` | A highlighted drive is short of space for what you picked. Free up room there, pick fewer features, or use another drive. |
| `OutOfDiskTitle` | Not enough room |
| `OutOfDiskDescription` | The chosen features need more space than the drive has free. |
| `OutOfDiskText` | The highlighted drives are short of space. Free up room there, pick fewer features, or use another drive. |
| `OutOfRbDiskText` | To save space, setup can skip the backup it keeps for undoing an unfinished run (rollback). Select Yes to go on without it, or No to go back. |
| `FilesInUseTitle` | Programs are in the way |
| `FilesInUseDescription` | Close the programs listed below. |
| `FilesInUseText` | These programs hold files that setup has to replace. Close them and select Retry. Ignore goes on anyway (a restart may follow); Exit quits. |
| `RMFilesInUseText` | These programs hold files that setup has to replace. Setup can close them now and open them again afterwards, or you can restart the computer later. |
| `RMClose` | &Close them now and open them again afterwards |
| `RMDontClose` | &Leave them open (restart the computer later) |

</details>

## Pages of your own

`ui.pages` adds wizard pages of your own, keyed by dialog id. Each page has the banner of the
built-in pages and a column of controls; what the user enters goes into public properties, which
the rest of the definition can use (`[SERVER]` in a registry value, a condition, a custom action).

```ts
ui: {
  dialogs: "folder",
  pages: {
    ConnectionDlg: {
      title: "Connection",
      description: "Where [ProductName] gets its data from.",
      nextCondition: 'SERVER <> ""',
      controls: [
        { type: "text", text: "Enter the name of the server." },
        { type: "edit", property: "SERVER", label: "&Server name:", value: "data.example.com" },
        { type: "edit", property: "APIKEY", label: "&API key:", password: true },
        { type: "checkBox", property: "USETLS", text: "&Use TLS", checked: true },
        { type: "radioButtons", property: "EDITION", choices: [{ value: "standard", text: "&Standard" }, { value: "team", text: "&Team" }] },
        { type: "comboBox", property: "REGION", label: "&Region:", choices: [{ value: "eu", text: "Europe" }, { value: "us", text: "North America" }] },
      ],
    },
  },
},
```

<p>
<img src="images/ui/pages/EditionDlg.svg" width="360" alt="A page with radio buttons and a drop-down list">
<img src="images/ui/pages/ConnectionDlg.svg" width="360" alt="A page with edit boxes and a check box">
</p>

| Control | Keys | Property |
| ------- | ---- | -------- |
| `text` | `text`, `lines` (height; default: estimated from the text) | — |
| `edit` | `property`, `label`, `value`, `password`, `maxLength` | the text entered |
| `checkBox` | `property`, `text`, `checked` | `"1"` when checked, not set otherwise |
| `radioButtons` | `property`, `value`, `choices: [{ value, text }]` | the value of the chosen button (default: the first) |
| `comboBox` | `property`, `label`, `value`, `choices: [{ value, text }]` | the value of the chosen item (default: the first) |

- **Place.** `after` names the page it follows: a page of the set (`WelcomeDlg`, `LicenseDlg`,
  `ScopeDlg`, `FolderDlg`, `CustomizeDlg`, `WelcomeLicenseDlg`) or a page of your own listed
  before it. Without `after` the page comes in front of the ready page. Pages placed after the
  same page keep their order. A page cannot follow `SetupTypeDlg`; after `CustomizeDlg` in the
  `setupType` set it is shown for Typical and Complete too (they skip only the feature tree).
  Pages are part of the first install only, not of maintenance.
- **The `simple` set** has no ready page: its welcome page gets Next, and the last page of your
  own gets Install.
- **Properties** must be public (UPPERCASE, `KOMPOU1214`) and are added to
  `SecureCustomProperties`, so the values reach a per-machine installation. `password: true`
  also adds the property to `MsiHiddenProperties` (kept out of the log, as is the data of the custom
  actions, configuration edits, … that refer to it). A starting value goes in
  `value` (or `checked`) or in `properties`, not both. Values given on the command line
  (`msiexec /i app.msi SERVER=db1`) are shown as the starting values.
- **`nextCondition`** enables Next (or Install) only while the condition is true, e.g.
  `'SERVER <> ""'`. Edit boxes update their property when they lose the focus.
- **Layout.** The controls fill a column 330 dialog units wide and about 176 high (`KOMPOU1215`
  when they do not fit). `&` in a label, or in the text of a check box or a choice, marks the access key; a `text`
  control shows it as it is.
- **Texts** are plain strings: use `loc("Id")` for one package per language
  ([localization.md](localization.md)).
- `kompou preview` shows the pages in wizard order.

## Install scope

![product.scope](images/scope.svg)

`dialogs: "scope"` needs a dual-purpose package (`product.scope: "perUserOrMachine"`,
`KOMPOU1203`) whose install directory is below `ProgramFiles64Folder` (`ProgramFilesFolder` for x86,
`KOMPOU1204`). The scope page sets `MSIINSTALLPERUSER` and moves the install directory between
`%LOCALAPPDATA%\Programs\…` and `Program Files\…`. The ready page shows Install with the UAC shield
only for the per-machine choice.

## What gets generated

![The UI tables](images/ui-tables.svg)

| Table | Rows |
| ----- | ---- |
| Dialog, Control | one row per page and per control |
| ControlEvent | what buttons do: `NewDialog`, `SpawnDialog`, `EndDialog`, `SetTargetPath`, `[Property]` assignments, `Reinstall`, `Remove`, `DoAction` |
| ControlCondition | show, hide, enable and disable controls from properties (for example Next until the license is accepted) |
| EventMapping | progress text, progress bar and feature-tree descriptions |
| RadioButton, CheckBox, ComboBox, ListBox | the values behind the choices (ComboBox: only with `ui.pages`; ListBox is empty, Windows Installer fills in the files in use) |
| TextStyle, UIText | fonts; units and texts Windows Installer asks for by name |
| Binary | the two bitmaps (`KompouUIBanner`, `KompouUIDialog`) |
| Property | `DefaultUIFont`, `ErrorDialog`, `KompouUI*` defaults; the folder and scope properties become secure properties |
| CustomAction | `KompouUILaunchApp` (launch box); scope and folder switching for `scope` |
| InstallUISequence, AdminUISequence | the first page, PrepareDlg, ProgressDlg and the three end pages |

Run `kompou dump package.msi` to see every row. To change something that `ui` does not cover, add
or override rows with `product.table("Control").add({...})`.

## Previewing dialogs

`kompou preview` draws the dialogs of a built package as SVG files plus an `index.html` gallery,
without installing it. It reads the tables above, evaluates the ControlCondition rows against the
properties of the chosen state, and fills in sample texts for progress and feature descriptions.

```console
> kompou preview out/app.msi -o out/app-preview
> kompou preview out/app.msi --state remove --dialog VerifyReadyDlg
> kompou preview out/app.msi --set LicenseAccepted=1 --set KompouUISetupType=Custom
> kompou preview out/app.msi --dpi 144
```

Text is measured with the same fonts as Windows (GDI), sizes follow the Windows Installer units, and
the controls are drawn as Windows 11 draws them, including the control that has the focus when the
dialog opens. A browser without the dialog fonts (Tahoma, MS UI Gothic) substitutes others, and the
progress and feature-tree texts are sample values.

The full test run before a release checks the previews against the real dialogs with
[tests/tools/compare-preview.py](../tests/tools/compare-preview.py): it fails when a showcase dialog differs in more than
2.5 % of its pixels, apart from anti-aliasing. The pictures in these docs are previews
(`node tools/make-ui-previews.mjs` regenerates them).

`--dpi` lays the dialogs out for a display scale other than 100 %: 120 (125 %), 144 (150 %) or 192
(200 %). Windows Installer sizes its dialogs from the height of the system font, which does not grow
exactly with the scale, and the text is measured at that DPI, so line breaks can differ from 100 %.
The picture keeps the size of a 100 % display. `compare-preview.py --dpi-aware` compares the
preview with the real dialogs captured at the DPI of the display.

## Layout checks

Every build checks the dialogs of the package, the generated ones and those added through
`tables`, and warns about mistakes that are easy to miss without running the installer:

- `KOMPOU1220`: the first control of the tab order (`Control_First`) is created hidden. Windows
  Installer gives the focus before it applies the conditions, so the dialog opens with the focus
  on another control (usually Cancel), even when a condition shows the first one.
- `KOMPOU1221`: a bitmap created after a control that takes the focus lies on top of it and paints
  over it. Windows Installer creates the controls in tab order, then the ones outside it.
- `KOMPOU1222`: a text does not fit its control: wrapped text needs more lines than the control
  shows (Windows cuts it with "..."), or a button, check box or radio button text is wider than
  the control. The texts are measured as `kompou preview` draws them, with the fonts of the build
  machine, in the install, change, repair and remove states, at 100 %, 125 %, 150 % and 200 %
  display scale (the warning names the scale when only some of them overflow). Texts that events fill in at run
  time (progress, feature descriptions) are not checked.
- `KOMPOU1223`: a transparent text over a bitmap has no colour of its own. With a contrast theme
  (Settings > Accessibility > Contrast themes) Windows draws text in the theme's colour, white with
  "High Contrast Black", but the bitmap as it is, so the text disappears on a light bitmap. Give
  the text a TextStyle with a `Color` (`{\Style}` at the start of the text). The generated dialogs
  do: their titles and the texts over the banner and the welcome bitmap use styles with black text,
  which is also how Windows draws them without a contrast theme.

The checks are warnings: translated texts in a strings file or `ui.strings` are the usual cause of
`KOMPOU1222`.

## Testing the real dialogs

[tests/smoke/uiwalk.ps1](../tests/smoke/uiwalk.ps1) runs `msiexec` with full UI, clicks through a
scripted path by button text and saves screenshots:

```powershell
pwsh tests/smoke/uiwalk.ps1 -Arguments "/i", "out\app.msi" -OutDir shots -Steps `
  "shot:welcome", "click:Next", "click:I agree to these license terms", "click:Next", `
  "click:Install", "wait:Finish", "shot:finish", "click:Finish"
```

The `ui-walk` job of the full test run walks every showcase package this way, checks the installed files and
uploads the screenshots. It installs software on the machine, so run it on a test machine or VM.

## Diagnostics

| Code | Problem |
| ---- | ------- |
| `KOMPOU1201` | cannot tell which directory the folder page changes, or `installDirectory` is not defined |
| `KOMPOU1202` | `installDirectory` is not UPPERCASE (only public properties can be changed by the user) |
| `KOMPOU1203` | `dialogs: "scope"` without `scope: "perUserOrMachine"` |
| `KOMPOU1204` | `scope`: the install directory is not below Program Files |
| `KOMPOU1205` | unknown id in `ui.strings` or in the `ui` / `uiText` of the strings file (with a suggestion) |
| `KOMPOU1206` | a text cannot be written in the database code page (e.g. Japanese texts with `codepage: 1252`) |
| `KOMPOU1207` | `launch.file` is not a file of the package |
| `KOMPOU1208` | the license file is missing, not RTF, or RTF with non-ASCII bytes |
| `KOMPOU1209` | a bitmap is not a `.bmp` file |
| `KOMPOU1210` | `ui.language` (removed: the texts follow the culture of the build) |
| `KOMPOU1211` | the culture has no built-in texts and the strings file does not give all of them |
| `KOMPOU1212` | (warning) a dialog set name or text id from before v0.4.1 |
| `KOMPOU1213` | `ui.pages`: `after` is not a page of the wizard (or is `SetupTypeDlg`), or the id is not valid or is that of a built-in dialog |
| `KOMPOU1214` | `ui.pages`: a property is not UPPERCASE, is used by two controls, has a starting value in two places, or the value is not one of the choices |
| `KOMPOU1215` | `ui.pages`: the controls of a page do not fit |
| `KOMPOU1220` | (warning) the first control of a dialog is created hidden |
| `KOMPOU1221` | (warning) a bitmap created after a control lies on top of it |
| `KOMPOU1222` | (warning) a text does not fit its control (measured with the fonts of the build machine) |
| `KOMPOU1223` | (warning) a transparent text over a bitmap has no colour of its own (unreadable with a contrast theme) |
| `KOMPOU7001` | `kompou preview`: the package has no dialogs |
| `KOMPOU7002` | `kompou preview --dialog`: no such dialog |
| `KOMPOU7003` | `kompou preview --dpi`: not a number from 72 to 480 |
| `KOMPOU7004` | `kompou preview`: a file cannot be written or is a link, or the name of a dialog is not one of a file (`..`, `/`, `\`, `:`) |
