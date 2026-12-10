// Install parts of a product depending on the target machine and the command line: feature
// conditions (Condition table), component conditions and the component attributes transitive,
// neverOverwrite and permanent.
//
//   msiexec /i 11-conditions.msi                              client mode, docs, no extras
//   msiexec /i 11-conditions.msi MODE=server EXTRAS=1 NODOCS=1
//
// `kompou inspect 11-conditions.msi --set MODE=server` shows which components and features each
// setting selects, without installing.
import { defineProduct } from "kompou";

const KEY = "Software\\Kompou samples\\Conditions";

export default defineProduct({
  product: {
    name: "Sample Conditions",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{8A15CC0E-A858-4985-A031-315FA7A6AB78}",
  },
  // MODE has a default; EXTRAS and NODOCS are unset unless given on the command line. Properties
  // given on the command line must be secure to reach the elevated (per-machine) install.
  properties: { MODE: "client" },
  secureProperties: ["MODE", "EXTRAS", "NODOCS"],
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Conditions" },
  },
  features: {
    Main: { title: "Sample Conditions", allowAbsent: false, display: "expand" },
    // Off by default: level 1000 is above INSTALLLEVEL (1). EXTRAS=1 brings it down to 1.
    Extras: { title: "Extras", parent: "Main", level: 1000, conditions: [{ level: 1, condition: "EXTRAS = \"1\"" }] },
    // On by default; NODOCS=1 at the first install disables it (level 0: not installed, not shown).
    // "NOT Installed" keeps the condition false during maintenance and uninstall, so the feature
    // is removed with the product (a feature with level 0 is never removed).
    Docs: { title: "Documentation", parent: "Main", conditions: [{ level: 0, condition: "NOT Installed AND NODOCS" }] },
  },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "payload/app.txt" },

    // Component conditions: exactly one of these two is installed. `transitive` evaluates the
    // condition again on a repair or reinstall, so `msiexec /fa ... MODE=server` (repair with a new
    // mode) swaps them.
    ClientMode: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      condition: "MODE = \"client\"",
      transitive: true,
      registry: [{ root: "HKLM", key: KEY + "\\Client", name: "Enabled", type: "integer", value: 1 }],
    },
    ServerMode: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      condition: "MODE = \"server\"",
      transitive: true,
      registry: [{ root: "HKLM", key: KEY + "\\Server", name: "Enabled", type: "integer", value: 1 }],
    },

    // A file the user edits: never overwritten when it exists (an upgrade keeps the user's
    // settings). It is still removed on uninstall.
    Settings: { directory: "INSTALLFOLDER", feature: "Main", file: "payload/settings.ini", neverOverwrite: true },

    // The version that was installed first: `neverOverwrite` keeps an existing value (a later
    // version does not replace it) and `permanent` keeps it after uninstall.
    FirstInstall: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      permanent: true,
      neverOverwrite: true,
      registry: [{ root: "HKLM", key: KEY + " (kept)", name: "FirstVersion", value: "[ProductVersion]" }],
    },

    Extras: { directory: "INSTALLFOLDER", feature: "Extras", file: { source: "payload/app.txt", name: "extras.txt" } },
    Docs: { directory: "INSTALLFOLDER", feature: "Docs", file: "payload/readme.txt" },
  },
  // The feature tree shows the effect of the feature conditions (try `kompou preview --set NODOCS=1`).
  ui: { dialogs: "features" },
});
