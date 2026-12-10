// Recipe: a desktop application for all users of the computer.
//
// - The program in Program Files, a Start menu shortcut, and a desktop shortcut the user can leave
//   out (the Desktop shortcut feature, or DESKTOP_SHORTCUT=0 on the command line).
// - A document type of its own: .kompounote files open with the program and show its icon.
// - The installer wizard with a license and a folder page, and "Launch" on the last page.
// - An icon and links in Add/Remove Programs; major upgrades that replace an older version.
//
// The program is the test suite's sample-app.exe (tests/fixtures/app):
//   set SAMPLE_BIN_DIR=C:\src\kompou\build\x64\tests\Release
import { defineProduct, env, shortcutComponent } from "kompou";

const bin = env("SAMPLE_BIN_DIR", "bin");

export default defineProduct({
  product: {
    name: "Cookbook Desktop App",
    manufacturer: "Kompou cookbook",
    version: "1.0.0",
    upgradeCode: "{2F6B8D41-7C3A-4E95-B0D2-8A1E4F6C9B37}",
  },
  majorUpgrade: { downgradeErrorMessage: "A newer version of [ProductName] is already installed." },
  // The icon of the program file itself (Icon table entries need the .exe or .ico extension).
  icons: { "app.exe": `${bin}/sample-app.exe` },
  arp: { icon: "app.exe", helpLink: "https://example.com/support", aboutLink: "https://example.com" },
  properties: { DESKTOP_SHORTCUT: "1" },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Cookbook Desktop App" },
    MenuFolder: { parent: "ProgramMenuFolder", name: "Cookbook Desktop App" },
  },
  features: {
    Main: { title: "Cookbook Desktop App", description: "The program.", allowAbsent: false, display: "expand" },
    // DESKTOP_SHORTCUT=0 on the command line leaves it out of the first install (level 0);
    // REMOVE=DesktopShortcut removes it later. The "features" dialogs would show it in the tree.
    DesktopShortcut: {
      parent: "Main",
      title: "Desktop shortcut",
      conditions: [{ level: 0, condition: 'NOT Installed AND DESKTOP_SHORTCUT = "0"' }],
    },
  },
  components: {
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: { source: `${bin}/sample-app.exe`, id: "AppExe", name: "cookbook-desktop-app.exe" },
      // Double-clicking a .kompounote file starts the program with the file's path.
      extensions: [
        {
          extension: "kompounote",
          progId: "KompouCookbook.Note.1",
          description: "Cookbook note",
          icon: "app.exe",
          contentType: "application/x-kompou-cookbook-note",
          verbs: [{ verb: "open", command: "&Open", argument: '"%1"' }],
        },
      ],
    },
    Readme: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "../samples/payload/readme.txt", id: "ReadmeTxt" } },

    // The Start menu and the desktop count as user profile folders for Windows Installer, so each
    // shortcut component gets a HKCU key path (ICE38, ICE43); shortcutComponent adds it and removes
    // the Start menu folder again on uninstall (ICE64).
    Menu: shortcutComponent({
      directory: "MenuFolder",
      feature: "Main",
      registryKey: "Software\\Kompou cookbook\\Desktop App",
      shortcuts: [
        { name: "Cookbook Desktop App", target: { file: "AppExe" }, icon: "app.exe", workingDirectory: "INSTALLFOLDER" },
        { name: "Read me", target: { file: "ReadmeTxt" } },
      ],
    }),
    Desktop: shortcutComponent({
      directory: "DesktopFolder",
      feature: "DesktopShortcut",
      registryKey: "Software\\Kompou cookbook\\Desktop App",
      shortcuts: [{ name: "Cookbook Desktop App", target: { file: "AppExe" }, icon: "app.exe", workingDirectory: "INSTALLFOLDER" }],
    }),
  },
  ui: {
    dialogs: "folder",
    license: "../samples/payload/license.txt",
    launch: { file: "AppExe", text: "Start Cookbook Desktop App now" },
  },
});
