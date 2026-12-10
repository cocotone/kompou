// Copies of installed files (DuplicateFile table) and files taken over from an older version that
// are already on the machine (MoveFile table).
//
//   mkdir "%ProgramData%\Sample Copy Move (old)" & echo theme=dark> "%ProgramData%\Sample Copy Move (old)\user.cfg"
//   msiexec /i 14-copy-move-files.msi       moves user.cfg into %ProgramData%\Sample Copy Move
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "Sample Copy Move",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{6BA5592D-0509-46CB-98D5-97BD573AC48D}",
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Copy Move" },
    DOCSFOLDER: { parent: "INSTALLFOLDER", name: "Docs" },
    DATAFOLDER: { parent: "CommonAppDataFolder", name: "Sample Copy Move" },
  },
  // Where an older version kept its settings. The property stays unset when the folder does not
  // exist, and MoveFiles then does nothing.
  searches: { OLDDATADIR: { directory: { path: "[CommonAppDataFolder]Sample Copy Move (old)" } } },
  features: { Main: {} },
  components: {
    Readme: { directory: "INSTALLFOLDER", feature: "Main", file: "payload/readme.txt" },

    // A second copy of readme.txt, stored once in the package. Removed again on uninstall.
    DocsCopy: {
      directory: "DOCSFOLDER",
      feature: "Main",
      duplicateFiles: [{ file: "Readme", name: "README (copy).txt" }],
    },

    // Takes the settings over from the older version. The moved files are not part of this
    // package, so they stay after uninstall unless removeFiles deletes them.
    Settings: {
      directory: "DATAFOLDER",
      feature: "Main",
      moveFiles: [{ sourceFolder: "OLDDATADIR", sourceName: "*.cfg", destFolder: "DATAFOLDER", move: true }],
      removeFiles: [{ directory: "DATAFOLDER", name: "*.cfg", on: "uninstall" }],
    },
  },
});
