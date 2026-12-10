import { defineProduct, importDirectory } from "kompou";

// One package that installs into three folders:
//
//   C:\Program Files\Kompou Multi-Folder Example\        the program
//   C:\Program Files\Common Files\Kompou examples\Shared\ a library (DLL) that other products may use too
//   C:\ProgramData\Kompou Multi-Folder Example\assets\    data files, imported with their sub-folders
//
// and records the three folders in HKLM so that the program can find them.
//
//   kompou build examples/multi-folder/installer.ts --validate
//   msiexec /i examples\multi-folder\installer.msi        (asks for administrator rights)

const REG_KEY = "Software\\Kompou examples\\MultiFolder";

// One component per file below payload/assets; each sub-folder becomes a directory under ASSETSFOLDER.
const assets = importDirectory("payload/assets", { directory: "ASSETSFOLDER", feature: "Main", prefix: "Assets" });

export default defineProduct({
  product: {
    name: "Kompou Multi-Folder Example",
    manufacturer: "Kompou examples",
    version: "1.0.0",
    upgradeCode: "{C3A8E1F4-5B27-4D90-A6E2-8F14B7D0C952}",
    // Common Files and ProgramData are shared by all users: per-machine (the default).
    scope: "perMachine",
  },
  directories: {
    // Program Files: the program.
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Kompou Multi-Folder Example" },
    // Common Files: <manufacturer>\<library>, the usual place for files shared between products.
    VendorCommonFolder: { parent: "CommonFiles64Folder", name: "Kompou examples" },
    SHAREDFOLDER: { parent: "VendorCommonFolder", name: "Shared" },
    // ProgramData (CommonAppDataFolder): data for all users of the machine.
    DATAFOLDER: { parent: "CommonAppDataFolder", name: "Kompou Multi-Folder Example" },
    ASSETSFOLDER: { parent: "DATAFOLDER", name: "assets" },
    ...assets.directories,
  },
  features: {
    Main: { title: "Kompou Multi-Folder Example" },
  },
  components: {
    // The program. It reads the folders from the registry (see Paths) and lists what is installed.
    App: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "payload/app.cmd", id: "AppCmd" } },

    // The library in Common Files, shared with other products. Every product that installs it uses
    // this same component: the same GUID (generated once with `kompou guid` for the library; a
    // derived GUID would differ per product), folder, file name and key path. Windows Installer then
    // removes the file only with the last of those products. sharedDllRefCount also counts it in
    // HKLM\...\SharedDLLs. See "Shared components" in docs/definition.md.
    // (The payload is a placeholder text file; a real product ships its DLL here.)
    SharedLib: {
      directory: "SHAREDFOLDER",
      feature: "Main",
      file: { source: "payload/shared/kompou-example-shared.dll", id: "SharedDll" },
      guid: "{6C2DC2EB-BABD-4B3E-93A1-592C3F15FD96}",
      sharedDllRefCount: true,
    },

    // Where everything went, for the program (and for support staff).
    Paths: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      registry: [
        { root: "HKLM", key: REG_KEY, name: "InstallDir", value: "[INSTALLFOLDER]", keyPath: true },
        { root: "HKLM", key: REG_KEY, name: "SharedDir", value: "[SHAREDFOLDER]" },
        { root: "HKLM", key: REG_KEY, name: "DataDir", value: "[DATAFOLDER]" },
      ],
    },

    // The asset files. Files the program creates later in ProgramData are not part of the package
    // and stay after uninstall; list them in `removeFiles` (on: "uninstall") to remove them too.
    // Users can read these files but not change them (ProgramData's default permissions).
    ...assets.components,
  },
});
