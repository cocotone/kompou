// Two releases of one product, as .pkg files (tests/macos/ci/build-pkgs.sh): KOMPOU_TEST_RELEASE says which, "1.0" or
// "1.1". Each has a folder of files and a bundle from tests/macos/upgrade/<release>, with a file that both have and
// that changed, and one that only this release has. tests/macos/ci/install-check.sh installs 1.1 over 1.0, then 1.0
// over 1.1.
import { defineProduct, env, importDirectory } from "kompou";

const release = env("KOMPOU_TEST_RELEASE", "1.0") === "1.1" ? "1.1" : "1.0";
const folder = importDirectory(`upgrade/${release}/folder`, { directory: "INSTALLFOLDER", feature: "Main", prefix: "Folder" });
const bundle = importDirectory(`upgrade/${release}/Upgrade.vst3`, { directory: "BUNDLE", feature: "Main", prefix: "Bundle" });

export default defineProduct({
  product: {
    name: "Kompou Upgrade",
    manufacturer: "Kompou tests",
    version: `${release}.0`,
    upgradeCode: "{A4E1D7B2-5C39-4F06-8B1D-2E9F6C7A3D58}",
  },
  directories: {
    INSTALLFOLDER: { parent: "MacApplicationSupportFolder", name: "Kompou Upgrade" },
    BUNDLE: { parent: "MacVST3Folder", name: "Upgrade.vst3" },
    ...folder.directories,
    ...bundle.directories,
  },
  features: { Main: { title: "Kompou Upgrade" } },
  components: { ...folder.components, ...bundle.components },
  // install-check.sh installs an older package over a newer one with and without this.
  majorUpgrade: { allowDowngrades: env("KOMPOU_TEST_DOWNGRADES", "") === "1" },
  macos: { pkg: { identifier: "com.example.kompou.upgrade", minimumSystemVersion: "11.0" } },
});
