import { defineProduct, importDirectory, loc, target } from "kompou";

// One .pkg in three languages, with pictures in its pages: Installer shows the language that the Mac prefers. (An .msi has
// one language, so there it is a package per language, as in examples/localized.)
//
//   kompou build examples/localized-pkg/installer.ts --target pkg     a .pkg in English, Japanese and German, and its uninstaller
//   kompou build examples/localized-pkg/installer.ts --target dmg     a disk image with both
//   kompou build examples/localized-pkg/installer.ts --target pkg --culture ja-JP              a .pkg in Japanese alone
//   kompou build examples/localized-pkg/installer.ts --culture en-US,ja-JP,de-DE               three .msi files
//
// The texts come from strings/<culture>.json through loc("Id"), and so do the paths of the pages:
//   pages/<language>/welcome.rtfd      a page with a picture. An .rtfd is a folder with the text and its pictures; TextEdit
//                                      opens and saves it. Installer does not show the pictures of an .html page.
//   pages/<language>/readme.html, license.txt, conclusion.html
//   pages/background.png, background-dark.png      the picture behind the pages, in the light and the dark appearance

const mac = target() !== "msi";

const samples = importDirectory("payload/samples", { directory: "SAMPLESFOLDER", feature: "Samples", prefix: "Sample" });

export default defineProduct({
  product: {
    name: loc("ProductName"),
    manufacturer: "Kompou examples",
    version: "1.0.0",
    upgradeCode: "{B1E0C3D7-5A92-4E6B-8F14-6D27A95C03BE}",
  },
  majorUpgrade: { downgradeErrorMessage: loc("Newer") },
  directories: {
    // Not loc(): a .pkg installs the same files into the same folders in every language.
    INSTALLFOLDER: { parent: mac ? "MacApplicationSupportFolder" : "ProgramFiles64Folder", name: "Kompou Languages Example" },
    SAMPLESFOLDER: { parent: "INSTALLFOLDER", name: "samples" },
  },
  features: {
    // The names that Customize shows.
    Main: { title: loc("MainFeature"), description: loc("MainDescription"), allowAbsent: false },
    Samples: { title: loc("SamplesFeature"), description: loc("SamplesDescription") },
  },
  components: {
    Languages: { directory: "INSTALLFOLDER", feature: "Main", file: "payload/languages.txt" },
    ...samples.components,
  },
  // Read by the macOS targets only.
  macos: {
    pkg: {
      identifier: "com.example.kompou.languages",
      minimumSystemVersion: "13.0",
      cultures: ["en-US", "ja-JP", "de-DE"],
      welcome: loc("Welcome"),
      readme: loc("Readme"),
      license: loc("License"),
      conclusion: loc("Conclusion"),
      background: { file: "pages/background.png", dark: "pages/background-dark.png", alignment: "bottomleft", scaling: "none" },
    },
  },
});
