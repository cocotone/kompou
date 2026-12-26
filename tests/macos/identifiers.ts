// A product whose earlier release another tool built, as a .pkg (tests/macos/ci/build-pkgs.sh): macos.pkg.packageIdentifiers
// names the packages of that release. tests/macos/ci/identifiers-check.sh builds it with pkgbuild and installs this one over
// it. Main and Optional keep their packages, Presets is Sounds now, in a package with the default identifier, and New is new.
import { defineProduct, type ComponentSpec } from "kompou";

const component = (feature: string, name: string): ComponentSpec<"INSTALLFOLDER", string> => ({
  directory: "INSTALLFOLDER",
  feature,
  files: [{ source: "upgrade/1.1/folder/changed.txt", name, keyPath: true }],
});

export default defineProduct({
  product: {
    name: "Kompou Identifiers",
    manufacturer: "Kompou tests",
    version: "2.0.0",
    upgradeCode: "{E2B95C47-1F0A-4D83-B6C1-7A5D3E90F218}",
  },
  directories: { INSTALLFOLDER: { parent: "MacApplicationSupportFolder", name: "Kompou Identifiers" } },
  features: { Main: {}, Sounds: {}, Optional: {}, New: {} },
  components: {
    Main: component("Main", "main.txt"),
    Sounds: component("Sounds", "sounds.txt"),
    Optional: component("Optional", "optional.txt"),
    New: component("New", "new.txt"),
  },
  macos: {
    pkg: {
      identifier: "com.example.kompou.identifiers",
      minimumSystemVersion: "11.0",
      previousFeatures: { Presets: ["Sounds"] },
      packageIdentifiers: {
        Main: "com.example.Other_Tool.Main.pkg",
        Optional: "com.example.Other_Tool.Optional.pkg",
        Presets: "Other Tool Presets",
      },
    },
  },
});
