import { defineProduct, shortcutComponent } from "kompou";

// A per-machine package that puts a folder in the Start menu with two shortcuts: one to the
// program and one to its README.
//
//   kompou build examples/start-menu/installer.ts --validate
//   msiexec /i examples\start-menu\installer.msi        (asks for administrator rights)
//
// Installed:
//   C:\Program Files\Kompou Start Menu Example\app.cmd, README.txt
//   Start menu (all users) > Kompou Start Menu Example > Kompou Start Menu Example, README
export default defineProduct({
  product: {
    name: "Kompou Start Menu Example",
    manufacturer: "Kompou examples",
    version: "1.0.0",
    upgradeCode: "{7D1C3B52-9E46-4F0A-8B6D-2A5E91C4F7B3}",
    // Per-machine (the default): ProgramMenuFolder is the Start menu of all users.
    scope: "perMachine",
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Kompou Start Menu Example" },
    // The folder in the Start menu.
    AppMenuFolder: { parent: "ProgramMenuFolder", name: "Kompou Start Menu Example" },
  },
  features: {
    Main: { title: "Kompou Start Menu Example" },
  },
  components: {
    // The program (a real product would point at its .exe) and the README, one component each.
    App: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "payload/app.cmd", id: "AppCmd" } },
    Readme: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "payload/README.txt", id: "ReadmeTxt" } },

    // The Start menu folder and its shortcuts. Windows Installer treats the Start menu as a user
    // profile folder, so the component needs a HKCU registry value as its key path (ICE38/ICE43);
    // shortcutComponent adds that value and removes the folder again on uninstall (ICE64).
    StartMenu: shortcutComponent({
      directory: "AppMenuFolder",
      feature: "Main",
      registryKey: "Software\\Kompou examples\\StartMenu",
      shortcuts: [
        {
          name: "Kompou Start Menu Example",
          description: "Starts the example program",
          target: { file: "AppCmd" },
          workingDirectory: "INSTALLFOLDER",
        },
        {
          name: "README",
          description: "Read me first",
          // A text file opens with the program associated with .txt (Notepad by default).
          target: { file: "ReadmeTxt" },
        },
      ],
    }),
  },
});
