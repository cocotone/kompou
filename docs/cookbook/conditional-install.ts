// Recipe: install parts of a product depending on the target machine.
//
// - A plug-in feature that is installed only when the host application is found (AppSearch +
//   feature condition), into the host's own folder.
// - A component only for Windows Server, and one only for Windows 11.
//
// Choices made on the command line (MODE=server, EXTRAS=1) are in
// docs/samples/11-conditions.ts. `kompou inspect conditional-install.msi --set NAME=value` shows what
// a property selects without installing.
import { defineProduct } from "kompou";

const KEY = "Software\\Kompou cookbook\\Conditional";

export default defineProduct({
  product: {
    name: "Cookbook Conditional",
    manufacturer: "Kompou cookbook",
    version: "1.0.0",
    upgradeCode: "{F2B6D9A4-3C7E-4B15-8A0D-5E9C1B7F2D46}",
  },
  searches: {
    // The host's install folder, from its own registry key. `as: "directory"` sets the property
    // only when the folder exists. A search whose property is a directory id sets that directory.
    HOSTAPPFOLDER: {
      registry: { root: "HKLM", key: "SOFTWARE\\Kompou cookbook\\Host App", name: "InstallDir", as: "directory" },
    },
    // The same folder for the feature condition. HOSTAPPFOLDER itself always has a value once the
    // directories are resolved (the placeholder below), so it cannot tell whether the host exists.
    HOSTAPPFOUND: {
      registry: { root: "HKLM", key: "SOFTWARE\\Kompou cookbook\\Host App", name: "InstallDir", as: "directory" },
    },
    WINDOWS_BUILD: {
      registry: { root: "HKLM", key: "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", name: "CurrentBuildNumber" },
    },
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Cookbook Conditional" },
    // A placeholder path, replaced by the search result when the host is installed.
    HOSTAPPFOLDER: { parent: "ProgramFiles64Folder", name: "Host App" },
    HOSTPLUGINS: { parent: "HOSTAPPFOLDER", name: "plugins" },
  },
  features: {
    Main: { title: "Cookbook Conditional", allowAbsent: false, display: "expand" },
    // Level 0 when the host is missing: not installed and not shown. "NOT Installed" keeps the
    // feature during maintenance and uninstall, even if the host was removed in the meantime.
    Plugin: {
      title: "Host App plug-in",
      parent: "Main",
      conditions: [{ level: 0, condition: "NOT Installed AND NOT HOSTAPPFOUND" }],
    },
  },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "../samples/payload/app.txt" },

    Plugin: { directory: "HOSTPLUGINS", feature: "Plugin", file: "../samples/payload/readme.txt" },

    // MsiNTProductType: 1 = workstation, 2 = domain controller, 3 = server.
    ServerOnly: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      condition: "MsiNTProductType > 1",
      registry: [{ root: "HKLM", key: KEY, name: "ServerTools", type: "integer", value: 1 }],
    },
    // VersionNT and WindowsBuild stop at Windows 8.1 (603, 9600) on later versions, so the build
    // number comes from the registry (WINDOWS_BUILD). Windows 11 starts at build 22000. A REG_SZ
    // value is read as it is; digits compare as a number.
    Windows11Only: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      condition: "WINDOWS_BUILD >= 22000",
      registry: [{ root: "HKLM", key: KEY, name: "Windows11", type: "integer", value: 1 }],
    },
  },
});
