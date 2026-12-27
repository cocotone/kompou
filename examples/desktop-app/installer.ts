import { defineProduct, importDirectory, shortcutComponent, target } from "kompou";

// A desktop application for Windows and macOS from one definition: Program Files and a Start menu shortcut, or an
// .app in /Applications.
//
//   kompou build examples/desktop-app/installer.ts --validate      a .msi (--validate works on Windows only)
//   kompou build examples/desktop-app/installer.ts --target pkg    a .pkg and its uninstaller
//   kompou build examples/desktop-app/installer.ts --target dmg    a disk image with both
//
// Installed:
//   Windows   C:\Program Files\Kompou Desktop Example\app.cmd, and Kompou Desktop Example in the Start menu
//   macOS     /Applications/Kompou Desktop Example.app
//
// The programs of payload/ are small scripts: put your own .exe and .app there. An .app that others download must be
// signed and notarized (--signing, docs/signing.md). docs/cookbook/desktop-app.ts shows more of what a .msi can do for
// an application: a desktop shortcut, a file type, an icon, installer dialogs.

const mac = target() === "pkg" || target() === "dmg";
const NAME = "Kompou Desktop Example";

// An .app is a folder: installed as it is, one component per file.
const app = importDirectory(`payload/macos/${NAME}.app`, { directory: "INSTALLFOLDER", feature: "Main", prefix: "App" });

export default defineProduct({
  product: {
    name: NAME,
    manufacturer: "Kompou examples",
    // Raise it for every release: both installers replace an older version and refuse to go back to one.
    version: "1.0.0",
    upgradeCode: "{0A2F4D6F-15BC-457C-9F39-B7E4D14D3C29}",
    // Program Files and /Applications are shared by all users.
    scope: "perMachine",
  },
  majorUpgrade: { downgradeErrorMessage: "A newer version of [ProductName] is already installed." },
  directories: {
    INSTALLFOLDER: mac
      ? { parent: "MacApplicationsFolder", name: `${NAME}.app` }
      : { parent: "ProgramFiles64Folder", name: NAME },
    ...(mac ? app.directories : {}),
  },
  features: {
    Main: { title: NAME },
  },
  components: mac
    ? app.components
    : {
        App: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "payload/windows/app.cmd", id: "AppCmd" } },
        // On macOS the .app itself is what the user opens; on Windows the program needs a shortcut.
        StartMenu: shortcutComponent({
          directory: "ProgramMenuFolder",
          feature: "Main",
          registryKey: "Software\\Kompou examples\\Desktop",
          shortcuts: [
            { name: NAME, description: "Starts the example program", target: { file: "AppCmd" }, workingDirectory: "INSTALLFOLDER" },
          ],
        }),
      },
  // Read by the macOS targets only.
  macos: {
    pkg: { identifier: "com.example.kompou.desktop", minimumSystemVersion: "13.0" },
  },
});
