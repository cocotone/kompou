// Two releases of one product with features below a feature that has files of its own, as .pkg files
// (tests/macos/ci/build-pkgs.sh): KOMPOU_TEST_RELEASE says which, "1.0" or "1.1". 1.1 adds New, selected by default, and
// Needed, which the user cannot leave out. Host and Skin have a file in common. For the whole computer or the home folder:
// tests/macos/ci/install-check.sh installs both releases into each, and checks which features an upgrade selects, and that it
// removes those that are cleared.
import { defineProduct, env } from "kompou";

const release = env("KOMPOU_TEST_RELEASE", "1.0") === "1.1" ? "1.1" : "1.0";
const features = {
  Host: { title: "Host" },
  Extras: { title: "Extras", parent: "Host", level: 2 },
  Skin: { title: "Skin" },
  ...(release === "1.1" ? { New: { title: "New" }, Needed: { title: "Needed", allowAbsent: false } } : {}),
};

export default defineProduct({
  product: {
    name: "Kompou Features",
    manufacturer: "Kompou tests",
    version: `${release}.0`,
    upgradeCode: "{5D0B7C1E-94A6-4E2F-A3C8-61F7D2B0E945}",
    scope: "perUserOrMachine",
  },
  directories: { INSTALLFOLDER: { parent: "MacApplicationSupportFolder", name: "Kompou Features" } },
  features,
  components: {
    ...Object.fromEntries(
      Object.keys(features).map((feature) => [
        feature,
        { directory: "INSTALLFOLDER", feature, files: [{ source: "../fixtures/hello.txt", name: `${feature}.txt`, keyPath: true }] },
      ]),
    ),
    Common: { directory: "INSTALLFOLDER", features: ["Host", "Skin"], file: "../fixtures/hello.txt" },
  },
  macos: { pkg: { identifier: "com.example.kompou.features", minimumSystemVersion: "11.0" } },
});
