import { defineProduct, loc } from "kompou";

// One .msi per language: an .msi has one language. (A .pkg can have several: examples/localized-pkg.)
//
// The texts of the definition come from strings/<culture>.json through loc("Id"); the dialog texts
// are built in for English and Japanese and come from the strings file for other languages
// (strings/de-DE.json translates all of them).
//
//   kompou build examples/localized-msi/installer.ts                       en-US (the default)
//   kompou build examples/localized-msi/installer.ts --culture ja-JP       Japanese, code page 932
//   kompou build examples/localized-msi/installer.ts --culture en-US,ja-JP,de-DE
//                                         -> installer-en-US.msi, installer-ja-JP.msi, installer-de-DE.msi
//
// The culture also sets ProductLanguage (1033, 1041, 1031) and the database code page
// (1252, 932, 1252), so product.language and product.codepage are left out. All languages
// share the upgrade code: each package upgrades the earlier version of any language.
//
// To start a new language: kompou strings fr-FR -o examples/localized-msi/strings/fr-FR.json
// writes every dialog text in English, to translate, next to the "strings" of this package.
export default defineProduct({
  product: {
    name: loc("ProductName"),
    manufacturer: "Kompou examples",
    version: "1.0.0",
    upgradeCode: "{5C0E7A2B-3D84-4F19-9B6E-81A4C2D7F350}",
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: loc("FolderName") },
    DOCSFOLDER: { parent: "INSTALLFOLDER", name: loc("DocsFolder") },
  },
  features: {
    Main: { title: loc("MainFeature"), description: loc("MainFeatureDescription"), allowAbsent: false },
    Docs: { title: loc("DocsFeature"), description: loc("DocsFeatureDescription") },
  },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "payload/app.cmd", id: "AppCmd" } },
    // A file per language: the source path is a text of the strings file, too.
    Readme: { directory: "DOCSFOLDER", feature: "Docs", file: { source: loc("Readme"), id: "Readme" } },
  },
  ui: {
    dialogs: "features",
    license: loc("License"),
    exitText: loc("ExitText"),
  },
});
