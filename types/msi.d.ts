// Type definitions for Kompou installer definitions (installer.ts) and
// JavaScript custom actions. Add this file to your tsconfig "include" (or run
// `kompou init`), then `import { defineProduct } from "kompou"`.
//
// Every concept maps 1:1 to a Windows Installer table; the table name is noted
// on each type. Anything not covered can be written directly with
// `product.table("<Table>").add({...})` or the `tables` property.

declare module "kompou" {
  // ---------------------------------------------------------------------------
  // Basic types

  /** GUID, e.g. "{6F1D5A0E-1D2C-4B3A-9F8E-7D6C5B4A3F21}". Generate with `kompou guid`. */
  export type Guid = `{${string}-${string}-${string}-${string}-${string}}`;

  /** "major.minor.build" (major/minor 0-255, build 0-65535). A 4th field is ignored by Windows Installer. */
  export type ProductVersion = `${number}.${number}.${number}` | `${number}.${number}` | `${number}.${number}.${number}.${number}`;

  /**
   * A security descriptor in the Security Descriptor String Format (SDDL), written to the
   * MsiLockPermissionsEx table, e.g. "D:(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;BU)"
   * (SYSTEM and Administrators: full control; Users: modify). It replaces the object's explicit
   * permissions; the inherited ones still apply unless the DACL is protected ("D:P..."). Formatted:
   * [PROPERTY] is expanded at install time. See docs/definition.md#permissions.
   */
  export type Sddl = string;

  /** Folders that Windows Installer resolves itself ("System Folder Properties"). */
  export type StandardDirectory =
    | "TARGETDIR"
    | "ProgramFiles64Folder"
    | "ProgramFilesFolder"
    | "CommonFiles64Folder"
    | "CommonFilesFolder"
    | "CommonAppDataFolder"
    | "LocalAppDataFolder"
    | "AppDataFolder"
    | "ProgramMenuFolder"
    | "StartMenuFolder"
    | "StartupFolder"
    | "DesktopFolder"
    | "PersonalFolder"
    | "FavoritesFolder"
    | "MyPicturesFolder"
    | "SendToFolder"
    | "TemplateFolder"
    | "AdminToolsFolder"
    | "FontsFolder"
    | "System64Folder"
    | "SystemFolder"
    | "System16Folder"
    | "WindowsFolder"
    | "WindowsVolume"
    | "TempFolder"
    | "NetHoodFolder"
    | "PrintHoodFolder"
    | "RecentFolder";

  /**
   * Folders of macOS that a `--target pkg` or `--target dmg` build installs into (docs/macos.md). A
   * per-user package (`product.scope: "perUser"`) installs below the user's home folder instead:
   * MacLibraryFolder is then ~/Library. `macos.pkg.installLocations` replaces a folder's path.
   */
  export type MacFolder =
    | "MacApplicationsFolder" // /Applications
    | "MacUtilitiesFolder" // /Applications/Utilities
    | "MacLibraryFolder" // /Library
    | "MacApplicationSupportFolder" // /Library/Application Support
    | "MacAudioPlugInsFolder" // /Library/Audio/Plug-Ins
    | "MacComponentsFolder" // /Library/Audio/Plug-Ins/Components (Audio Units)
    | "MacVST3Folder" // /Library/Audio/Plug-Ins/VST3
    | "MacVSTFolder" // /Library/Audio/Plug-Ins/VST
    | "MacCLAPFolder" // /Library/Audio/Plug-Ins/CLAP
    | "MacAAXFolder" // /Library/Application Support/Avid/Audio/Plug-Ins
    | "MacAudioPresetsFolder" // /Library/Audio/Presets
    | "MacFontsFolder" // /Library/Fonts
    | "MacFrameworksFolder" // /Library/Frameworks
    | "MacPreferencesFolder" // /Library/Preferences
    | "MacLaunchAgentsFolder" // /Library/LaunchAgents
    | "MacLaunchDaemonsFolder" // /Library/LaunchDaemons (per-machine packages only)
    | "MacUsrLocalBinFolder"; // /usr/local/bin (per-machine packages only)

  /**
   * Folders of Linux that a `--target deb` or `rpm` build installs into (docs/linux.md). A package is for the whole computer.
   * @experimental May change in a minor version (docs/compatibility.md#experimental).
   */
  export type LinuxFolder =
    | "LinuxOptFolder" // /opt: a folder of the product's own below it, e.g. /opt/example-synth
    | "LinuxUsrBinFolder" // /usr/bin (for a command, linux.links is usually enough)
    | "LinuxUsrSbinFolder" // /usr/sbin: commands for the administrator
    | "LinuxUsrLibFolder" // /usr/lib
    | "LinuxLibraryFolder" // shared libraries: /usr/lib64 in an .rpm (x86: /usr/lib), /usr/lib/x86_64-linux-gnu and the like in a .deb
    | "LinuxUsrLibexecFolder" // /usr/libexec: programs that other programs start
    | "LinuxUsrShareFolder" // /usr/share
    | "LinuxUsrLocalFolder" // /usr/local: for a product that is there already; the systems leave it to the administrator
    | "LinuxEtcFolder" // /etc: its files are configuration files
    | "LinuxVarLibFolder" // /var/lib
    | "LinuxVarLogFolder" // /var/log
    | "LinuxVarCacheFolder" // /var/cache
    | "LinuxApplicationsFolder" // /usr/share/applications: .desktop files
    | "LinuxIconsFolder" // /usr/share/icons/hicolor
    | "LinuxMimePackagesFolder" // /usr/share/mime/packages: XML files that describe file types
    | "LinuxFontsFolder" // /usr/share/fonts
    | "LinuxSystemdSystemFolder" // /usr/lib/systemd/system: units, which the package enables and starts
    | "LinuxVST3Folder" // /usr/lib/vst3
    | "LinuxCLAPFolder" // /usr/lib/clap
    | "LinuxLV2Folder"; // /usr/lib/lv2; /usr/lib64/lv2 in an .rpm for x64 and arm64

  /** Standard actions that custom actions can be scheduled relative to. */
  export type StandardAction =
    | "FindRelatedProducts"
    | "AppSearch"
    | "LaunchConditions"
    | "ValidateProductID"
    | "CostInitialize"
    | "FileCost"
    | "CostFinalize"
    | "MigrateFeatureStates"
    | "ExecuteAction"
    | "InstallValidate"
    | "RemoveExistingProducts"
    | "InstallInitialize"
    | "ProcessComponents"
    | "UnpublishFeatures"
    | "RemoveRegistryValues"
    | "RemoveShortcuts"
    | "RemoveEnvironmentStrings"
    | "RemoveFiles"
    | "RemoveFolders"
    | "CreateFolders"
    | "InstallFiles"
    | "CreateShortcuts"
    | "WriteRegistryValues"
    | "WriteEnvironmentStrings"
    | "RegisterUser"
    | "RegisterProduct"
    | "PublishFeatures"
    | "PublishProduct"
    | "InstallExecute"
    | "InstallFinalize";

  export type SequenceTable =
    | "InstallExecuteSequence"
    | "InstallUISequence"
    | "AdminExecuteSequence"
    | "AdminUISequence"
    | "AdvtExecuteSequence";

  // ---------------------------------------------------------------------------
  // Product (Property table + Summary Information)

  export interface ProductInfo {
    /** ProductName property. */
    name: string;
    /** Manufacturer property. */
    manufacturer: string;
    /** ProductVersion property. */
    version: ProductVersion;
    /** UpgradeCode property. Generate once per product line and never change it. */
    upgradeCode: Guid;
    /** ProductCode property. Omit to derive it from upgradeCode + version + platform (recommended). */
    productCode?: Guid;
    /**
     * ProductLanguage (LCID). Default: the culture of the build (`--culture`), else 1033.
     * Without `--culture`, this selects the culture (1041 = ja-JP).
     */
    language?: number;
    /** Database code page. Default: the ANSI code page of the culture (1252 for en-US, 932 for ja-JP). */
    codepage?: number;
    /**
     * perMachine: ALLUSERS=1, installs for all users (needs elevation).
     * perUser: ALLUSERS=2 + MSIINSTALLPERUSER=1, installs into %LOCALAPPDATA%\Programs without elevation.
     * perUserOrMachine: dual-purpose package, per-user by default; per-machine with MSIINSTALLPERUSER=""
     * on the command line or through the `scope` dialogs (elevates only then).
     * Default "perMachine".
     */
    scope?: "perMachine" | "perUser" | "perUserOrMachine";
    /** Summary Information Template platform. Default "x64". */
    platform?: "x64" | "x86" | "arm64";
    /** Summary Information Comments when `comments` is not given. */
    description?: string;
    /** Summary Information Comments. */
    comments?: string;
    /** Summary Information Keywords. */
    keywords?: string;
  }

  /** Add/Remove Programs entries (ARP* properties). */
  export interface ArpInfo {
    contact?: string;
    helpLink?: string;
    helpTelephone?: string;
    aboutLink?: string;
    updateLink?: string;
    comments?: string;
    readme?: string;
    /** Id of an entry in `icons` (ARPPRODUCTICON). */
    icon?: string;
    /**
     * ARPNOMODIFY. Default true, except with the "features", "setupType" and "scope" dialogs, whose
     * maintenance pages can add and remove features.
     */
    noModify?: boolean;
    noRepair?: boolean;
    noRemove?: boolean;
  }

  /** Major upgrade (Upgrade table + FindRelatedProducts/RemoveExistingProducts). Enabled by default. */
  export interface MajorUpgrade {
    /** An older package replaces a newer version instead of refusing to install. Also for macOS packages. */
    allowDowngrades?: boolean;
    allowSameVersionUpgrades?: boolean;
    migrateFeatures?: boolean;
    /**
     * LaunchCondition message shown when a newer version is installed. Default "A newer version of
     * [ProductName] is already installed."; "" leaves the check out (the older version is then
     * installed next to the newer one). Not used with `allowDowngrades`, which removes the newer one.
     * A macOS package shows it too, with [ProductName], [ProductVersion] and [Manufacturer] filled in.
     */
    downgradeErrorMessage?: string;
    /** Where RemoveExistingProducts runs. Default "afterInstallValidate". */
    schedule?: "afterInstallValidate" | "afterInstallInitialize" | "afterInstallExecute" | "afterInstallFinalize";
  }

  /** Media table: where the package keeps the files it installs. */
  export interface MediaInfo {
    /**
     * - embedded (default): cabinets inside the .msi (one file to ship; at most 2 GB in all).
     * - external: cabinet files next to the .msi (ship the folder; for packages over 2 GB).
     * - uncompressed: loose files in a folder tree next to the .msi (source image, as an
     *   administrative install would leave it).
     */
    layout?: "embedded" | "external" | "uncompressed";
    /**
     * 8.3 name of the cabinet. Default "product.cab". With several cabinets they are numbered:
     * product1.cab, product2.cab, ...
     */
    cabinet?: string;
    /** Default "mszip". */
    compression?: "none" | "mszip" | "lzx";
    /**
     * Starts a new cabinet before the file data of one cabinet would exceed this many MB
     * (uncompressed sizes). 1 to 2047. Default 16 for embedded cabinets (they are built in
     * parallel, one per thread) and 512 for external ones (fewer files to ship).
     */
    maxCabinetSize?: number;
    /** Starts a new cabinet after this many files. 1 to 65535 (the cabinet format's limit, default). */
    maxCabinetFiles?: number;
  }

  // ---------------------------------------------------------------------------
  // Directory / Feature / Component

  /** Directory table row. */
  export interface DirectorySpec<D extends string> {
    /** Another directory, a standard folder of Windows, (`--target pkg` / `dmg`) a folder of macOS or (`--target deb` / `rpm`) one of Linux. */
    parent: D | StandardDirectory | MacFolder | LinuxFolder;
    /** Long folder name. "." means "same folder as parent". */
    name: string;
    /** Explicit 8.3 name; generated when omitted. */
    shortName?: string;
  }

  /** Feature table row. */
  export interface FeatureSpec<F extends string, D extends string> {
    /** Name in the feature tree. Default: the feature id. */
    title?: string;
    description?: string;
    /** Install level. Default 1: installed by default (INSTALLLEVEL is 1); higher levels only when chosen. */
    level?: number;
    /** The feature it is shown under in the tree, and installed only with. */
    parent?: F;
    /** How the feature tree shows it. Default "collapse". */
    display?: "expand" | "collapse" | "hidden";
    /** The user may leave it out. Default true. */
    allowAbsent?: boolean;
    /** The user may choose "install on first use". Default false. */
    allowAdvertise?: boolean;
    /** Directory the user may change (must be an UPPERCASE directory id). */
    configurableDirectory?: D;
    /**
     * Condition table: when `condition` is true (evaluated by CostFinalize, after AppSearch), the
     * feature's install level becomes `level`. Level 0 disables the feature: it is neither installed
     * nor shown in the feature tree. Limit level-0 conditions to the first install
     * ("NOT Installed AND ..."), because a feature with level 0 is not removed on uninstall.
     */
    conditions?: { level: number; condition: string }[];
  }

  /** File table row (one file of a component). */
  export interface FileSpec {
    /** Path on the build machine, relative to installer.ts. macOS packages have a symbolic link as a link. */
    source: string;
    /** File table key. Default: the component id for single-file components, else "<component>.<name>". */
    id?: string;
    /** Installed file name. Default: the source file name. */
    name?: string;
    shortName?: string;
    /** Make this file the component's key path. Single-file components need not set it. */
    keyPath?: boolean;
    /** msidbFileAttributesVital. Default true. */
    vital?: boolean;
    readOnly?: boolean;
    hidden?: boolean;
    system?: boolean;
    /** Permissions of the installed file (MsiLockPermissionsEx). Default: inherited from the folder. */
    permissions?: Sddl;
    /**
     * Font table: register the file as a font (RegisterFonts). The component's directory must be
     * "FontsFolder" (per-machine packages). TrueType/OpenType fonts: `true`; other fonts (.fon):
     * `{ title }`, the name Windows lists them under.
     */
    font?: true | { title: string };
  }

  export type RegistryRoot = "HKCR" | "HKCU" | "HKLM" | "HKU" | "HKMU";

  interface RegistryBase {
    id?: string;
    /** HKMU (default) = HKLM for per-machine, HKCU for per-user installs. */
    root?: RegistryRoot;
    /** Key path without the root, e.g. "Software\\Example\\App". */
    key: string;
    keyPath?: boolean;
    /** Permissions of the key (MsiLockPermissionsEx), e.g. with a `createKey` entry. */
    permissions?: Sddl;
  }

  /** Registry table row. `name` omitted = the key's (Default) value. */
  export type RegistrySpec = RegistryBase &
    (
      | { type?: "string"; name?: string; value: string }
      | { type: "expandString"; name?: string; value: string }
      | { type: "integer"; name?: string; value: number | string }
      | { type: "binary"; name?: string; /** hex digits */ value: string }
      | { type: "multiString"; name?: string; value: string[] }
      | { type: "createKey" | "createAndRemoveKey" | "removeKeyOnUninstall"; name?: never; value?: never }
    );

  /**
   * RemoveRegistry table row: removed when the component is installed (e.g. values an older
   * product wrote). Without `name` the whole key goes, with its values and subkeys; `name: ""` is
   * the key's (Default) value. To remove what this package writes on uninstall, nothing is needed.
   */
  export interface RemoveRegistrySpec {
    id?: string;
    /** HKMU (default) = HKLM for per-machine, HKCU for per-user installs. */
    root?: RegistryRoot;
    /** Key path without the root, e.g. "Software\\Example\\Old". */
    key: string;
    name?: string;
  }

  /** Shortcut table row (non-advertised). */
  export interface ShortcutSpec<D extends string> {
    id?: string;
    directory: D | StandardDirectory;
    /** Shortcut name without ".lnk". */
    name: string;
    shortName?: string;
    /** A File id of this package, or a formatted path such as "[INSTALLFOLDER]app.exe". */
    target: { file: string } | string;
    arguments?: string;
    description?: string;
    /** Id of an entry in `icons`. */
    icon?: string;
    iconIndex?: number;
    workingDirectory?: D | StandardDirectory;
    /** Window state of the started program. Default "normal". */
    show?: "normal" | "maximized" | "minimized";
  }

  /** RemoveFile table row. Without `name` the folder itself is removed. */
  export interface RemoveFileSpec<D extends string> {
    id?: string;
    directory: D | StandardDirectory;
    /** File name or wildcard pattern. */
    name?: string;
    /** When to remove it. Default "uninstall". */
    on?: "install" | "uninstall" | "both";
  }

  /** Environment table row. */
  export interface EnvironmentSpec {
    id?: string;
    name: string;
    value: string;
    /** all = replace, last = append ("[~];value"), first = prepend ("value;[~]"). */
    part?: "all" | "first" | "last";
    /**
     * System variable (needs a per-machine installation) or user variable. Default: true in a
     * "perMachine" package; false in "perUser" and "perUserOrMachine" packages (a dual-purpose
     * package writes a user variable, also when it is installed for everyone).
     */
    system?: boolean;
    /** Remove the value again on uninstall. Default true. */
    removeOnUninstall?: boolean;
  }

  /** Where a ServiceControl event happens. */
  export type ServiceEventScope = "none" | "install" | "uninstall" | "both";

  /**
   * ServiceInstall + ServiceControl rows. The service executable is the component's key path file.
   * Per-machine packages only.
   */
  export interface ServiceSpec {
    id?: string;
    /** Service name (ServiceInstall.Name). */
    name: string;
    /** Default: name. */
    displayName?: string;
    description?: string;
    /** Default "ownProcess". */
    type?: "ownProcess" | "shareProcess";
    /** Default "auto". "delayedAuto" adds an MsiServiceConfig row. */
    start?: "auto" | "demand" | "disabled" | "delayedAuto";
    /** Default "normal". */
    errorControl?: "ignore" | "normal" | "critical";
    /** Fail the install if the service cannot be installed (msidbServiceInstallErrorControlVital). Default false. */
    vital?: boolean;
    /**
     * SERVICE_INTERACTIVE_PROCESS. Has no effect since Windows Vista: services cannot show windows
     * on the user's desktop.
     * @deprecated Has no effect; leave it out.
     */
    interactive?: boolean;
    /** StartName, e.g. "NT AUTHORITY\\LocalService". Default: LocalSystem. */
    account?: string;
    /** Password of `account` (a user account); formatted, e.g. "[SERVICE_PASSWORD]" listed in `hiddenProperties`. */
    password?: string;
    /** Command-line arguments the service is started with. */
    arguments?: string;
    /** Services or load-order groups that must start first. */
    dependencies?: string[];
    /** Default: "install" for auto start, otherwise "none". */
    startOn?: ServiceEventScope;
    /** Default "both". */
    stopOn?: ServiceEventScope;
    /** Default "uninstall". */
    removeOn?: ServiceEventScope;
    /** Wait for the service to reach the requested state. Default true. */
    wait?: boolean;
    /** Who may start, stop or configure the service (MsiLockPermissionsEx, service access rights). */
    permissions?: Sddl;
  }

  /** IniFile row: one `key=value` line, removed again on uninstall. */
  export interface IniFileSpec<D extends string> {
    id?: string;
    /** .ini file name, e.g. "settings.ini". */
    file: string;
    /** Default: the component's directory. */
    directory?: D | StandardDirectory;
    section: string;
    key: string;
    /** Formatted text, e.g. "[INSTALLFOLDER]". */
    value: string;
    /** set (default): add or replace; create: only if the key is missing; addTag: append to a comma-separated list. */
    action?: "set" | "create" | "addTag";
  }

  /** Verb row: a shell verb such as "open" or "print". */
  export interface VerbSpec {
    verb: string;
    /** Menu text, e.g. "&Open". */
    command?: string;
    /** Arguments passed to the key path file. Default "\"%1\"". */
    argument?: string;
  }

  /** Extension (+ ProgId, Verb, MIME) rows. The component's key path file opens the files. */
  export interface ExtensionSpec {
    /** Without the dot, e.g. "mydoc". */
    extension: string;
    /** ProgId, e.g. "Vendor.Document". Needed for `description` and `icon`. */
    progId?: string;
    description?: string;
    /** Id of an entry in `icons`. */
    icon?: string;
    iconIndex?: number;
    /** MIME content type, e.g. "application/x-mydoc". */
    contentType?: string;
    verbs?: VerbSpec[];
  }

  /** DuplicateFile row: a second copy of a file of this package, removed again on uninstall. */
  export interface DuplicateFileSpec<D extends string> {
    id?: string;
    /** File id of the original (`id` of a file, or the id of a single-file component). */
    file: string;
    /** Folder of the copy. Default: this component's directory. */
    directory?: D | StandardDirectory;
    /** Name of the copy. Default: the original's name. */
    name?: string;
    shortName?: string;
  }

  /**
   * MoveFile row: copies or moves files that are already on the machine (not part of this package)
   * when the component is installed, e.g. settings of an older version. Not undone on uninstall.
   */
  export interface MoveFileSpec<D extends string> {
    id?: string;
    /** A directory id, or a property holding the source folder (e.g. one set by `searches`). */
    sourceFolder: D | StandardDirectory | (string & {});
    /** File name or wildcard ("*.cfg"). Omit when `sourceFolder` holds the full path of one file. */
    sourceName?: string;
    /** A directory id or a property holding the destination folder. */
    destFolder: D | StandardDirectory | (string & {});
    /** New name (not with a wildcard). Default: the same name. */
    destName?: string;
    /** true: move (the source is deleted); false (default): copy. */
    move?: boolean;
  }

  /** TypeLib row: a type library in the component's key path file (.tlb, or a .dll/.exe containing it). */
  export interface TypeLibSpec<D extends string> {
    /** The uuid of the `library` statement in the .idl. */
    libId: Guid;
    /** "major.minor" as in the .idl's version(...) attribute. Default "1.0". */
    version?: `${number}.${number}`;
    /** LCID of the library. Default 0 (language neutral). */
    language?: number;
    description?: string;
    /** Folder of the library's help file. */
    helpDirectory?: D | StandardDirectory;
  }

  /** Class (+ ProgId) rows: a COM class served by the component's key path file. */
  export interface ClassSpec {
    clsid: Guid;
    /** Default "inprocServer32" (a .dll); "localServer32" for an .exe server. */
    context?: "inprocServer32" | "localServer32";
    description?: string;
    /** Versioned ProgId, e.g. "Vendor.Object.1". */
    progId?: string;
    /** e.g. "Vendor.Object"; needs `progId`. */
    versionIndependentProgId?: string;
    /** In-process servers only. Omitted: no ThreadingModel value (the single-threaded model). */
    threadingModel?: "apartment" | "free" | "both" | "neutral";
    /** Command-line argument for localServer32. */
    argument?: string;
    /** Id of an entry in `icons` (DefaultIcon of the class). */
    icon?: string;
    iconIndex?: number;
  }

  /**
   * AppSearch: sets a public (UPPERCASE) property from the target machine before costing.
   * The property stays unset when nothing is found.
   */
  export type SearchSpec =
    | {
        /** RegLocator. */
        registry: {
          /** Default "HKLM". */
          root?: "HKCR" | "HKCU" | "HKLM" | "HKU";
          key: string;
          /** Value name; omit for the (Default) value. */
          name?: string;
          /** raw (default): the value; directory: the value is a folder that must exist. */
          as?: "raw" | "directory";
          /** Search the 64-bit registry view. Default: true for x64/arm64 packages. */
          win64?: boolean;
        };
        directory?: never;
        file?: never;
      }
    | {
        /** DrLocator: a folder that must exist; the property becomes its path. */
        directory: { path: string; depth?: number };
        registry?: never;
        file?: never;
      }
    | {
        /** Signature + DrLocator: a file below `path`; the property becomes its full path. */
        file: { name: string; path: string; depth?: number; minVersion?: string; maxVersion?: string };
        registry?: never;
        directory?: never;
      };

  // ---------------------------------------------------------------------------
  // Native actions of the Kompou custom action host: declared here, carried out with rollback.

  /**
   * A Windows Firewall rule, added when the component is installed and removed with it (needs a
   * per-machine installation; in a `perUserOrMachine` package it is skipped for per-user installs).
   */
  export interface FirewallRuleSpec {
    /** Id of the entry (default: derived from the component). Names the custom actions. */
    id?: string;
    /** Rule name shown in Windows Defender Firewall; formatted. Rules of that name are replaced. */
    name: string;
    /** Formatted. */
    description?: string;
    /** The program the rule applies to, formatted, e.g. "[#app.exe]". Omit for a port rule. */
    program?: string;
    /** Local port(s): 8080, "80,443", "5000-5010"; formatted, e.g. "[PORT]". */
    port?: number | string;
    /** Default "tcp" with `port`, otherwise "any". */
    protocol?: "tcp" | "udp" | "any";
    /** Default "in". */
    direction?: "in" | "out";
    /** Default "allow". */
    action?: "allow" | "block";
    /** Network profiles. Default "all". */
    profiles?: "all" | ("domain" | "private" | "public")[];
    /** Remote addresses, e.g. "LocalSubnet" or "10.0.0.0/8,192.168.1.1"; formatted. Default: any. */
    remoteAddresses?: string;
    /** Group shown in the firewall console. */
    group?: string;
  }

  /**
   * One change to an XML or JSON file: set a value or remove a node. Applied after the files are
   * installed, rolled back if the installation fails, and undone on uninstall (`onUninstall`).
   */
  export interface ConfigEditSpec {
    id?: string;
    /** The file, formatted, e.g. "[#appsettings.json]" or "[INSTALLFOLDER]app.config". */
    file: string;
    /**
     * Default: from the extension (.json -> json, anything else -> xml); for a file given only as a
     * reference ("[#AppSettings]") from the installed file's name.
     */
    format?: "xml" | "json";
    /**
     * xml: an XPath, e.g. "/configuration/appSettings/add[@key='Port']/@value". Missing nodes are
     * created when the last steps are plain: name, name[@attr='value' and ...] or @attr.
     * json: a JSON pointer, e.g. "/Logging/LogLevel/Default"; missing objects are created.
     * Not formatted (XPath uses square brackets).
     */
    path: string;
    /** Default "set". */
    action?: "set" | "remove";
    /** set: the text (xml) or value (json); formatted, e.g. "[INSTALLFOLDER]data". */
    value?: string | number | boolean;
    /** json: how `value` is written. Default: from the type of `value` (string -> "string"). */
    type?: "string" | "number" | "boolean" | "json";
    /** xml: prefixes for the XPath, e.g. { x: "http://schemas.microsoft.com/.NetConfiguration/v2.0" }. */
    namespaces?: { [prefix: string]: string };
    /** restore (default): put back what was there before on uninstall; keep: leave the edit. */
    onUninstall?: "restore" | "keep";
  }

  export type DayOfWeek = "monday" | "tuesday" | "wednesday" | "thursday" | "friday" | "saturday" | "sunday";

  /**
   * When a task starts. `repeat` (daily and weekly) is an ISO 8601 duration such as "PT1H": after
   * `at`, the task starts again every `repeat`, without end.
   */
  export type TaskTriggerSpec =
    /** Every `every` days (1 to 365, default 1) at `at` ("HH:MM", local time). */
    | { daily: { at: string; every?: number; repeat?: string } }
    /** Every week on the given days at `at`. */
    | { weekly: { at: string; days: DayOfWeek[]; repeat?: string } }
    /** When a user signs in (the installing user for runAs "installingUser"); `delay` is an ISO 8601 duration such as "PT1M". */
    | { logon: true | { delay?: string } }
    /** When Windows starts (not for runAs "installingUser"). */
    | { boot: true | { delay?: string } };

  /** A Task Scheduler task, registered when the component is installed and deleted with it. */
  export interface ScheduledTaskSpec {
    id?: string;
    /** Task name; formatted. */
    name: string;
    /** Task folder, e.g. "\\Vendor\\Product"; formatted. Default: the root folder. Empty folders are removed again. */
    folder?: string;
    /** Formatted. */
    description?: string;
    /** The program to run, formatted, e.g. "[#updater.exe]". */
    program: string;
    /** Formatted. */
    arguments?: string;
    /** Formatted. */
    workingDirectory?: string;
    /**
     * Account the task runs as. Default "system" for per-machine packages, "installingUser" for
     * per-user packages (the only choice there). "users": any signed-in user (the Users group).
     * In a "perUserOrMachine" package the default is "system", and such a task is registered only
     * when the package is installed for everyone.
     */
    runAs?: "system" | "localService" | "networkService" | "users" | "installingUser";
    /** Run with the highest privileges of the account. Default false. */
    highest?: boolean;
    triggers: TaskTriggerSpec[];
    /** Default true. */
    enabled?: boolean;
    /** Hidden in the Task Scheduler console. Default false. */
    hidden?: boolean;
    /** Run as soon as possible after a missed start. Default true. */
    startWhenAvailable?: boolean;
    /** Also start and keep running on battery power. Default true. */
    runOnBattery?: boolean;
    /** Stop the task after this ISO 8601 duration, e.g. "PT1H". Default "PT72H"; "" = no limit. */
    timeLimit?: string;
  }

  /**
   * Closes a running program before the files are replaced or removed, so that the installation
   * needs no restart. Programs get WM_CLOSE (they may ask to save); with `terminate` they are
   * ended after `timeout`.
   */
  export interface CloseApplicationSpec {
    /** The program: a file name ("app.exe": any process of that name) or a formatted full path ("[#app.exe]"). */
    target: string;
    /** Condition (default: always). E.g. "Installed": only for change, repair and removal. */
    condition?: string;
    /** End the process when it does not close within `timeout`. Default false. */
    terminate?: boolean;
    /** Seconds to wait for the program to close. Default 10. */
    timeout?: number;
  }

  /**
   * Component table row with the resources it owns. A component has exactly one key path:
   * single-file components use their file, otherwise mark one file/registry value with `keyPath: true`.
   * The GUID is derived from the key path location unless `guid` is given (null = unmanaged component).
   */
  export interface ComponentSpec<D extends string, F extends string> {
    directory: D | StandardDirectory | MacFolder | LinuxFolder;
    /** The feature(s) that install the component; it stays until the last of them is removed. */
    feature?: F | F[];
    /** The same as `feature` with an array; both may be given and are combined. */
    features?: F[];
    /** ComponentId. Default: derived from the upgrade code and the key path's location. */
    guid?: Guid | null;
    /** Component.Condition. */
    condition?: string;
    /** Left on the machine on uninstall (msidbComponentAttributesPermanent). */
    permanent?: boolean;
    /** An existing key path file or value is not replaced (msidbComponentAttributesNeverOverwrite). */
    neverOverwrite?: boolean;
    /** Counts the products using the key path file in SharedDLLs (msidbComponentAttributesSharedDllRefCount). */
    sharedDllRefCount?: boolean;
    /** `condition` is evaluated again on repair and upgrade (msidbComponentAttributesTransitive). */
    transitive?: boolean;
    /** msidbComponentAttributes64bit. Default: true for x64/arm64 packages unless in a 32-bit folder. */
    win64?: boolean;
    /** Shorthand for a single file. */
    file?: string | FileSpec;
    files?: (string | FileSpec)[];
    registry?: RegistrySpec[];
    /** RemoveRegistry table: values or keys removed when the component is installed. */
    removeRegistry?: RemoveRegistrySpec[];
    shortcuts?: ShortcutSpec<D>[];
    removeFiles?: RemoveFileSpec<D>[];
    /** CreateFolder table: folders created (also when empty), optionally with their permissions. */
    createFolders?: (
      | D
      | StandardDirectory
      | MacFolder
      | LinuxFolder
      | { directory: D | StandardDirectory | MacFolder | LinuxFolder; permissions?: Sddl }
    )[];
    environment?: EnvironmentSpec[];
    /** ServiceInstall/ServiceControl (the key path file is the service executable). */
    services?: ServiceSpec[];
    /** IniFile table. */
    iniFiles?: IniFileSpec<D>[];
    /** Extension/ProgId/Verb/MIME tables (the key path file opens the files). */
    extensions?: ExtensionSpec[];
    /** Class/ProgId tables (the key path file is the COM server). */
    classes?: ClassSpec[];
    /** TypeLib table (the key path file is the .tlb, or the .dll/.exe that contains it). */
    typeLibs?: TypeLibSpec<D>[];
    /** DuplicateFile table: copies of files of this package. */
    duplicateFiles?: DuplicateFileSpec<D>[];
    /** MoveFile table: copy or move files that are already on the machine. */
    moveFiles?: MoveFileSpec<D>[];
    /** Windows Firewall rules (native action of the Kompou custom action host). */
    firewall?: FirewallRuleSpec[];
    /** Edits of XML and JSON files (native action). */
    configEdits?: ConfigEditSpec[];
    /** Task Scheduler tasks (native action). */
    scheduledTasks?: ScheduledTaskSpec[];
  }

  // ---------------------------------------------------------------------------
  // Installer dialogs (Dialog, Control, ControlEvent, ... tables)

  /**
   * Built-in dialog sets:
   * - simple: welcome (with the license, when given) -> progress -> finish
   * - folder: welcome -> license -> destination folder -> ready -> progress -> finish
   * - features: welcome -> license -> feature tree -> ready -> progress -> finish
   * - setupType: welcome -> license -> setup type (typical / custom / complete) -> [feature tree] -> ready
   * - scope: welcome -> license -> who uses it (only me / everyone) -> folder -> feature tree -> ready
   *   (needs product.scope "perUserOrMachine")
   * The names before v0.4.1 (minimal, installDir, featureTree, mondo, advanced) still build, with
   * warning KOMPOU1212.
   * Every set includes maintenance (change / repair / remove), resume, files-in-use, disk space,
   * cancel and error dialogs.
   */
  export type DialogSet = "simple" | "folder" | "features" | "setupType" | "scope";

  /** Ids of the built-in dialog texts (see docs/ui.md). */
  export type UiStringId =
    | "Title" | "Back" | "Next" | "Cancel" | "Install" | "Change" | "Repair" | "Remove" | "Finish" | "OK" | "Yes" | "No"
    | "Abort" | "Retry" | "Ignore" | "Exit" | "Return" | "Browse" | "ChangeFolder" | "Up" | "NewFolder" | "Reset" | "DiskUsage"
    | "WelcomeTitle" | "WelcomeText" | "WelcomeInstallText" | "UpgradeText" | "PrepareText" | "ResumeTitle" | "ResumeText"
    | "LicenseTitle" | "LicenseDescription" | "LicenseAccept" | "WelcomeLicenseTitle"
    | "ScopeTitle" | "ScopeDescription" | "ScopePerUser" | "ScopePerUserText" | "ScopePerMachine" | "ScopePerMachineText"
    | "FolderTitle" | "FolderDescription" | "FolderLabel" | "BrowseTitle" | "BrowseDescription" | "BrowseLookIn"
    | "BrowseFolderName"
    | "SetupTypeTitle" | "SetupTypeDescription" | "Typical" | "TypicalText" | "Custom" | "CustomText" | "Complete" | "CompleteText"
    | "CustomizeTitle" | "CustomizeDescription" | "CustomizeText" | "CustomizeLocation"
    | "VerifyInstallTitle" | "VerifyInstallText" | "VerifyChangeTitle" | "VerifyChangeText" | "VerifyRepairTitle"
    | "VerifyRepairText" | "VerifyRemoveTitle" | "VerifyRemoveText"
    | "ProgressInstallingTitle" | "ProgressInstallingText" | "ProgressChangingTitle" | "ProgressChangingText"
    | "ProgressRepairingTitle" | "ProgressRepairingText" | "ProgressRemovingTitle" | "ProgressRemovingText" | "ProgressStatus"
    | "ExitTitle" | "ExitText" | "LaunchText" | "UserExitTitle" | "UserExitText" | "FatalErrorTitle" | "FatalErrorText"
    | "MaintenanceWelcomeText" | "MaintenanceWelcomeTextNoChange" | "MaintenanceTypeTitle" | "MaintenanceTypeDescription"
    | "MaintenanceChangeText" | "MaintenanceRepairText" | "MaintenanceRemoveText"
    | "CancelText" | "WaitForCostingText" | "DiskCostTitle" | "DiskCostDescription" | "DiskCostText" | "OutOfDiskTitle"
    | "OutOfDiskDescription" | "OutOfDiskText" | "OutOfRbDiskText" | "FilesInUseTitle" | "FilesInUseDescription"
    | "FilesInUseText" | "RMFilesInUseText" | "RMClose" | "RMDontClose";

  export interface UiSpec<D extends string> {
    /** Which wizard to build. */
    dialogs: DialogSet;
    /**
     * License shown before installing: an .rtf file (ASCII RTF, as WordPad/Word save it) or a UTF-8
     * text file (.txt/.md), converted to RTF. Omit to skip the license page.
     */
    license?: string;
    /** Directory the user can change ("folder", "scope"). Default: INSTALLFOLDER or the only top-level directory. */
    installDirectory?: D;
    /** 493 x 58 .bmp shown at the top of the inner pages. Default: generated. */
    bannerBitmap?: string;
    /** 493 x 312 .bmp behind the welcome and finish pages; text starts 180 px from the left. Default: generated. */
    dialogBitmap?: string;
    /**
     * Dialog font. Default: `font` of the strings file, else Tahoma 8 (MS UI Gothic 9 for Japanese).
     * The texts follow the culture of the build: built in for English and Japanese, from
     * strings/<culture>.json for other languages.
     */
    font?: { face: string; size?: number };
    /** Check box on the finish page that starts an installed file (.exe directly, other files with their default program). */
    launch?: {
      /** File id (`id` of a file, or the id of a single-file component). */
      file: string;
      /** Default: the built-in text LaunchText ("&Start [ProductName]" in English). */
      text?: string;
      /** Command-line arguments (.exe only). */
      arguments?: string;
      /** Initially checked. Default true. */
      checked?: boolean;
    };
    /** Extra text on the finish page (formatted, e.g. "[ProductName] is ready."). */
    exitText?: string;
    /** Replace built-in texts by id (formatted text; "{\KompouUI_Font_Title}" etc. select a style). */
    strings?: { [K in UiStringId]?: string };
    /**
     * Pages of your own in the install wizard, keyed by dialog id (e.g. "ServerDlg"). The controls
     * are laid out top to bottom; what the user enters goes into public properties, which reach
     * the installation (they are added to SecureCustomProperties). See docs/ui.md, "Pages of your own".
     */
    pages?: { [id: string]: UiPage };
  }

  /** Pages of the built-in sets that a page of your own can follow. */
  export type UiPageAnchor = "WelcomeDlg" | "WelcomeLicenseDlg" | "LicenseDlg" | "ScopeDlg" | "FolderDlg" | "CustomizeDlg";

  export interface UiPage {
    /**
     * The page it follows: a page of the dialog set, or a page of your own listed before it.
     * Default: in front of the ready page (at the end of the "simple" set, where the last page
     * gets the Install button). SetupTypeDlg cannot be followed.
     */
    after?: UiPageAnchor | (string & {});
    /** Banner title (formatted text, e.g. "[ProductName] server"). */
    title: string;
    /** Banner text under the title. */
    description?: string;
    /** At most about 170 dialog units of controls (about six edit boxes with labels). */
    controls: UiPageControl[];
    /** Next (or Install) is enabled only while this condition is true, e.g. 'SERVER <> ""'. */
    nextCondition?: string;
  }

  /** A text: `&` is shown as is. The height follows the text; `lines` sets it. */
  export interface UiTextControl {
    type: "text";
    text: string;
    lines?: number;
  }
  /** An edit box. `label` is shown above it ("&" marks the access key). */
  export interface UiEditControl {
    type: "edit";
    property: Uppercase<string>;
    label?: string;
    /** Starting value (or give it in `properties`). */
    value?: string;
    /** Shows dots instead of the text, and keeps the value out of the log (MsiHiddenProperties). */
    password?: boolean;
    /** Most characters the user can type. Default 0: no limit. */
    maxLength?: number;
  }
  /** A check box: the property is "1" when checked, not set otherwise. */
  export interface UiCheckBoxControl {
    type: "checkBox";
    property: Uppercase<string>;
    text: string;
    checked?: boolean;
  }
  export interface UiChoice {
    value: string;
    /** Default: the value. */
    text?: string;
  }
  /** Radio buttons, one per choice. Default value: the first choice. */
  export interface UiRadioButtonsControl {
    type: "radioButtons";
    property: Uppercase<string>;
    value?: string;
    choices: UiChoice[];
  }
  /** A drop-down list. Default value: the first choice. */
  export interface UiComboBoxControl {
    type: "comboBox";
    property: Uppercase<string>;
    label?: string;
    value?: string;
    choices: UiChoice[];
  }
  export type UiPageControl = UiTextControl | UiEditControl | UiCheckBoxControl | UiRadioButtonsControl | UiComboBoxControl;

  // ---------------------------------------------------------------------------
  // Sequencing and custom actions

  /** Placement in a sequence table: exactly one of after / before / sequence. */
  export type SequencePlacement = {
    condition?: string;
  } & (
    | { after: StandardAction | (string & {}); before?: never; sequence?: never }
    | { before: StandardAction | (string & {}); after?: never; sequence?: never }
    | { sequence: number; after?: never; before?: never }
  );

  /**
   * A custom action implemented in JavaScript/TypeScript and run by the Kompou host DLL (QuickJS).
   * Prefer standard tables; `kompou build` warns when a script looks replaceable by one.
   */
  export interface ScriptCustomActionSpec {
    /** Script path relative to installer.ts; its default export is a CustomActionFunction. */
    script: string;
    /** Default "immediate". Deferred/rollback/commit actions run in the install script and only see `session.data`. */
    execute?: "immediate" | "deferred" | "rollback" | "commit";
    /** false = run as LocalSystem (deferred only). Default true. */
    impersonate?: boolean;
    /** Continue even if the script fails (msidbCustomActionTypeContinue). */
    ignoreResult?: boolean;
    /** Formatted text passed as CustomActionData, e.g. "[INSTALLFOLDER]". */
    data?: string;
    /**
     * Keep the formatted `data` out of the install log (msidbCustomActionTypeHideTarget). Automatic
     * when `data` references a property listed in `hiddenProperties`. Deferred actions only.
     */
    hideData?: boolean;
    /**
     * Where the action runs. `table` defaults to InstallExecuteSequence, the only table for
     * deferred, rollback and commit actions (KOMPOU1307). Without `sequence` the action is not
     * scheduled (warning KOMPOU1306).
     */
    sequence?: (SequencePlacement & { table?: SequenceTable }) | (SequencePlacement & { table?: SequenceTable })[];
  }

  /** A sequence entry of `sequences`: the action, and exactly one of after / before / sequence. */
  export type SequenceEntrySpec = { action: string } & SequencePlacement;

  // ---------------------------------------------------------------------------
  // Raw tables (escape hatch)

  /** A cell of a raw table row. Use { file } for binary (stream) columns. */
  export type Cell = string | number | null | { file: string };
  export type Row = { [column: string]: Cell };

  /**
   * IDT column type of a custom table: s<n> string, S<n> nullable string, l/L localizable string,
   * i2/i4 integer, I2/I4 nullable integer, v0 binary. Append "*" for primary key columns.
   */
  export type ColumnType = `${"s" | "S" | "l" | "L"}${number}${"" | "*"}` | `${"i" | "I"}${2 | 4}${"" | "*"}` | `${"v" | "V"}0`;

  export interface CustomTableSpec {
    columns: { [column: string]: ColumnType };
    rows?: Row[];
  }

  export type TablesSpec = { [T in keyof StandardTables]?: StandardTables[T][] } & {
    [table: string]: Row[] | CustomTableSpec;
  };

  // ---------------------------------------------------------------------------
  // defineProduct

  export interface ProductDefinition<D extends string, F extends string> {
    product: ProductInfo;
    arp?: ArpInfo;
    /** Default: enabled with a downgrade error message. `false` disables major upgrades. */
    majorUpgrade?: boolean | MajorUpgrade;
    media?: MediaInfo;
    directories?: { [K in D]: DirectorySpec<NoInfer<D>> };
    features?: { [K in F]: FeatureSpec<NoInfer<F>, NoInfer<D>> };
    components?: { [id: string]: ComponentSpec<NoInfer<D>, NoInfer<F>> };
    /** Property table. Identity properties (ProductName, ...) come from `product`. */
    properties?: { [name: string]: string | number };
    /** Added to SecureCustomProperties (public properties passed to the elevated install). */
    secureProperties?: string[];
    /**
     * MsiHiddenProperties: properties whose values are not written to the install log (passwords,
     * keys). Deferred script actions whose `data` references one of them hide their data too.
     */
    hiddenProperties?: string[];
    /** LaunchCondition table: the install stops with `message` when `condition` is false. */
    launchConditions?: { condition: string; message: string }[];
    /** AppSearch: property name (UPPERCASE) -> what to look for. */
    searches?: { [property: Uppercase<string>]: SearchSpec };
    /** Icon table: id -> file path. The id ends in the file's extension: .ico, .exe or .dll (KOMPOU1081). */
    icons?: { [id: string]: string };
    /** Binary table: id -> file path. */
    binaries?: { [id: string]: string };
    customActions?: { [id: string]: ScriptCustomActionSpec };
    /** Programs to close before the installation changes their files: id -> program (native action). */
    closeApplications?: { [id: string]: CloseApplicationSpec };
    /** Extra sequence entries, e.g. for raw CustomAction rows. */
    sequences?: { [T in SequenceTable]?: SequenceEntrySpec[] };
    /** Raw rows for any table (escape hatch). */
    tables?: TablesSpec;
    /** Installer dialogs. Omit for the basic progress UI only. */
    ui?: UiSpec<NoInfer<D>>;
    /**
     * What to code-sign and how (docs/signing.md). Signing runs only when a build is given
     * `--signing signing.json`, which says who signs (the tool, the certificate, the timestamp servers).
     */
    signing?: SigningPolicy;
    /**
     * The macOS installer package and disk image (`--target pkg`, `--target dmg`; docs/macos.md).
     */
    macos?: MacosSpec<NoInfer<F>>;
    /**
     * The Linux packages (`--target deb`, `--target rpm`; docs/linux.md).
     * @experimental May change in a minor version (docs/compatibility.md#experimental). Released versions of kompou
     * read it but do not build these targets.
     */
    linux?: LinuxSpec;
  }

  /**
   * What only the Linux targets read: `kompou build --target deb`, a package for Debian, Ubuntu and the systems made from
   * them, and `--target rpm`, one for Fedora, RHEL, openSUSE and theirs. A package has the files of all features. The other targets ignore this section.
   * @experimental May change in a minor version (docs/compatibility.md#experimental).
   */
  export interface LinuxSpec {
    /**
     * The name of the package, e.g. "example-synth": two or more lowercase letters, digits, "+", "-" and ".". Required for the
     * Linux targets; never change it afterwards (apt and dnf know the installed product by it).
     */
    packageName?: string;
    /** The version of the package, e.g. "2.0.0~beta1", which is older than "2.0.0". Default: product.version. */
    version?: string;
    /**
     * A number that counts before the version: a package with `epoch: 1` is newer than any without. For a product whose version
     * numbers started again; it can never go down afterwards. Default: 0, none.
     */
    epoch?: number;
    /**
     * What stands behind the version, "2" in "1.5-2": the revision of a .deb, the release of an .rpm. Raise it for a package that is
     * built again with the same version. Letters, digits, ".", "+" and "~", in an .rpm also "_" and "^". Default: none in a .deb, "1" in an .rpm.
     */
    revision?: string;
    /** Who users can write to: "Example, Inc. <support@example.com>". Required for the Linux targets. */
    maintainer?: string;
    /** What the product is, in one line. Default: product.description, else product.name. */
    summary?: string;
    /** More about the product, in several lines. */
    description?: string;
    /** The URL of the product's site. */
    homepage?: string;
    /**
     * Symbolic links: the path of the link -> the installed path of what it leads to, which the package has, e.g.
     * `{ "/usr/bin/example": "/opt/example/bin/example" }`.
     */
    links?: { [link: string]: string };
    /**
     * The installed paths of configuration files: an upgrade keeps what the user changed in them. Files below /etc are
     * configuration files without being listed.
     */
    configFiles?: string[];
    /**
     * Permissions of files and folders, by their installed paths, as octal digits in quotes: `{ "/etc/example/secret.conf": "0600" }`.
     * Default: 0755 for folders, programs and scripts, 0644 for other files. All of them belong to root.
     */
    modes?: { [path: string]: string };
    /**
     * Scripts for /bin/sh (relative to installer.ts), run as root before and after the files are installed. The first
     * argument is "install" or "upgrade".
     */
    preinstall?: string;
    postinstall?: string;
    /**
     * Scripts run before and after the files are deleted when the product is removed, not in an upgrade. The first argument
     * is "remove"; `postremove` runs again with "purge" when the user deletes the configuration files too (apt purge;
     * an .rpm has no such step).
     */
    preremove?: string;
    postremove?: string;
    /** What only a .deb has. */
    deb?: LinuxDebSpec;
    /** What only an .rpm has. */
    rpm?: LinuxRpmSpec;
  }

  /**
   * The relations of a .deb to other packages, as Debian writes them, and its section.
   * @experimental May change in a minor version (docs/compatibility.md#experimental).
   */
  export interface LinuxDebSpec {
    /**
     * The packages that the product needs, which apt installs with it, e.g. `["libc6 (>= 2.35)", "libgtk-3-0t64 | libgtk-3-0"]`.
     * Kompou does not find them out: a build with programs and without `depends` warns (docs/linux.md#dependencies).
     */
    depends?: string[];
    /** Packages that apt installs with it by default, but that the product works without. */
    recommends?: string[];
    /** Packages that cannot be installed at the same time. */
    conflicts?: string[];
    /** Packages whose files this one takes over, e.g. an earlier name of the product. */
    replaces?: string[];
    /** The section of the archive, e.g. "sound", "utils" or "devel". */
    section?: string;
  }

  /**
   * The license of an .rpm and its relations to other packages, as rpm writes them: "gtk3 >= 3.24", or "(a or b)".
   * @experimental May change in a minor version (docs/compatibility.md#experimental).
   */
  export interface LinuxRpmSpec {
    /** The license of the product as an SPDX expression, e.g. "MIT" or "LicenseRef-Proprietary". Required for `--target rpm`. */
    license?: string;
    /**
     * The packages that the product needs, which dnf installs with it. Kompou adds the shared libraries that the programs
     * load (docs/linux.md#dependencies): name what a program starts or opens while it runs.
     */
    requires?: string[];
    /** Packages that dnf installs with it by default, but that the product works without. */
    recommends?: string[];
    /** Packages that cannot be installed at the same time. */
    conflicts?: string[];
    /** Packages that this one replaces, e.g. an earlier name of the product. */
    obsoletes?: string[];
  }

  /**
   * What only the macOS targets read: `kompou build --target pkg` (an installer package) and
   * `--target dmg` (a disk image with the package). A Windows Installer build ignores it.
   */
  export interface MacosSpec<F extends string = string> {
    pkg?: MacPkgSpec<F>;
    dmg?: MacDmgSpec;
  }

  /**
   * The installer package (PackageInfo and Distribution). Each feature becomes a component package and
   * a choice of the installer; `product.scope` says where it can be installed (the whole computer, the
   * user's home folder, or either).
   */
  export interface MacPkgSpec<F extends string = string> {
    /**
     * The reverse-DNS prefix of the package identifiers, e.g. "com.example.synth"; a feature's package
     * is "<identifier>.<feature id in lowercase>". Required for the macOS targets; never change it
     * afterwards (the receipts of the installed packages are kept under it).
     */
    identifier?: string;
    /** The version of the packages: one to four numbers separated by ".". Default: product.version. */
    version?: string;
    /** The processors the product runs on. Default: both. */
    hostArchitectures?: ("arm64" | "x86_64")[];
    /** The oldest macOS the product installs on, e.g. "13.0". */
    minimumSystemVersion?: string;
    /**
     * The languages of the installer, e.g. ["en-US", "ja-JP"]: one package with the `loc()` texts and pages of each, of which
     * Installer shows the one that the Mac prefers. The first one names the files that the build writes. `--culture` builds a
     * package in that culture alone. What is installed is the same in every language (docs/macos.md#several-languages).
     * Default: the culture of the build.
     */
    cultures?: string[];
    /**
     * Pages of the installer: .txt, .rtf or .html files, or .rtfd folders for pages with pictures (relative to
     * installer.ts). Installer does not show the pictures of an .html page.
     */
    welcome?: string;
    readme?: string;
    /** The license the user accepts. Default: ui.license. */
    license?: string;
    conclusion?: string;
    /** A picture shown behind the pages, or its settings. A picture alone is not shown in the dark appearance. */
    background?: string | MacBackgroundSpec;
    /** Scripts run before and after the files are installed (executable files, relative to installer.ts). */
    preinstall?: string;
    postinstall?: string;
    /** Replaces the location of a macOS folder: folder id -> absolute path. */
    installLocations?: { [K in MacFolder]?: string };
    /**
     * The features that only earlier releases had: the id of each -> the features of this release that it became, or
     * `[]` when it was removed. An upgrade selects those when the old feature is installed, and removes the old one
     * (docs/macos.md#renamed-and-removed-features).
     */
    previousFeatures?: { [id: string]: F[] };
    /**
     * The identifiers of the packages of features, or of those in `previousFeatures`, instead of "<identifier>.<feature id in
     * lowercase>": for a product whose earlier packages another tool built, so that an upgrade and the uninstaller find what
     * those installed (docs/macos.md#packages-of-another-tool). `pkgutil --pkgs` lists the identifiers of the installed packages.
     */
    packageIdentifiers?: { [id: string]: string };
    /**
     * The uninstaller that the build writes next to the package, or into the disk image, "Uninstall <name>.pkg": a package that
     * removes what this one installed (docs/macos.md#uninstalling). Default: written. `false`: not written.
     */
    uninstaller?: false | MacUninstallerSpec;
  }

  /** The picture behind the pages of the installer. */
  export interface MacBackgroundSpec {
    /** The picture (relative to installer.ts). */
    file: string;
    /** The picture in the dark appearance; it can be the same file. Default: none is shown there. */
    dark?: string;
    /** Where the picture is in the window. Default: "bottomleft". */
    alignment?: "center" | "left" | "right" | "top" | "bottom" | "topleft" | "topright" | "bottomleft" | "bottomright";
    /** "none": its own size; "proportional": as large as fits into the window; "tofit": stretched to it. Default: "proportional". */
    scaling?: "none" | "proportional" | "tofit";
  }

  /**
   * What the uninstaller of a macOS package does besides removing the installed files.
   */
  export interface MacUninstallerSpec {
    /**
     * A script run before the files are deleted (an executable file, relative to installer.ts), which undoes what
     * `postinstall` and the product did. It gets the arguments of `postinstall`; when it fails, nothing is deleted.
     */
    script?: string;
  }

  /**
   * The disk image (UDZO) that carries the installer package and its uninstaller (`macos.pkg.uninstaller`).
   */
  export interface MacDmgSpec {
    /** The name of the volume. Default: product.name. */
    volumeName?: string;
    /** The picture of the Finder window (relative to installer.ts), on the volume in a hidden .background folder. */
    background?: string;
    /** The size of the Finder window in points (100 to 10000). Default: the size of a PNG background in pixels, else 640 x 400. */
    window?: { width: number; height: number };
    /** The size of the icons in the Finder window in points (16 to 512). Default: 128. */
    iconSize?: number;
  }

  /**
   * Which files are signed. Kompou signs copies of the files the package installs (File table) and
   * the DLLs of the Binary table: PE files (found by their headers, whatever the extension) and
   * scripts (.ps1 .psm1 .psd1 .vbs .wsf; .js only through `include`). The inputs are never changed.
   */
  export interface SigningPolicy {
    /** The description in the signature (UAC shows it for the package). Default: product.name. */
    description?: string;
    /** A URL with more information, stored in the signature. */
    url?: string;
    /**
     * Globs of source paths (relative to installer.ts; `*`, `?`, `**`; a pattern without `/` matches
     * the file name in any folder) signed although they are skipped otherwise (.js files).
     */
    include?: string[];
    /** Globs of source paths that are never signed (third-party files signed by their vendor). */
    exclude?: string[];
    /**
     * Files that are signed already: keep their signature ("skip", default), replace it ("replace";
     * not kernel-mode drivers), or add Kompou's signature to it ("append").
     */
    alreadySigned?: "skip" | "replace" | "append";
    /**
     * External cabinets: record their signer certificate in MsiDigitalSignature, so that Windows
     * Installer refuses a cabinet that was changed or replaced. Default true.
     */
    verifyExternalCabinets?: boolean;
  }

  export interface TableHandle<R> {
    add(row: R): TableHandle<R>;
    addMany(rows: R[]): TableHandle<R>;
  }

  export interface ProductHandle {
    /** Append rows to a standard table (typed) ... */
    table<T extends keyof StandardTables>(name: T): TableHandle<StandardTables[T]>;
    /** ... or to a custom table, declaring its columns the first time. */
    table(name: string, options?: { columns: { [column: string]: ColumnType } }): TableHandle<Row>;
    toJSON(): unknown;
  }

  /** Declares the installer. installer.ts must `export default defineProduct({...})`. */
  export function defineProduct<const D extends string = never, const F extends string = never>(
    definition: ProductDefinition<D, F>
  ): ProductHandle;

  /**
   * One component per file for everything below `source` (relative to installer.ts).
   * Sub-folders become directories under `options.directory`; spread both results:
   * `directories: { ...h.directories }`, `components: { ...h.components }`.
   * A folder `kompou-out`, where kompou-gui writes packages, is left out (warning KOMPOU0207).
   */
  export function importDirectory<const D extends string, const F extends string>(
    source: string,
    options: ImportDirectoryOptions<D, F>
  ): { directories: { [id: string]: DirectorySpec<string> }; components: { [id: string]: ComponentSpec<D, F> } };

  /**
   * @deprecated Renamed to {@link importDirectory} in v0.4.1. The old name still builds, with
   * warning KOMPOU0206, and will be removed.
   */
  export function harvestDirectory<const D extends string, const F extends string>(
    source: string,
    options: ImportDirectoryOptions<D, F>
  ): { directories: { [id: string]: DirectorySpec<string> }; components: { [id: string]: ComponentSpec<D, F> } };

  /** Options of {@link importDirectory}. */
  export interface ImportDirectoryOptions<D extends string, F extends string> {
    directory: D;
    feature: F;
    /** Start of the generated ids. Default: the folder name. A file's component id (and file id) is `${prefix}_${path}`. */
    prefix?: string;
    win64?: boolean;
    /**
     * Glob patterns of files and folders to leave out, matched case-insensitively against the
     * path below `source` ("bin/app.pdb"). `*` and `?` stay within a name, `**` crosses folders; a
     * pattern without "/" matches the name at any depth. An excluded folder takes its contents.
     * e.g. ["*.pdb", "**\/obj/**", "tests"]
     */
    exclude?: string | string[];
    /** Only files that match one of these patterns (same syntax as `exclude`). */
    include?: string | string[];
    /** Applied to every file, e.g. { readOnly: true } or { permissions: "D:..." }. */
    file?: Omit<FileSpec, "source" | "id" | "name" | "shortName" | "keyPath">;
    /** Applied to every component, e.g. { neverOverwrite: true } or { condition: "..." }. */
    component?: Pick<ComponentSpec<D, F>, "condition" | "permanent" | "neverOverwrite" | "sharedDllRefCount" | "transitive">;
  }

  /**
   * Registry rows from a .reg file exported by regedit ("Windows Registry Editor Version 5.00",
   * UTF-16 or UTF-8, or REGEDIT4). Spread the result into a component:
   * `Settings: { directory, feature, ...importRegFile("settings.reg", { keyPath: true }) }`.
   *
   * Strings, DWORD, binary, expandable and multi-string values become `registry` entries;
   * `[-Key]` and `"Name"=-` become `removeRegistry` entries. QWORD and other types are errors
   * (the Registry table cannot write them). Brackets in values are escaped, because the
   * Registry table would read `[NAME]` as a property; `formatted: true` keeps them as references.
   */
  export function importRegFile(
    path: string,
    options?: {
      /** The first value becomes the component's key path. */
      keyPath?: boolean;
      /** Write every key under this root instead, e.g. "HKMU" for a per-user or dual-purpose package. */
      root?: RegistryRoot;
      /** Keep [PROPERTY] references in values (formatted text). Default false: values are literal. */
      formatted?: boolean;
    }
  ): { registry: RegistrySpec[]; removeRegistry: RemoveRegistrySpec[] };

  /**
   * A text from the strings file of the build's culture (`strings/<culture>.json`, section
   * "strings"), e.g. `name: loc("ProductName")` or `` `${loc("Docs")} (PDF)` ``. Build once per
   * language with `kompou build --culture de-DE` (see docs/localization.md).
   */
  export function loc(id: string): string;

  /** A component for shortcuts in a per-user folder, with the HKCU key path Windows Installer requires. */
  export function shortcutComponent<const D extends string, const F extends string>(options: {
    directory: D | StandardDirectory;
    feature: F;
    /** HKCU key that holds the component's key path value. */
    registryKey: string;
    /** Name of the key path value (an integer 1). Default "Shortcuts_<directory>". */
    registryName?: string;
    shortcuts: Omit<ShortcutSpec<D>, "directory">[];
  }): ComponentSpec<D, F>;

  /** Reads a build-time environment variable (e.g. a version number from CI). */
  export function env(name: string): string | undefined;
  export function env(name: string, fallback: string): string;

  /**
   * What this build writes: "msi" (a Windows Installer package, the default), "pkg" (a macOS installer
   * package), "dmg" (a macOS disk image with the installer package), "deb" (a package for Debian and Ubuntu; experimental)
   * or "rpm" (a package for Fedora, RHEL and openSUSE; experimental), from
   * `kompou build --target`. One definition says per target what to install (docs/macos.md, docs/linux.md). A new release of
   * Kompou can add a target: ask for the ones you mean, not for "not msi".
   * `parent: target() === "msi" ? "ProgramFiles64Folder" : "MacApplicationsFolder"`.
   */
  export function target(): "msi" | "pkg" | "dmg" | "deb" | "rpm";

  /** kompou version that evaluates the definition. */
  export const version: string;

  // ---------------------------------------------------------------------------
  // Custom action scripts (run inside the installer by the Kompou host DLL)

  export interface Session {
    /** Name of the running custom action. */
    readonly action: string;
    readonly mode: "immediate" | "deferred" | "rollback" | "commit";
    /** CustomActionData (deferred/rollback/commit): the formatted `data` of the action. */
    readonly data: string;
    /** MsiGetProperty. Deferred actions can only read a few properties; use `data` instead. */
    property(name: string): string;
    /** MsiSetProperty (immediate actions only). */
    setProperty(name: string, value: string): void;
    /** MsiFormatRecord: expands [Property], [#File], [$Component] ... */
    format(text: string): string;
    /** MsiEvaluateCondition. */
    evaluateCondition(condition: string): boolean;
    /** Writes to the installer log (msiexec /l*v). */
    log(message: string): void;
  }

  /** "success" (default), "failure" (rolls back the install), "skip" (skip remaining actions), "cancel". */
  export type CustomActionResult = "success" | "failure" | "skip" | "cancel" | void;
  export type CustomActionFunction = (session: Session) => CustomActionResult;

  /** Identity helper that gives the function its type: `export default defineCustomAction((s) => {...})`. */
  export function defineCustomAction(fn: CustomActionFunction): CustomActionFunction;

  // ---------------------------------------------------------------------------
  // Standard table row types (generated by tools/gen-dts.py from the schema)
  // BEGIN GENERATED TABLES
  export interface StandardTables {
    ActionText: ActionTextRow;
    AdminExecuteSequence: AdminExecuteSequenceRow;
    AdminUISequence: AdminUISequenceRow;
    AdvtExecuteSequence: AdvtExecuteSequenceRow;
    AdvtUISequence: AdvtUISequenceRow;
    AppId: AppIdRow;
    AppSearch: AppSearchRow;
    BBControl: BBControlRow;
    Billboard: BillboardRow;
    Binary: BinaryRow;
    BindImage: BindImageRow;
    CCPSearch: CCPSearchRow;
    CheckBox: CheckBoxRow;
    Class: ClassRow;
    ComboBox: ComboBoxRow;
    CompLocator: CompLocatorRow;
    Complus: ComplusRow;
    Component: ComponentRow;
    Condition: ConditionRow;
    Control: ControlRow;
    ControlCondition: ControlConditionRow;
    ControlEvent: ControlEventRow;
    CreateFolder: CreateFolderRow;
    CustomAction: CustomActionRow;
    Dialog: DialogRow;
    Directory: DirectoryRow;
    DrLocator: DrLocatorRow;
    DuplicateFile: DuplicateFileRow;
    Environment: EnvironmentRow;
    Error: ErrorRow;
    EventMapping: EventMappingRow;
    Extension: ExtensionRow;
    Feature: FeatureRow;
    FeatureComponents: FeatureComponentsRow;
    File: FileRow;
    FileSFPCatalog: FileSFPCatalogRow;
    Font: FontRow;
    Icon: IconRow;
    IniFile: IniFileRow;
    IniLocator: IniLocatorRow;
    InstallExecuteSequence: InstallExecuteSequenceRow;
    InstallUISequence: InstallUISequenceRow;
    IsolatedComponent: IsolatedComponentRow;
    LaunchCondition: LaunchConditionRow;
    ListBox: ListBoxRow;
    ListView: ListViewRow;
    LockPermissions: LockPermissionsRow;
    Media: MediaRow;
    MIME: MIMERow;
    MoveFile: MoveFileRow;
    MsiAssembly: MsiAssemblyRow;
    MsiAssemblyName: MsiAssemblyNameRow;
    MsiDigitalCertificate: MsiDigitalCertificateRow;
    MsiDigitalSignature: MsiDigitalSignatureRow;
    MsiEmbeddedChainer: MsiEmbeddedChainerRow;
    MsiFileHash: MsiFileHashRow;
    MsiLockPermissionsEx: MsiLockPermissionsExRow;
    MsiPatchCertificate: MsiPatchCertificateRow;
    MsiPatchHeaders: MsiPatchHeadersRow;
    MsiServiceConfig: MsiServiceConfigRow;
    MsiSFCBypass: MsiSFCBypassRow;
    MsiShortcutProperty: MsiShortcutPropertyRow;
    ODBCAttribute: ODBCAttributeRow;
    ODBCDataSource: ODBCDataSourceRow;
    ODBCDriver: ODBCDriverRow;
    ODBCSourceAttribute: ODBCSourceAttributeRow;
    ODBCTranslator: ODBCTranslatorRow;
    Patch: PatchRow;
    PatchPackage: PatchPackageRow;
    ProgId: ProgIdRow;
    Property: PropertyRow;
    PublishComponent: PublishComponentRow;
    RadioButton: RadioButtonRow;
    Registry: RegistryRow;
    RegLocator: RegLocatorRow;
    RemoveFile: RemoveFileRow;
    RemoveIniFile: RemoveIniFileRow;
    RemoveRegistry: RemoveRegistryRow;
    ReserveCost: ReserveCostRow;
    SelfReg: SelfRegRow;
    ServiceControl: ServiceControlRow;
    ServiceInstall: ServiceInstallRow;
    SFPCatalog: SFPCatalogRow;
    Shortcut: ShortcutRow;
    Signature: SignatureRow;
    TextStyle: TextStyleRow;
    TypeLib: TypeLibRow;
    UIText: UITextRow;
    Upgrade: UpgradeRow;
    Verb: VerbRow;
  }
  /** ActionText table row. */
  export type ActionTextRow = {
    /** primary key, Identifier */ Action: string;
    /** Text */ Description?: string | null;
    /** Template */ Template?: string | null;
  };
  /** AdminExecuteSequence table row. */
  export type AdminExecuteSequenceRow = {
    /** primary key, Identifier */ Action: string;
    /** Condition */ Condition?: string | null;
    Sequence?: number | null;
  };
  /** AdminUISequence table row. */
  export type AdminUISequenceRow = {
    /** primary key, Identifier */ Action: string;
    /** Condition */ Condition?: string | null;
    Sequence?: number | null;
  };
  /** AdvtExecuteSequence table row. */
  export type AdvtExecuteSequenceRow = {
    /** primary key, Identifier */ Action: string;
    /** Condition */ Condition?: string | null;
    Sequence?: number | null;
  };
  /** AdvtUISequence table row. */
  export type AdvtUISequenceRow = {
    /** primary key, Identifier */ Action: string;
    /** Condition */ Condition?: string | null;
    Sequence?: number | null;
  };
  /** AppId table row. */
  export type AppIdRow = {
    /** primary key, Guid */ AppId: string;
    /** Formatted */ RemoteServerName?: string | null;
    /** Text */ LocalService?: string | null;
    /** Text */ ServiceParameters?: string | null;
    /** Text */ DllSurrogate?: string | null;
    ActivateAtStorage?: number | null;
    RunAsInteractiveUser?: number | null;
  };
  /** AppSearch table row. */
  export type AppSearchRow = {
    /** primary key, Identifier */ Property: string;
    /** primary key, Identifier, -> Signature;RegLocator;IniLocator;DrLocator;CompLocator */ Signature_: string;
  };
  /** BBControl table row. */
  export type BBControlRow = {
    /** primary key, Identifier, -> Billboard */ Billboard_: string;
    /** primary key, Identifier */ BBControl: string;
    /** Identifier */ Type: string;
    X: number;
    Y: number;
    Width: number;
    Height: number;
    Attributes?: number | null;
    /** Text */ Text?: string | null;
  };
  /** Billboard table row. */
  export type BillboardRow = {
    /** primary key, Identifier */ Billboard: string;
    /** Identifier, -> Feature */ Feature_: string;
    /** Identifier */ Action?: string | null;
    Ordering?: number | null;
  };
  /** Binary table row. */
  export type BinaryRow = {
    /** primary key, Identifier */ Name: string;
    /** Binary */ Data: { file: string };
  };
  /** BindImage table row. */
  export type BindImageRow = {
    /** primary key, Identifier, -> File */ File_: string;
    /** Paths */ Path?: string | null;
  };
  /** CCPSearch table row. */
  export type CCPSearchRow = {
    /** primary key, Identifier, -> Signature;RegLocator;IniLocator;DrLocator;CompLocator */ Signature_: string;
  };
  /** CheckBox table row. */
  export type CheckBoxRow = {
    /** primary key, Identifier */ Property: string;
    /** Formatted */ Value?: string | null;
  };
  /** Class table row. */
  export type ClassRow = {
    /** primary key, Guid */ CLSID: string;
    /** primary key, Identifier */ Context: string;
    /** primary key, Identifier, -> Component */ Component_: string;
    /** Text, -> ProgId */ ProgId_Default?: string | null;
    /** Text */ Description?: string | null;
    /** Guid, -> AppId */ AppId_?: string | null;
    /** Text */ FileTypeMask?: string | null;
    /** Identifier, -> Icon */ Icon_?: string | null;
    IconIndex?: number | null;
    /** Filename */ DefInprocHandler?: "1" | "2" | "3" | null;
    /** Formatted */ Argument?: string | null;
    /** Identifier, -> Feature */ Feature_: string;
    Attributes?: number | null;
  };
  /** ComboBox table row. */
  export type ComboBoxRow = {
    /** primary key, Identifier */ Property: string;
    /** primary key */ Order: number;
    /** Formatted */ Value: string;
    /** Formatted */ Text?: string | null;
  };
  /** CompLocator table row. */
  export type CompLocatorRow = {
    /** primary key, Identifier */ Signature_: string;
    /** Guid */ ComponentId: string;
    Type?: number | null;
  };
  /** Complus table row. */
  export type ComplusRow = {
    /** primary key, Identifier, -> Component */ Component_: string;
    /** primary key */ ExpType?: number | null;
  };
  /** Component table row. */
  export type ComponentRow = {
    /** primary key, Identifier */ Component: string;
    /** Guid */ ComponentId?: string | null;
    /** Identifier, -> Directory */ Directory_: string;
    Attributes: number;
    /** Condition */ Condition?: string | null;
    /** Identifier, -> File;Registry;ODBCDataSource */ KeyPath?: string | null;
  };
  /** Condition table row. */
  export type ConditionRow = {
    /** primary key, Identifier, -> Feature */ Feature_: string;
    /** primary key */ Level: number;
    /** Condition */ Condition?: string | null;
  };
  /** Control table row. */
  export type ControlRow = {
    /** primary key, Identifier, -> Dialog */ Dialog_: string;
    /** primary key, Identifier */ Control: string;
    /** Identifier */ Type: string;
    X: number;
    Y: number;
    Width: number;
    Height: number;
    Attributes?: number | null;
    /** Identifier */ Property?: string | null;
    /** Formatted */ Text?: string | null;
    /** Identifier, -> Control */ Control_Next?: string | null;
    /** Text */ Help?: string | null;
  };
  /** ControlCondition table row. */
  export type ControlConditionRow = {
    /** primary key, Identifier, -> Dialog */ Dialog_: string;
    /** primary key, Identifier, -> Control */ Control_: string;
    /** primary key */ Action: "Default" | "Disable" | "Enable" | "Hide" | "Show";
    /** primary key, Condition */ Condition: string;
  };
  /** ControlEvent table row. */
  export type ControlEventRow = {
    /** primary key, Identifier, -> Dialog */ Dialog_: string;
    /** primary key, Identifier, -> Control */ Control_: string;
    /** primary key, Formatted */ Event: string;
    /** primary key, Formatted */ Argument: string;
    /** primary key, Condition */ Condition?: string | null;
    Ordering?: number | null;
  };
  /** CreateFolder table row. */
  export type CreateFolderRow = {
    /** primary key, Identifier, -> Directory */ Directory_: string;
    /** primary key, Identifier, -> Component */ Component_: string;
  };
  /** CustomAction table row. */
  export type CustomActionRow = {
    /** primary key, Identifier */ Action: string;
    Type: number;
    /** CustomSource */ Source?: string | null;
    /** Formatted */ Target?: string | null;
    ExtendedType?: number | null;
  };
  /** Dialog table row. */
  export type DialogRow = {
    /** primary key, Identifier */ Dialog: string;
    HCentering: number;
    VCentering: number;
    Width: number;
    Height: number;
    Attributes?: number | null;
    /** Formatted */ Title?: string | null;
    /** Identifier, -> Control */ Control_First: string;
    /** Identifier, -> Control */ Control_Default?: string | null;
    /** Identifier, -> Control */ Control_Cancel?: string | null;
  };
  /** Directory table row. */
  export type DirectoryRow = {
    /** primary key, Identifier */ Directory: string;
    /** Identifier, -> Directory */ Directory_Parent?: string | null;
    /** DefaultDir */ DefaultDir: string;
  };
  /** DrLocator table row. */
  export type DrLocatorRow = {
    /** primary key, Identifier */ Signature_: string;
    /** primary key, Identifier */ Parent?: string | null;
    /** primary key, AnyPath */ Path?: string | null;
    Depth?: number | null;
  };
  /** DuplicateFile table row. */
  export type DuplicateFileRow = {
    /** primary key, Identifier */ FileKey: string;
    /** Identifier, -> Component */ Component_: string;
    /** Identifier, -> File */ File_: string;
    /** Filename */ DestName?: string | null;
    /** Identifier */ DestFolder?: string | null;
  };
  /** Environment table row. */
  export type EnvironmentRow = {
    /** primary key, Identifier */ Environment: string;
    /** Text */ Name: string;
    /** Formatted */ Value?: string | null;
    /** Identifier, -> Component */ Component_: string;
  };
  /** Error table row. */
  export type ErrorRow = {
    /** primary key */ Error: number;
    /** Template */ Message?: string | null;
  };
  /** EventMapping table row. */
  export type EventMappingRow = {
    /** primary key, Identifier, -> Dialog */ Dialog_: string;
    /** primary key, Identifier, -> Control */ Control_: string;
    /** primary key, Identifier */ Event: string;
    /** Identifier */ Attribute: string;
  };
  /** Extension table row. */
  export type ExtensionRow = {
    /** primary key, Text */ Extension: string;
    /** primary key, Identifier, -> Component */ Component_: string;
    /** Text, -> ProgId */ ProgId_?: string | null;
    /** Text, -> MIME */ MIME_?: string | null;
    /** Identifier, -> Feature */ Feature_: string;
  };
  /** Feature table row. */
  export type FeatureRow = {
    /** primary key, Identifier */ Feature: string;
    /** Identifier, -> Feature */ Feature_Parent?: string | null;
    /** Text */ Title?: string | null;
    /** Text */ Description?: string | null;
    Display?: number | null;
    Level: number;
    /** UpperCase, -> Directory */ Directory_?: string | null;
    Attributes: number;
  };
  /** FeatureComponents table row. */
  export type FeatureComponentsRow = {
    /** primary key, Identifier, -> Feature */ Feature_: string;
    /** primary key, Identifier, -> Component */ Component_: string;
  };
  /** File table row. */
  export type FileRow = {
    /** primary key, Identifier */ File: string;
    /** Identifier, -> Component */ Component_: string;
    /** Filename */ FileName: string;
    FileSize: number;
    /** Version, -> File */ Version?: string | null;
    /** Language */ Language?: string | null;
    Attributes?: number | null;
    Sequence: number;
  };
  /** FileSFPCatalog table row. */
  export type FileSFPCatalogRow = {
    /** primary key, Identifier, -> File */ File_: string;
    /** primary key, Filename, -> SFPCatalog */ SFPCatalog_: string;
  };
  /** Font table row. */
  export type FontRow = {
    /** primary key, Identifier, -> File */ File_: string;
    /** Text */ FontTitle?: string | null;
  };
  /** Icon table row. */
  export type IconRow = {
    /** primary key, Identifier */ Name: string;
    /** Binary */ Data: { file: string };
  };
  /** IniFile table row. */
  export type IniFileRow = {
    /** primary key, Identifier */ IniFile: string;
    /** Filename */ FileName: string;
    /** Identifier */ DirProperty?: string | null;
    /** Formatted */ Section: string;
    /** Formatted */ Key: string;
    /** Formatted */ Value: string;
    Action: number;
    /** Identifier, -> Component */ Component_: string;
  };
  /** IniLocator table row. */
  export type IniLocatorRow = {
    /** primary key, Identifier */ Signature_: string;
    /** Filename */ FileName: string;
    /** Text */ Section: string;
    /** Text */ Key: string;
    Field?: number | null;
    Type?: number | null;
  };
  /** InstallExecuteSequence table row. */
  export type InstallExecuteSequenceRow = {
    /** primary key, Identifier */ Action: string;
    /** Condition */ Condition?: string | null;
    Sequence?: number | null;
  };
  /** InstallUISequence table row. */
  export type InstallUISequenceRow = {
    /** primary key, Identifier */ Action: string;
    /** Condition */ Condition?: string | null;
    Sequence?: number | null;
  };
  /** IsolatedComponent table row. */
  export type IsolatedComponentRow = {
    /** primary key, Identifier, -> Component */ Component_Shared: string;
    /** primary key, Identifier, -> Component */ Component_Application: string;
  };
  /** LaunchCondition table row. */
  export type LaunchConditionRow = {
    /** primary key, Condition */ Condition: string;
    /** Formatted */ Description: string;
  };
  /** ListBox table row. */
  export type ListBoxRow = {
    /** primary key, Identifier */ Property: string;
    /** primary key */ Order: number;
    /** Formatted */ Value: string;
    /** Text */ Text?: string | null;
  };
  /** ListView table row. */
  export type ListViewRow = {
    /** primary key, Identifier */ Property: string;
    /** primary key */ Order: number;
    /** Identifier */ Value: string;
    /** Text */ Text?: string | null;
    /** Identifier, -> Binary */ Binary_?: string | null;
  };
  /** LockPermissions table row. */
  export type LockPermissionsRow = {
    /** primary key, Identifier */ LockObject: string;
    /** primary key, Identifier */ Table: "Directory" | "File" | "Registry";
    /** primary key, Formatted */ Domain?: string | null;
    /** primary key, Formatted */ User: string;
    Permission?: number | null;
  };
  /** Media table row. */
  export type MediaRow = {
    /** primary key */ DiskId: number;
    LastSequence: number;
    /** Text */ DiskPrompt?: string | null;
    /** Cabinet */ Cabinet?: string | null;
    /** Text */ VolumeLabel?: string | null;
    /** Property */ Source?: string | null;
  };
  /** MIME table row. */
  export type MIMERow = {
    /** primary key, Text */ ContentType: string;
    /** Text, -> Extension */ Extension_: string;
    /** Guid */ CLSID?: string | null;
  };
  /** MoveFile table row. */
  export type MoveFileRow = {
    /** primary key, Identifier */ FileKey: string;
    /** Identifier, -> Component */ Component_: string;
    /** Text */ SourceName?: string | null;
    /** Filename */ DestName?: string | null;
    /** Identifier */ SourceFolder?: string | null;
    /** Identifier */ DestFolder: string;
    Options: number;
  };
  /** MsiAssembly table row. */
  export type MsiAssemblyRow = {
    /** primary key, Identifier, -> Component */ Component_: string;
    /** Identifier, -> Feature */ Feature_: string;
    /** Identifier, -> File */ File_Manifest?: string | null;
    /** Identifier, -> File */ File_Application?: string | null;
    Attributes?: number | null;
  };
  /** MsiAssemblyName table row. */
  export type MsiAssemblyNameRow = {
    /** primary key, Identifier, -> Component */ Component_: string;
    /** primary key, Text */ Name: string;
    /** Text */ Value: string;
  };
  /** MsiDigitalCertificate table row. */
  export type MsiDigitalCertificateRow = {
    /** primary key, Identifier */ DigitalCertificate: string;
    /** Binary */ CertData: { file: string };
  };
  /** MsiDigitalSignature table row. */
  export type MsiDigitalSignatureRow = {
    /** primary key */ Table: "Media";
    /** primary key, Text */ SignObject: string;
    /** Identifier, -> MsiDigitalCertificate */ DigitalCertificate_: string;
    /** Binary */ Hash?: { file: string } | null;
  };
  /** MsiEmbeddedChainer table row. */
  export type MsiEmbeddedChainerRow = {
    /** primary key, Identifier */ MsiEmbeddedChainer: string;
    /** Condition */ Condition?: string | null;
    /** Text */ CommandLine?: string | null;
    /** CustomSource */ Source: string;
    Type?: number | null;
  };
  /** MsiFileHash table row. */
  export type MsiFileHashRow = {
    /** primary key, Identifier, -> File */ File_: string;
    Options: number;
    HashPart1: number;
    HashPart2: number;
    HashPart3: number;
    HashPart4: number;
  };
  /** MsiLockPermissionsEx table row. */
  export type MsiLockPermissionsExRow = {
    /** primary key, Identifier */ MsiLockPermissionsEx: string;
    /** Identifier */ LockObject: string;
    /** Identifier */ Table: "CreateFolder" | "File" | "Registry" | "ServiceInstall";
    /** FormattedSDDLText */ SDDLText: string;
    /** Formatted */ Condition?: string | null;
  };
  /** MsiPatchCertificate table row. */
  export type MsiPatchCertificateRow = {
    /** primary key, Identifier */ PatchCertificate: string;
    /** Identifier, -> MsiDigitalCertificate */ DigitalCertificate_: string;
  };
  /** MsiPatchHeaders table row. */
  export type MsiPatchHeadersRow = {
    /** primary key, Identifier */ StreamRef: string;
    /** Binary */ Header: { file: string };
  };
  /** MsiServiceConfig table row. */
  export type MsiServiceConfigRow = {
    /** primary key, Identifier */ MsiServiceConfig: string;
    /** Formatted */ Name: string;
    Event: number;
    ConfigType: number;
    /** Text */ Argument?: string | null;
    /** Identifier, -> Component */ Component_: string;
  };
  /** MsiSFCBypass table row. */
  export type MsiSFCBypassRow = {
    /** primary key, Identifier, -> File */ File_: string;
  };
  /** MsiShortcutProperty table row. */
  export type MsiShortcutPropertyRow = {
    /** primary key, Identifier */ MsiShortcutProperty: string;
    /** Identifier, -> Shortcut */ Shortcut_: string;
    /** Formatted */ PropertyKey: string;
    /** Formatted */ PropVariantValue: string;
  };
  /** ODBCAttribute table row. */
  export type ODBCAttributeRow = {
    /** primary key, Identifier, -> ODBCDriver */ Driver_: string;
    /** primary key, Text */ Attribute: string;
    /** Text */ Value?: string | null;
  };
  /** ODBCDataSource table row. */
  export type ODBCDataSourceRow = {
    /** primary key, Identifier */ DataSource: string;
    /** Identifier, -> Component */ Component_: string;
    /** Text */ Description: string;
    /** Text */ DriverDescription: string;
    Registration: number;
  };
  /** ODBCDriver table row. */
  export type ODBCDriverRow = {
    /** primary key, Identifier */ Driver: string;
    /** Identifier, -> Component */ Component_: string;
    /** Text */ Description: string;
    /** Identifier, -> File */ File_: string;
    /** Identifier, -> File */ File_Setup?: string | null;
  };
  /** ODBCSourceAttribute table row. */
  export type ODBCSourceAttributeRow = {
    /** primary key, Identifier, -> ODBCDataSource */ DataSource_: string;
    /** primary key, Text */ Attribute: string;
    /** Text */ Value?: string | null;
  };
  /** ODBCTranslator table row. */
  export type ODBCTranslatorRow = {
    /** primary key, Identifier */ Translator: string;
    /** Identifier, -> Component */ Component_: string;
    /** Text */ Description: string;
    /** Identifier, -> File */ File_: string;
    /** Identifier, -> File */ File_Setup?: string | null;
  };
  /** Patch table row. */
  export type PatchRow = {
    /** primary key, Identifier */ File_: string;
    /** primary key */ Sequence: number;
    PatchSize: number;
    Attributes: number;
    /** Binary */ Header: { file: string };
    /** Identifier */ StreamRef_?: string | null;
  };
  /** PatchPackage table row. */
  export type PatchPackageRow = {
    /** primary key, Guid */ PatchId: string;
    Media_: number;
  };
  /** ProgId table row. */
  export type ProgIdRow = {
    /** primary key, Text */ ProgId: string;
    /** Text, -> ProgId */ ProgId_Parent?: string | null;
    /** Guid, -> Class */ Class_?: string | null;
    /** Text */ Description?: string | null;
    /** Identifier, -> Icon */ Icon_?: string | null;
    IconIndex?: number | null;
  };
  /** Property table row. */
  export type PropertyRow = {
    /** primary key, Identifier */ Property: string;
    /** Text */ Value: string;
  };
  /** PublishComponent table row. */
  export type PublishComponentRow = {
    /** primary key, Guid */ ComponentId: string;
    /** primary key, Text */ Qualifier: string;
    /** primary key, Identifier, -> Component */ Component_: string;
    /** Text */ AppData?: string | null;
    /** Identifier, -> Feature */ Feature_: string;
  };
  /** RadioButton table row. */
  export type RadioButtonRow = {
    /** primary key, Identifier */ Property: string;
    /** primary key */ Order: number;
    /** Formatted */ Value: string;
    X: number;
    Y: number;
    Width: number;
    Height: number;
    /** Text */ Text?: string | null;
    /** Text */ Help?: string | null;
  };
  /** Registry table row. */
  export type RegistryRow = {
    /** primary key, Identifier */ Registry: string;
    Root: number;
    /** RegPath */ Key: string;
    /** Formatted */ Name?: string | null;
    /** Formatted */ Value?: string | null;
    /** Identifier, -> Component */ Component_: string;
  };
  /** RegLocator table row. */
  export type RegLocatorRow = {
    /** primary key, Identifier */ Signature_: string;
    Root: number;
    /** RegPath */ Key: string;
    /** Formatted */ Name?: string | null;
    Type?: number | null;
  };
  /** RemoveFile table row. */
  export type RemoveFileRow = {
    /** primary key, Identifier */ FileKey: string;
    /** Identifier, -> Component */ Component_: string;
    /** WildCardFilename */ FileName?: string | null;
    /** Identifier */ DirProperty: string;
    InstallMode: number;
  };
  /** RemoveIniFile table row. */
  export type RemoveIniFileRow = {
    /** primary key, Identifier */ RemoveIniFile: string;
    /** Filename */ FileName: string;
    /** Identifier */ DirProperty?: string | null;
    /** Formatted */ Section: string;
    /** Formatted */ Key: string;
    /** Formatted */ Value?: string | null;
    Action: number;
    /** Identifier, -> Component */ Component_: string;
  };
  /** RemoveRegistry table row. */
  export type RemoveRegistryRow = {
    /** primary key, Identifier */ RemoveRegistry: string;
    Root: number;
    /** RegPath */ Key: string;
    /** Formatted */ Name?: string | null;
    /** Identifier, -> Component */ Component_: string;
  };
  /** ReserveCost table row. */
  export type ReserveCostRow = {
    /** primary key, Identifier */ ReserveKey: string;
    /** Identifier, -> Component */ Component_: string;
    /** Identifier */ ReserveFolder?: string | null;
    ReserveLocal: number;
    ReserveSource: number;
  };
  /** SelfReg table row. */
  export type SelfRegRow = {
    /** primary key, Identifier, -> File */ File_: string;
    Cost?: number | null;
  };
  /** ServiceControl table row. */
  export type ServiceControlRow = {
    /** primary key, Identifier */ ServiceControl: string;
    /** Formatted */ Name: string;
    Event: number;
    /** Formatted */ Arguments?: string | null;
    Wait?: number | null;
    /** Identifier, -> Component */ Component_: string;
  };
  /** ServiceInstall table row. */
  export type ServiceInstallRow = {
    /** primary key, Identifier */ ServiceInstall: string;
    /** Formatted */ Name: string;
    /** Formatted */ DisplayName?: string | null;
    ServiceType: number;
    StartType: number;
    ErrorControl: number;
    /** Formatted */ LoadOrderGroup?: string | null;
    /** Formatted */ Dependencies?: string | null;
    /** Formatted */ StartName?: string | null;
    /** Formatted */ Password?: string | null;
    /** Formatted */ Arguments?: string | null;
    /** Identifier, -> Component */ Component_: string;
    /** Text */ Description?: string | null;
  };
  /** SFPCatalog table row. */
  export type SFPCatalogRow = {
    /** primary key, Filename */ SFPCatalog: string;
    /** Binary */ Catalog: { file: string };
    /** Formatted */ Dependency?: string | null;
  };
  /** Shortcut table row. */
  export type ShortcutRow = {
    /** primary key, Identifier */ Shortcut: string;
    /** Identifier, -> Directory */ Directory_: string;
    /** Filename */ Name: string;
    /** Identifier, -> Component */ Component_: string;
    /** Shortcut */ Target: string;
    /** Formatted */ Arguments?: string | null;
    /** Text */ Description?: string | null;
    Hotkey?: number | null;
    /** Identifier, -> Icon */ Icon_?: string | null;
    IconIndex?: number | null;
    ShowCmd?: number | null;
    /** Identifier */ WkDir?: string | null;
    /** Formatted */ DisplayResourceDLL?: string | null;
    DisplayResourceId?: number | null;
    /** Formatted */ DescriptionResourceDLL?: string | null;
    DescriptionResourceId?: number | null;
  };
  /** Signature table row. */
  export type SignatureRow = {
    /** primary key, Identifier */ Signature: string;
    /** Text */ FileName: string;
    /** Text */ MinVersion?: string | null;
    /** Text */ MaxVersion?: string | null;
    MinSize?: number | null;
    MaxSize?: number | null;
    MinDate?: number | null;
    MaxDate?: number | null;
    /** Language */ Languages?: string | null;
  };
  /** TextStyle table row. */
  export type TextStyleRow = {
    /** primary key, Identifier */ TextStyle: string;
    /** Text */ FaceName: string;
    Size: number;
    Color?: number | null;
    StyleBits?: number | null;
  };
  /** TypeLib table row. */
  export type TypeLibRow = {
    /** primary key, Guid */ LibID: string;
    /** primary key */ Language: number;
    /** primary key, Identifier, -> Component */ Component_: string;
    Version?: number | null;
    /** Text */ Description?: string | null;
    /** Identifier, -> Directory */ Directory_?: string | null;
    /** Identifier, -> Feature */ Feature_: string;
    Cost?: number | null;
  };
  /** UIText table row. */
  export type UITextRow = {
    /** primary key, Identifier */ Key: string;
    /** Text */ Text?: string | null;
  };
  /** Upgrade table row. */
  export type UpgradeRow = {
    /** primary key, Guid */ UpgradeCode: string;
    /** primary key, Text */ VersionMin?: string | null;
    /** primary key, Text */ VersionMax?: string | null;
    /** primary key, Language */ Language?: string | null;
    /** primary key */ Attributes: number;
    /** Formatted */ Remove?: string | null;
    /** UpperCase */ ActionProperty: string;
  };
  /** Verb table row. */
  export type VerbRow = {
    /** primary key, Text, -> Extension */ Extension_: string;
    /** primary key, Text */ Verb: string;
    Sequence?: number | null;
    /** Formatted */ Command?: string | null;
    /** Formatted */ Argument?: string | null;
  };
  // END GENERATED TABLES
}
