// Two releases of one product for the home folder or the computer, as .pkg files (tests/macos/ci/build-pkgs.sh):
// KOMPOU_TEST_RELEASE says which. 1.1 does not have the feature Legacy, with an agent of launchd. The agent has the same label
// in both places, so launchd runs the one of the home folder or that of the computer. tests/macos/ci/install-check.sh
// installs the product in both and checks that an upgrade and the uninstaller stop only the agent of their destination.
import { defineProduct, env, type ComponentSpec, type FeatureSpec } from "kompou";

const release = env("KOMPOU_TEST_RELEASE", "1.0") === "1.1" ? "1.1" : "1.0";
const features: { [id: string]: FeatureSpec<string, "INSTALLFOLDER"> } = release === "1.0" ? { Main: {}, Legacy: {} } : { Main: {} };
const components: { [id: string]: ComponentSpec<"INSTALLFOLDER", string> } = {
  Main: { directory: "INSTALLFOLDER", feature: "Main", files: [{ source: "../fixtures/hello.txt", keyPath: true }] },
};
if (release === "1.0") {
  components.LegacyAgent = {
    directory: "MacLaunchAgentsFolder",
    feature: "Legacy",
    files: [{ source: "jobs/either-agent.plist", name: "com.example.kompou.either.agent.plist", keyPath: true }],
  };
}

export default defineProduct({
  product: {
    name: "Kompou Either",
    manufacturer: "Kompou tests",
    version: `${release}.0`,
    upgradeCode: "{B7A4E2C9-5F16-4D83-9C0E-3A8D61F2B574}",
    scope: "perUserOrMachine",
  },
  directories: { INSTALLFOLDER: { parent: "MacApplicationSupportFolder", name: "Kompou Either" } },
  features,
  components,
  macos: {
    pkg: {
      identifier: "com.example.kompou.either",
      minimumSystemVersion: "11.0",
      previousFeatures: release === "1.1" ? { Legacy: [] } : {},
    },
  },
});
