// A .pkg in languages that are hard to read back (tests/macos/PkgTests.cmake, macos.import-languages): two of one language
// (the .lproj of the first is "en", that of the other "en-US") and two with a script; a feature with the name of the product
// but another translation; a message in two lines and a description that one language does not have, whose keys in
// Localizable.strings are ids; a feature without files; an .rtfd page and a picture that are the same in every language, and
// pages and a dark picture that are not.
import { defineProduct, loc } from "kompou";

export default defineProduct({
  product: {
    name: loc("Name"),
    manufacturer: "Kompou tests",
    version: "1.0.0",
    upgradeCode: "{6B0C5B0E-6E0B-4B43-9C55-6C2B2E5D7A11}",
    scope: "perUserOrMachine",
  },
  majorUpgrade: { downgradeErrorMessage: loc("Newer") },
  directories: { INSTALLFOLDER: { parent: "MacApplicationSupportFolder", name: "Kompou Languages" } },
  features: {
    Main: { title: loc("Main"), description: loc("MainText"), allowAbsent: false },
    Group: { title: loc("Group") },
    Extra: { parent: "Group", description: "The same \"text\" in every language" },
  },
  components: {
    Hello: { directory: "INSTALLFOLDER", feature: "Main", file: "../../fixtures/hello.txt" },
    Extra: { directory: "INSTALLFOLDER", feature: "Extra", files: [{ source: "../../fixtures/hello.txt", name: "extra.txt" }] },
  },
  macos: {
    pkg: {
      identifier: "com.example.kompou.manylanguages",
      cultures: ["en-GB", "en-US", "zh-TW", "sr-Latn-RS"],
      welcome: "pages/welcome.rtfd",
      readme: loc("Readme"),
      license: loc("License"),
      background: { file: "../../../docs/images/logo/png/kompou-icon.png", dark: loc("Dark"), scaling: "tofit" },
    },
  },
});
