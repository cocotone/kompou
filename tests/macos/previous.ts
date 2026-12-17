// Two releases of one product, 1.1 without three features of 1.0, as .pkg files (tests/macos/ci/build-pkgs.sh):
// KOMPOU_TEST_RELEASE says which. Legacy was removed, and one of its files moved to Main; Presets was renamed to Sounds,
// which has a feature below it in 1.1; Formats was split into FormatA and FormatB. For the whole computer or the home
// folder: tests/macos/ci/install-check.sh checks what an upgrade selects, removes and keeps.
import { defineProduct, env, type ComponentSpec, type FeatureSpec } from "kompou";

const release = env("KOMPOU_TEST_RELEASE", "1.0") === "1.1" ? "1.1" : "1.0";
// Every file says its release.
const source = `upgrade/${release}/folder/changed.txt`;
type Directory = "INSTALLFOLDER" | "LEGACY";
const component = (feature: string, directory: Directory, ...names: string[]): ComponentSpec<Directory, string> => ({
  directory,
  feature,
  files: names.map((name, i) => ({ source, name, keyPath: i === 0 })),
});

const features: { [id: string]: FeatureSpec<string, Directory> } =
  release === "1.0"
    ? { Main: {}, Legacy: {}, Presets: {}, Formats: {} }
    : { Main: {}, Sounds: {}, More: { parent: "Sounds", level: 2 }, FormatA: {}, FormatB: {} };
const components: { [id: string]: ComponentSpec<Directory, string> } =
  release === "1.0"
    ? {
        Main: component("Main", "INSTALLFOLDER", "main.txt"),
        Legacy: component("Legacy", "INSTALLFOLDER", "legacy.txt", "moved.txt"),
        LegacyFolder: component("Legacy", "LEGACY", "inside.txt"),
        Presets: component("Presets", "INSTALLFOLDER", "Sound.txt", "presets.txt"),
        Formats: component("Formats", "INSTALLFOLDER", "a.txt", "b.txt"),
      }
    : {
        Main: component("Main", "INSTALLFOLDER", "main.txt", "moved.txt"),
        // Sound.txt of 1.0: another name, but the same file on a disk that is not case-sensitive.
        Sounds: component("Sounds", "INSTALLFOLDER", "sound.txt"),
        More: component("More", "INSTALLFOLDER", "more.txt"),
        FormatA: component("FormatA", "INSTALLFOLDER", "a.txt"),
        FormatB: component("FormatB", "INSTALLFOLDER", "b.txt"),
      };

export default defineProduct({
  product: {
    name: "Kompou Previous",
    manufacturer: "Kompou tests",
    version: `${release}.0`,
    upgradeCode: "{B7E4D1A9-5C38-4F60-9A2B-E1D60C73F584}",
    scope: "perUserOrMachine",
  },
  directories: {
    INSTALLFOLDER: { parent: "MacApplicationSupportFolder", name: "Kompou Previous" },
    LEGACY: { parent: "INSTALLFOLDER", name: "Legacy" },
  },
  features,
  components,
  macos: {
    pkg: {
      identifier: "com.example.kompou.previous",
      minimumSystemVersion: "11.0",
      postinstall: "resources/previous-postinstall",
      previousFeatures: release === "1.1" ? { Legacy: [], Presets: ["Sounds"], Formats: ["FormatA", "FormatB"] } : {},
    },
  },
});
