// Intermediate representation (IR) of an installer definition.
//
// The IR is what the front end (installer.ts evaluated by QuickJS) produces and
// what back ends consume. Concepts map 1:1 to Windows Installer concepts
// (Feature / Component / Directory / File / Registry / Shortcut ...) because
// Kompou is "MSI first", but the IR deliberately does NOT contain table
// encodings (attribute bit fields, sequence numbers, short names, GUIDs that
// are derived, ...). Those are decided by the MSI back end (src/msi), which
// keeps the door open for other back ends (e.g. MSIX) later.
//
// Everything MSI-specific that has no portable meaning lives in `MsiExtras`; what only the macOS
// back ends (src/pkg, src/dmg) read lives in `MacosExtras`, and what only the Linux one (src/linuxpkg) reads in `LinuxExtras`.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace kompou::ir {

/// PerUserOrMachine: a dual-purpose package (ALLUSERS=2, MSIINSTALLPERUSER=1 by default) whose
/// scope can be switched with MSIINSTALLPERUSER="" on the command line or in the `scope` dialogs.
enum class InstallScope { PerMachine, PerUser, PerUserOrMachine };
enum class Platform { X86, X64, Arm64 };

struct Product {
    std::string name;
    std::string manufacturer;
    std::string version;      // "major.minor.build" (each part bounded as ProductVersion requires)
    std::string upgradeCode;  // normalised GUID
    std::optional<std::string> productCode; // explicit GUID; derived when absent
    int language = 1033;      // default: the LCID of the build's culture
    int codepage = 1252;      // default: the ANSI code page of the build's culture
    bool languageSet = false, codepageSet = false;  // given in the definition
    std::string culture;      // "ja-JP" (set by ir::applyCulture)
    InstallScope scope = InstallScope::PerMachine;
    Platform platform = Platform::X64;
    std::string description;
    std::string comments;
    std::string keywords;
};

/// Add/Remove Programs (ARP*) presentation.
struct Arp {
    std::string contact, helpLink, helpTelephone, aboutLink, updateLink, comments, readme;
    std::string icon;  // Icon id
    bool noModify = true;
    bool noRepair = false;
    bool noRemove = false;
};

struct MajorUpgrade {
    bool enabled = true;
    bool allowDowngrades = false;
    bool allowSameVersionUpgrades = false;
    bool migrateFeatures = true;
    std::string downgradeErrorMessage = "A newer version of [ProductName] is already installed.";
    /// Where RemoveExistingProducts goes: afterInstallValidate | afterInstallInitialize |
    /// afterInstallExecute | afterInstallFinalize
    std::string schedule = "afterInstallValidate";
};

struct Media {
    /// embedded: cabinets inside the .msi; external: cabinet files next to it;
    /// uncompressed: loose files in a source folder tree next to it.
    std::string layout = "embedded";
    std::string cabinet = "product.cab";
    std::string compression = "mszip"; // none | mszip | lzx
    int maxCabinetSize = 0;            // MB of (uncompressed) file data per cabinet; 0 = default for the layout
    int maxCabinetFiles = 65535;
    std::string where = "media";
    /// cabinet keys given although layout is "uncompressed" (they do nothing then)
    std::vector<std::string> unusedKeys;
};

struct Directory {
    std::string id;
    std::string parent;  // id of another directory or a standard folder
    std::string name;    // long name; "." means "same as parent"
    std::string shortName; // optional explicit 8.3 name
    std::string where;
};

/// Condition table row: the feature's install level becomes `level` when `condition` is true
/// (evaluated by CostFinalize). Level 0 disables the feature.
struct FeatureCondition {
    int level = 0;
    std::string condition;
    std::string where;
};

struct Feature {
    std::string id;
    std::string parent;
    std::string title;
    std::string description;
    int level = 1;
    std::string display = "collapse";  // expand | collapse | hidden
    bool allowAbsent = true;
    bool allowAdvertise = false;
    std::string configurableDirectory;
    std::vector<FeatureCondition> conditions;
    std::string where;
};

struct File {
    std::string id;          // empty = derived
    std::string source;      // absolute path on the build machine
    std::string name;        // long target file name; defaults to the source file name
    std::string shortName;   // optional explicit 8.3 name
    bool keyPath = false;
    bool vital = true;
    bool readOnly = false;
    bool hidden = false;
    bool system = false;
    std::string permissions;  // SDDL (MsiLockPermissionsEx); empty = inherited from the folder
    bool font = false;        // Font table: register the file as a font (FontsFolder only)
    std::string fontTitle;    // FontTitle: only for fonts that are not TrueType/OpenType
    std::string where;
};

enum class RegistryRoot { HKCR = 0, HKCU = 1, HKLM = 2, HKU = 3, HKMU = -1 };

struct RegistryValue {
    std::string id;
    RegistryRoot root = RegistryRoot::HKMU;
    std::string key;
    std::optional<std::string> name;  // nullopt = (Default) value
    /// string | expandString | multiString | integer | binary | createKey | createAndRemoveKey | removeKeyOnUninstall
    std::string type = "string";
    std::string value;                // raw text; integers as decimal text, binary as hex
    std::vector<std::string> multi;   // for multiString
    bool keyPath = false;
    std::string permissions;          // SDDL for the key (MsiLockPermissionsEx)
    std::string where;
};

/// RemoveRegistry row: a registry value (or a whole key) removed when the component is installed.
struct RemoveRegistryEntry {
    std::string id;
    RegistryRoot root = RegistryRoot::HKMU;
    std::string key;
    std::optional<std::string> name;  // nullopt = the whole key with its values and subkeys; "" = (Default)
    std::string where;
};

struct Shortcut {
    std::string id;
    std::string directory;
    std::string name;
    std::string shortName;
    std::string target;      // formatted string, e.g. "[INSTALLFOLDER]app.exe"
    std::string targetFile;  // alternatively: id of a File in this package
    std::string arguments;
    std::string description;
    std::string icon;        // Icon id
    int iconIndex = 0;
    std::string workingDirectory;
    std::string show = "normal";  // normal | maximized | minimized
    std::string where;
};

struct RemoveFile {
    std::string id;
    std::string directory;
    std::string name;        // empty = the folder itself
    std::string on = "uninstall"; // install | uninstall | both
    std::string where;
};

struct EnvironmentVariable {
    std::string id;
    std::string name;
    std::string value;
    std::string part = "all";  // all | first (prepend) | last (append)
    bool system = true;
    bool removeOnUninstall = true;
    std::string where;
};

/// ServiceInstall + ServiceControl rows. The service executable is the component's key path file.
struct Service {
    std::string id;
    std::string name;          // service name (ServiceInstall.Name)
    std::string displayName;   // defaults to name
    std::string description;
    std::string type = "ownProcess";      // ownProcess | shareProcess
    std::string start = "auto";           // auto | demand | disabled | delayedAuto
    std::string errorControl = "normal";  // ignore | normal | critical
    bool vital = false;                   // msidbServiceInstallErrorControlVital: fail the install if it cannot be installed
    bool interactive = false;
    std::string account;                  // StartName; empty = LocalSystem
    std::string password;
    std::string arguments;
    std::vector<std::string> dependencies;
    // ServiceControl events: none | install | uninstall | both
    std::optional<std::string> startOn;   // default: "install" for auto start, else "none"
    std::string stopOn = "both";
    std::string removeOn = "uninstall";
    bool wait = true;
    std::string permissions;   // SDDL for the service object (MsiLockPermissionsEx)
    std::string where;
};

/// CreateFolder row, optionally with permissions for the folder.
struct CreateFolderEntry {
    std::string directory;
    std::string permissions;   // SDDL (MsiLockPermissionsEx)
    std::string where;
};

/// IniFile row: one key=value line in an .ini file.
struct IniEntry {
    std::string id;
    std::string file;       // .ini file name
    std::string directory;  // directory id
    std::string section;
    std::string key;
    std::string value;
    std::string action = "set";  // set (add or replace) | create (only if missing) | addTag (append to a comma-separated list)
    std::string where;
};

/// Verb row: a shell verb on a file type.
struct Verb {
    std::string verb;      // e.g. "open"
    std::string command;   // menu text, e.g. "&Open"
    std::string argument;  // e.g. "\"%1\""
    std::string where;
};

/// Extension (+ ProgId, Verb, MIME) rows: a file association served by the component's key path file.
struct FileExtension {
    std::string extension;   // without the dot
    std::string progId;      // optional ProgId
    std::string description; // ProgId.Description
    std::string icon;        // Icon id
    int iconIndex = 0;
    std::string contentType; // MIME type
    std::vector<Verb> verbs;
    std::string where;
};

/// DuplicateFile row: a second copy of a file of this package, removed again on uninstall.
struct DuplicateFileEntry {
    std::string id;
    std::string file;        // File id of the original
    std::string directory;   // destination directory id; empty = the component's directory
    std::string name;        // destination long name; empty = the original's name
    std::string shortName;
    std::string where;
};

/// MoveFile row: copies or moves files that are already on the machine (not undone on uninstall).
struct MoveFileEntry {
    std::string id;
    std::string sourceFolder;  // directory id or property holding the source folder
    std::string sourceName;    // file name or wildcard; empty = sourceFolder is the full path of the file
    std::string destFolder;    // directory id or property
    std::string destName;      // empty = same name
    bool move = false;
    std::string where;
};

/// TypeLib row: a type library in the component's key path file (.tlb, or a .dll/.exe with it).
struct TypeLib {
    std::string libId;        // normalised GUID
    int major = 1, minor = 0;
    int language = 0;         // LCID; 0 = neutral
    std::string description;
    std::string helpDirectory;
    std::string where;
};

/// Class (+ ProgId) rows: a COM class served by the component's key path file.
struct ComClass {
    std::string clsid;       // normalised GUID
    std::string context = "inprocServer32";  // inprocServer32 | localServer32
    std::string description;
    std::string progId;
    std::string versionIndependentProgId;
    std::string threadingModel;  // apartment | free | both | neutral (in-process only)
    std::string argument;        // LocalServer32 command-line argument
    std::string icon;
    int iconIndex = 0;
    std::string where;
};

struct Component {
    std::string id;
    std::string directory;
    std::vector<std::string> features;
    std::optional<std::string> guid;  // explicit GUID; "" = unmanaged (no ComponentId)
    std::string condition;
    bool permanent = false;
    bool neverOverwrite = false;
    bool sharedDllRefCount = false;
    bool transitive = false;
    std::optional<bool> win64;        // default derived from platform and directory
    std::vector<File> files;
    std::vector<RegistryValue> registry;
    std::vector<RemoveRegistryEntry> removeRegistry;
    std::vector<Shortcut> shortcuts;
    std::vector<RemoveFile> removeFiles;
    std::vector<CreateFolderEntry> createFolders;
    std::vector<EnvironmentVariable> environment;
    std::vector<Service> services;
    std::vector<IniEntry> iniFiles;
    std::vector<FileExtension> extensions;
    std::vector<ComClass> classes;
    std::vector<TypeLib> typeLibs;
    std::vector<DuplicateFileEntry> duplicateFiles;
    std::vector<MoveFileEntry> moveFiles;
    std::string where;
};

/// AppSearch: sets a public property from the target machine before costing.
struct Search {
    std::string property;
    std::string kind;          // registry | directory | file
    // registry: RegLocator
    std::string root = "HKLM"; // HKCR | HKCU | HKLM | HKU
    std::string key;
    std::optional<std::string> name;  // nullopt = (Default) value
    std::string as = "raw";    // raw (the value) | directory (the value is a folder that must exist)
    std::optional<bool> win64;
    // directory / file: DrLocator (+ Signature for files)
    std::string path;          // formatted path to search in, e.g. "[ProgramFiles64Folder]Vendor"
    int depth = 0;
    std::string fileName;
    std::string minVersion, maxVersion;
    std::string where;
};

struct SequenceRef {
    std::string table = "InstallExecuteSequence";
    std::string after;
    std::string before;
    std::optional<int> sequence;
    std::string condition;
};

/// A custom action implemented in JavaScript and run by the Kompou CA host DLL.
struct ScriptCustomAction {
    std::string id;
    std::string scriptPath;       // source file (absolute)
    std::string bundledCode;      // filled by the front end (esbuild output)
    std::string execute = "immediate"; // immediate | deferred | rollback | commit
    bool impersonate = true;      // false => runs as LocalSystem (deferred only)
    bool ignoreResult = false;
    std::string data;             // formatted text passed as CustomActionData (deferred)
    bool hideData = false;        // keep the formatted data out of the install log (msidbCustomActionTypeHideTarget)
    std::vector<SequenceRef> sequences;
    std::string where;
};

/// A declaration carried out by the native code of the Kompou CA host (cahost/Native.cpp):
/// a firewall rule, a configuration file edit or a scheduled task of a component, or a program to
/// close before the files change. The settings travel as JSON, embedded in the host DLL.
struct NativeEntry {
    std::string kind;        // firewall | configEdit | scheduledTask | closeApplication
    std::string id;          // unique; names the custom actions
    std::string component;   // "" for closeApplication
    std::string spec;        // JSON object with the normalised settings
    std::vector<std::string> formatted;  // the settings resolved at install time (MsiFormatRecord), in order
    std::vector<std::pair<std::string, std::string>> fields;  // their templates (setting -> text), same order
    std::string where;
};

/// A cell of a raw table row. Strings, integers, null, or a file to stream into a binary column.
struct RawFileRef { std::string path; };
using RawCell = std::variant<std::monostate, long long, std::string, RawFileRef>;

struct RawColumnDecl {
    std::string name;
    std::string type;        // "s72", "S255", "l0", "i2", "I4", "v0" (IDT notation)
    bool primaryKey = false;
    bool localizable = false;
};

struct RawTable {
    std::string name;
    std::vector<RawColumnDecl> columns;  // only for non-standard (custom) tables
    std::vector<std::vector<std::pair<std::string, RawCell>>> rows;
    std::string where;
};

struct LaunchCondition {
    std::string condition;
    std::string message;
    std::string where;
};

struct SequenceEntry {
    std::string action;
    SequenceRef ref;
    std::string where;
};

/// MSI-only knobs that do not have a portable meaning.
struct MsiExtras {
    std::vector<std::pair<std::string, std::string>> properties;
    std::vector<std::string> secureProperties;
    std::vector<std::string> hiddenProperties;    // MsiHiddenProperties: values kept out of the install log
    std::vector<RawTable> tables;                 // escape hatch: table(name).add(row)
    std::vector<SequenceEntry> sequenceEntries;   // extra actions to schedule (e.g. raw CAs)
    std::vector<std::pair<std::string, std::string>> icons;    // id -> source path
    std::vector<std::pair<std::string, std::string>> binaries; // id -> source path
};

/// Installer dialogs (Dialog/Control/... tables). Empty `dialogs` = no UI tables (basic UI only).
/// A control of a page added with ui.pages. Laid out top to bottom.
struct UiPageControl {
    std::string type;      // text | edit | checkBox | radioButtons | comboBox
    std::string text;      // text, checkBox
    std::string label;     // edit, comboBox: text above the control
    std::string property;  // edit, checkBox, radioButtons, comboBox
    std::string value;     // default value of the property ("" = none)
    bool password = false; // edit
    int maxLength = 0;     // edit (0 = no limit)
    int lines = 0;         // text: height in lines (0 = estimated from the text)
    std::vector<std::pair<std::string, std::string>> choices;  // radioButtons, comboBox: value -> text
    std::string where;
};

/// A wizard page added with ui.pages.
struct UiPage {
    std::string id;           // Dialog id
    std::string after;        // page of the set it follows ("" = the last page before the ready page)
    std::string title, description;
    std::string nextCondition;  // Next is enabled only while this is true
    std::vector<UiPageControl> controls;
    std::string where;
};

struct Ui {
    std::string dialogs;           // simple | folder | features | setupType | scope
    std::vector<UiPage> pages;     // own pages inserted into the wizard
    std::string license;           // .rtf, or plain text converted to RTF
    std::string installDirectory;  // directory id the user can change (installDir, advanced)
    std::string bannerBitmap;      // 493x58 .bmp (default: generated)
    std::string dialogBitmap;      // 493x312 .bmp (default: generated)
    std::string fontFace;          // default: the strings file, else Tahoma (MS UI Gothic for ja)
    int fontSize = 0;              // 0 = default
    std::string launchFile;        // File id started from the finish page (checkbox)
    std::string launchText;
    std::string launchArguments;
    bool launchChecked = true;
    std::string exitText;          // extra text on the finish page
    std::vector<std::pair<std::string, std::string>> strings;  // string id -> text overrides
    std::string where = "definition.ui";

    // From the culture of the build (ir::applyCulture).
    std::string builtinTexts = "en";  // built-in dialog texts: en | ja | "" (none: the strings file gives them)
    std::map<std::string, std::string> cultureUi, cultureUiText;  // "ui" / "uiText" of the strings file
    std::string cultureFontFace;
    int cultureFontSize = 0;
    std::string stringsFile;          // for messages ("" = none)
};

/// What `kompou build --signing` signs (the definition's `signing`). How it signs (the tool, the key,
/// the timestamp servers) is signing.json, which belongs to the build environment (src/sign).
struct Signing {
    std::string description;               // the name UAC shows for the package; default: product.name
    std::string url;                       // the product URL in the signatures
    std::vector<std::string> include;      // globs of source paths (relative to installer.ts) signed whatever their kind
    std::vector<std::string> exclude;      // globs never signed (wins over include)
    std::string alreadySigned = "skip";    // skip | replace | append
    bool verifyExternalCabinets = true;    // external cabinets: MsiDigitalSignature rows, checked by Windows Installer
    std::string where = "definition.signing";
};

/// The uninstaller that the build writes next to the package, or into the disk image: `macos.pkg.uninstaller` (false, or its settings).
struct MacUninstaller {
    bool enabled = true;
    bool given = false;  // the definition has the key
    std::string script;  // run before the files are deleted (absolute path)
    std::string where = "macos.pkg.uninstaller";
};

/// A feature that only earlier releases had: an entry of `macos.pkg.previousFeatures`.
struct MacPreviousFeature {
    std::string id;
    std::vector<std::string> features;  // what it is in this release (renamed, split, merged); empty: removed
    std::string where;
};

/// macOS installer package (`--target pkg`, and the package inside a `--target dmg` disk image): the
/// `macos.pkg` section. Its keys map 1:1 to PackageInfo (one component package per feature) and to the
/// Distribution file of the product archive. The installation domains come from `product.scope`.
struct MacPkg {
    std::string identifier;  // reverse-DNS prefix of the package identifiers, e.g. "com.example.synth"
    std::string version;     // default: product.version
    std::vector<std::string> hostArchitectures;  // arm64 | x86_64 (empty: both)
    std::string minimumSystemVersion;            // e.g. "13.0" ("" = no check)
    /// The languages of the installer ("en-US", "ja-JP"), the culture of the build first; empty: the culture of the build alone.
    std::vector<std::string> cultures;
    // Pages of the installer (absolute paths of .txt, .rtf or .html files or .rtfd folders; license default: ui.license).
    std::string welcome, readme, license, conclusion;
    // The picture behind the pages, the one in the dark appearance ("" = none there), and how both are placed.
    std::string background, backgroundDark;
    std::string backgroundAlignment = "bottomleft", backgroundScaling = "proportional";
    // Scripts run before and after the files are installed (absolute paths).
    std::string preinstall, postinstall;
    /// macOS folder id -> absolute path, replacing the folder's standard location.
    std::vector<std::pair<std::string, std::string>> installLocations;
    std::vector<MacPreviousFeature> previousFeatures;
    /// Feature id, also one of previousFeatures -> the identifier of its package, instead of "<identifier>.<id in lowercase>".
    std::vector<std::pair<std::string, std::string>> packageIdentifiers;
    MacUninstaller uninstaller;
    std::string where = "macos.pkg";
};

/// macOS disk image (`--target dmg`): the `macos.dmg` section (the volume and its Finder window).
struct MacDmg {
    std::string volumeName;  // default: product.name
    std::string background;  // picture of the Finder window (absolute path)
    int windowWidth = 0, windowHeight = 0;  // points; 0 = default
    int iconSize = 0;                        // points; 0 = default
    std::string where = "macos.dmg";
};

/// What only the macOS targets read (`macos`). The Windows Installer back end ignores it.
struct MacosExtras {
    MacPkg pkg;
    MacDmg dmg;
};

/// What only a .deb has: the `linux.deb` section, the relations to other packages as dpkg writes them.
struct LinuxDeb {
    std::vector<std::string> depends, recommends, conflicts, replaces;  // "libgtk-3-0t64 (>= 3.24) | libgtk-3-0"
    std::string section;                                                // "sound"
    std::string where = "linux.deb";
};

/// What only an .rpm has: the `linux.rpm` section, the relations to other packages as rpm writes them.
struct LinuxRpm {
    std::string license;  // an SPDX expression
    std::vector<std::string> requires_, recommends, conflicts, obsoletes;  // "gtk3 >= 3.24", "(a or b)"; `requires` is a word of C++20
    std::string where = "linux.rpm";
};

/// What only the Linux targets read (`linux`): the package that `--target deb` or `--target rpm` writes.
struct LinuxExtras {
    std::string packageName;  // "example-synth"
    std::string version;      // default: product.version
    int64_t epoch = 0;        // 0: none
    std::string revision;     // default: none in a .deb, "1" in an .rpm (its release)
    std::string maintainer;   // "Name <address>"
    std::string summary;      // one line; default: product.description, else product.name
    std::string description;  // more lines
    std::string homepage;
    /// The path of a symbolic link -> the path of what it leads to, both absolute.
    std::vector<std::pair<std::string, std::string>> links;
    std::vector<std::string> configFiles;  // installed paths, besides the files below /etc
    std::vector<std::pair<std::string, std::string>> modes;  // the installed path of a file or folder -> its permissions, "0600"
    // Shell scripts (absolute paths on the build machine). The last two run only when the product is removed, not in an upgrade.
    std::string preinstall, postinstall, preremove, postremove;
    LinuxDeb deb;
    LinuxRpm rpm;
    std::string where = "linux";
};

struct Package {
    std::string baseDir;  // directory containing installer.ts; relative paths resolve here
    Product product;
    Arp arp;
    MajorUpgrade majorUpgrade;
    Media media;
    std::vector<Directory> directories;
    std::vector<Feature> features;
    std::vector<Component> components;
    std::vector<LaunchCondition> launchConditions;
    std::vector<ScriptCustomAction> customActions;
    std::vector<NativeEntry> native;
    std::vector<Search> searches;
    Ui ui;
    Signing signing;
    MsiExtras msi;
    MacosExtras macos;
    LinuxExtras linuxExtras;  // not `linux`, which GCC defines as a macro in its GNU modes
};

} // namespace kompou::ir
