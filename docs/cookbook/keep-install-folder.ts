// Recipe: an upgrade installs into the folder the user chose for the previous version.
//
// The install folder is written to the registry, and AppSearch reads it back into INSTALLFOLDER
// on the next install (the search's property is the directory id). On a first install nothing is
// found and the default folder is used. The user picks the folder in the "folder" dialogs.
//
// AppSearch runs after the command line is read, so on an upgrade INSTALLFOLDER=... on the
// command line is replaced by the remembered folder. Moving an installed product to another
// folder means uninstalling it first.
import { defineProduct } from "kompou";

const KEY = "Software\\Kompou cookbook\\Keep Folder";

export default defineProduct({
  product: {
    name: "Cookbook Keep Folder",
    manufacturer: "Kompou cookbook",
    version: "1.0.0",
    upgradeCode: "{9D4C2A71-8E3B-4F06-B5A9-1C6E7D0F3B58}",
  },
  majorUpgrade: { downgradeErrorMessage: "A newer version of [ProductName] is already installed." },
  searches: {
    INSTALLFOLDER: { registry: { root: "HKLM", key: KEY, name: "InstallFolder", as: "directory" } },
  },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Cookbook Keep Folder" } },
  features: { Main: { configurableDirectory: "INSTALLFOLDER" } },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "../samples/payload/app.txt" },
    // Removed on uninstall like any other value, so a later first install starts from the default.
    Remember: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      registry: [{ root: "HKLM", key: KEY, name: "InstallFolder", value: "[INSTALLFOLDER]", keyPath: true }],
    },
  },
  ui: { dialogs: "folder" },
});
