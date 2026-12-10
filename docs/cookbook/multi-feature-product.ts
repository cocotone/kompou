// Recipe: a product with several features that the user picks in a feature tree.
//
// - Core is always installed; Documentation and Samples are parts of it the user can leave out.
//   Samples is not installed by default (level 2 > INSTALLLEVEL 1).
// - Plug-ins is a group with two plug-ins; the Server plug-in is offered only on Windows Server.
// - Tools has its own folder, which the user can change in the tree (configurableDirectory).
// - Two features share one component (a common settings file): it stays until both are removed.
// - Unattended installs pick features with ADDLOCAL and REMOVE (docs/cookbook.md).
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "Cookbook Multi-Feature",
    manufacturer: "Kompou cookbook",
    version: "1.0.0",
    upgradeCode: "{5D8C2A64-1F7B-4E39-9C05-B3A6E1D47F82}",
  },
  majorUpgrade: {
    downgradeErrorMessage: "A newer version of [ProductName] is already installed.",
    // An upgrade installs the features that the old version had, and leaves out those it did not.
    migrateFeatures: true,
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Cookbook Multi-Feature" },
    DOCSFOLDER: { parent: "INSTALLFOLDER", name: "Documentation" },
    SAMPLESFOLDER: { parent: "INSTALLFOLDER", name: "Samples" },
    PLUGINSFOLDER: { parent: "INSTALLFOLDER", name: "Plug-ins" },
    TOOLSFOLDER: { parent: "INSTALLFOLDER", name: "Tools" },
  },
  features: {
    Core: { title: "Cookbook Multi-Feature", description: "The program. Always installed.", allowAbsent: false, display: "expand" },
    Docs: { parent: "Core", title: "Documentation", description: "The user guide." },
    Samples: { parent: "Core", title: "Samples", description: "Example files. Not installed by default.", level: 2 },
    Plugins: { title: "Plug-ins", description: "Extensions of the program.", display: "expand" },
    ClientPlugin: { parent: "Plugins", title: "Client plug-in", description: "For workstations." },
    // MsiNTProductType: 1 = workstation, 2 = domain controller, 3 = server. Level 0 hides the
    // feature; only on the first install (a feature with level 0 is not removed on uninstall).
    ServerPlugin: {
      parent: "Plugins",
      title: "Server plug-in",
      description: "For Windows Server.",
      conditions: [{ level: 0, condition: "NOT Installed AND MsiNTProductType = 1" }],
    },
    Tools: { title: "Tools", description: "Command-line tools, in a folder you can change.", configurableDirectory: "TOOLSFOLDER" },
  },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Core", file: "../samples/payload/app.txt" },
    Guide: { directory: "DOCSFOLDER", feature: "Docs", file: "../samples/payload/readme.txt" },
    SampleFiles: {
      directory: "SAMPLESFOLDER",
      feature: "Samples",
      files: [{ source: "../samples/payload/tree/a.txt", keyPath: true }, "../samples/payload/tree/sub/b.txt"],
    },
    ClientPlugin: {
      directory: "PLUGINSFOLDER",
      feature: "ClientPlugin",
      file: { source: "../samples/payload/app.txt", name: "client-plugin.txt" },
    },
    ServerPlugin: {
      directory: "PLUGINSFOLDER",
      feature: "ServerPlugin",
      file: { source: "../samples/payload/app.txt", name: "server-plugin.txt" },
    },
    // Installed with either plug-in, removed with the last one.
    PluginSettings: {
      directory: "PLUGINSFOLDER",
      feature: ["ClientPlugin", "ServerPlugin"],
      file: { source: "../samples/payload/settings.ini", name: "plugins.ini" },
    },
    Tool: { directory: "TOOLSFOLDER", feature: "Tools", file: { source: "../samples/payload/app.txt", name: "tool.txt" } },
  },
  ui: { dialogs: "features", license: "../samples/payload/license.txt" },
});
