// Two releases of a plug-in with a framework inside, whose symbolic links the package must have, as .pkg files
// (tests/macos/ci/build-pkgs.sh, sign-pkgs.sh). tests/macos/ci/framework-bundle.sh makes the bundle:
// KOMPOU_TEST_BUNDLE is its folder, KOMPOU_TEST_RELEASE says which release, "1.0" or "1.1".
import { defineProduct, env, importDirectory } from "kompou";

const bundle = importDirectory(env("KOMPOU_TEST_BUNDLE"), { directory: "BUNDLE", feature: "Main", prefix: "Bundle" });

export default defineProduct({
  product: {
    name: "Kompou Framework",
    manufacturer: "Kompou tests",
    version: `${env("KOMPOU_TEST_RELEASE", "1.0")}.0`,
    upgradeCode: "{91C6F3A8-2D7E-4B05-BE49-0F8A5D3C7E12}",
  },
  directories: { BUNDLE: { parent: "MacVST3Folder", name: "Framework.vst3" }, ...bundle.directories },
  features: { Main: { title: "Kompou Framework" } },
  components: bundle.components,
  majorUpgrade: { allowDowngrades: true },
  macos: { pkg: { identifier: "com.example.kompou.framework", minimumSystemVersion: "11.0" } },
});
