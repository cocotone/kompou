// Recipe: a per-user product that installs without administrator rights.
//
// - Files go to %LOCALAPPDATA%\Programs\<name> (ProgramFiles64Folder is redirected for per-user
//   packages), settings to HKCU.
// - A Start menu shortcut, an entry in Add/Remove Programs for this user, major upgrades.
// - Nothing is written to HKLM, Program Files or the Windows folder (those need elevation).
//
// For a package the user can install either for themselves or for everyone, use
// scope: "perUserOrMachine" with ui: { dialogs: "scope" } (docs/definition.md, "product").
import { defineProduct, shortcutComponent } from "kompou";

export default defineProduct({
  product: {
    name: "Cookbook Per-User",
    manufacturer: "Kompou cookbook",
    version: "1.0.0",
    upgradeCode: "{C3A1E5B7-6F2D-4E8A-9B14-0D7C2F5E8A31}",
    scope: "perUser",
  },
  majorUpgrade: { downgradeErrorMessage: "A newer version of [ProductName] is already installed." },
  arp: { helpLink: "https://example.com/support" },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Cookbook Per-User" },
    MenuFolder: { parent: "ProgramMenuFolder", name: "Cookbook Per-User" },
  },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "../samples/payload/app.txt", id: "AppTxt" } },

    // Per-user settings. HKMU is HKCU in a per-user install (and HKLM in a per-machine one).
    Settings: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      registry: [
        { root: "HKMU", key: "Software\\Kompou cookbook\\Per-User", name: "InstallFolder", value: "[INSTALLFOLDER]", keyPath: true },
        { root: "HKMU", key: "Software\\Kompou cookbook\\Per-User", name: "Theme", value: "light" },
      ],
    },

    // Shortcuts in a per-user folder need a HKCU key path and remove their folder on uninstall
    // (ICE38, ICE43, ICE64); shortcutComponent adds both.
    Menu: shortcutComponent({
      directory: "MenuFolder",
      feature: "Main",
      registryKey: "Software\\Kompou cookbook\\Per-User",
      shortcuts: [{ name: "Cookbook Per-User", target: { file: "AppTxt" } }],
    }),
  },
});
