// Per-user install (no elevation) into %LOCALAPPDATA%\Programs with a Start menu shortcut.
import { defineProduct, shortcutComponent } from "kompou";

export default defineProduct({
  product: {
    name: "Sample Per-User",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{016D616E-A0BF-41F8-AE72-7E9A8FB93434}",
    scope: "perUser", // ALLUSERS=2 + MSIINSTALLPERUSER=1
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Per-User" },
    MenuFolder: { parent: "ProgramMenuFolder", name: "Sample Per-User" },
  },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "payload/app.txt", id: "AppTxt" } },
    // Shortcuts in a per-user folder need a HKCU registry key path (ICE38/ICE43);
    // shortcutComponent adds it and removes the folder on uninstall (ICE64).
    Menu: shortcutComponent({
      directory: "MenuFolder",
      feature: "Main",
      registryKey: "Software\\Kompou samples\\PerUser",
      shortcuts: [{ name: "Sample App", target: { file: "AppTxt" } }],
    }),
  },
});
