import { defineProduct, importDirectory, shortcutComponent, target, type ComponentSpec, type DirectorySpec } from "kompou";

// A desktop application for Windows, macOS and Linux from one definition: Program Files and a Start menu shortcut, an
// .app in /Applications, or /opt with an entry in the menu and a command.
//
//   kompou build examples/desktop-app/installer.ts --validate      a .msi (--validate works on Windows only)
//   kompou build examples/desktop-app/installer.ts --target pkg    a .pkg and its uninstaller
//   kompou build examples/desktop-app/installer.ts --target dmg    a disk image with both
//   kompou build examples/desktop-app/installer.ts --target deb    a .deb for Debian and Ubuntu (experimental)
//   kompou build examples/desktop-app/installer.ts --target rpm    an .rpm for Fedora, RHEL and openSUSE (experimental)
// The last two need a kompou with the Linux targets (docs/linux.md).
//
// Installed:
//   Windows   C:\Program Files\Kompou Desktop Example\app.cmd, and Kompou Desktop Example in the Start menu
//   macOS     /Applications/Kompou Desktop Example.app
//   Linux     /opt/kompou-desktop-example/kompou-desktop-example, Kompou Desktop Example in the menu, and the command
//             kompou-desktop-example
//
// The programs of payload/ are small scripts: put your own .exe, .app and Linux program there. An .app that others
// download must be signed and notarized (--signing, docs/signing.md). A Linux program needs libraries of the system:
// docs/linux.md#dependencies. docs/cookbook/desktop-app.ts shows more of what a .msi can do for an application: a desktop
// shortcut, a file type, an icon, installer dialogs.

const mac = target() === "pkg" || target() === "dmg";
const linux = target() === "deb" || target() === "rpm";
const NAME = "Kompou Desktop Example";
// The name that apt and dnf know the product by; the folder in /opt, the command and the icon have it too.
const PACKAGE = "kompou-desktop-example";

// The folders and the components differ per system. Typed as maps, each system's object stands on its own (an object
// literal of defineProduct must have the same keys on both branches of a ?:).
let directories: { [id: string]: DirectorySpec<string> };
let components: { [id: string]: ComponentSpec<string, "Main"> };
if (mac) {
  // An .app is a folder: installed as it is, one component per file.
  const app = importDirectory(`payload/macos/${NAME}.app`, { directory: "INSTALLFOLDER", feature: "Main", prefix: "App" });
  directories = { INSTALLFOLDER: { parent: "MacApplicationsFolder", name: `${NAME}.app` }, ...app.directories };
  components = app.components;
} else if (linux) {
  directories = {
    INSTALLFOLDER: { parent: "LinuxOptFolder", name: PACKAGE },
    // /usr/share/icons/hicolor/scalable/apps: icons that are drawn in any size. A .png goes into e.g. 256x256/apps.
    SCALABLE: { parent: "LinuxIconsFolder", name: "scalable" },
    ICONS: { parent: "SCALABLE", name: "apps" },
  };
  components = {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: `payload/linux/${PACKAGE}` },
    // The entry in the menu, and its icon.
    Menu: { directory: "LinuxApplicationsFolder", feature: "Main", file: `payload/linux/${PACKAGE}.desktop` },
    Icon: { directory: "ICONS", feature: "Main", file: `payload/linux/${PACKAGE}.svg` },
  };
} else {
  directories = { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: NAME } };
  components = {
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
  };
}

export default defineProduct({
  product: {
    name: NAME,
    manufacturer: "Kompou examples",
    // Raise it for every release: every installer replaces an older version.
    version: "1.0.0",
    upgradeCode: "{0A2F4D6F-15BC-457C-9F39-B7E4D14D3C29}",
    // Program Files, /Applications and /opt are shared by all users.
    scope: "perMachine",
  },
  majorUpgrade: { downgradeErrorMessage: "A newer version of [ProductName] is already installed." },
  directories,
  features: {
    Main: { title: NAME },
  },
  components,
  // Read by the macOS targets only.
  macos: {
    pkg: { identifier: "com.example.kompou.desktop", minimumSystemVersion: "13.0" },
  },
  // Read by the Linux targets only.
  linux: {
    packageName: PACKAGE,
    maintainer: "Kompou examples <kompou@example.com>",
    summary: "A desktop application from one definition for every system",
    links: { [`/usr/bin/${PACKAGE}`]: `/opt/${PACKAGE}/${PACKAGE}` },
    rpm: { license: "MIT" },
  },
});
