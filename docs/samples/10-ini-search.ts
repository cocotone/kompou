// Read the target machine with AppSearch, and write an .ini file (AppSearch/RegLocator/DrLocator/
// Signature and IniFile tables).
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "Sample Ini Search",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{9F49723C-3E41-4AEE-8C7B-210EFE917638}",
  },
  // Each search sets a public property before costing; the property stays empty when nothing is found.
  searches: {
    // A registry value as it is (RegLocator, raw).
    WINDOWS_PRODUCT_NAME: {
      registry: { root: "HKLM", key: "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", name: "ProductName" },
    },
    // A folder that must exist (DrLocator).
    FONTS_DIR: { directory: { path: "[WindowsFolder]Fonts" } },
    // A file, optionally with a version range (Signature + DrLocator); the property is the full path.
    NOTEPAD_EXE: { file: { name: "notepad.exe", path: "[System64Folder]", minVersion: "6.0.0.0" } },
  },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Ini Search" } },
  features: { Main: {} },
  components: {
    Config: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "payload/app.txt",
      iniFiles: [
        { file: "settings.ini", section: "detected", key: "windows", value: "[WINDOWS_PRODUCT_NAME]" },
        { file: "settings.ini", section: "detected", key: "notepad", value: "[NOTEPAD_EXE]" },
        // "create" keeps a value the user already changed.
        { file: "settings.ini", section: "user", key: "theme", value: "light", action: "create" },
      ],
    },
  },
  // Searches can drive conditions too.
  launchConditions: [{ condition: "FONTS_DIR", message: "The Windows Fonts folder was not found." }],
});
