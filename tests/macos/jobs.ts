// Two releases of one product with jobs of launchd, as .pkg files (tests/macos/ci/build-pkgs.sh): KOMPOU_TEST_RELEASE says
// which. 1.1 does not have the feature Legacy, with a daemon, an agent and an agent in the background; Sync is Share now,
// and the .plist of its agent has another name, with the same label; Helper is Assistant now, and its daemon has the same
// .plist and label. tests/macos/ci/install-check.sh checks which jobs run before and after an upgrade.
import { defineProduct, env, type ComponentSpec, type FeatureSpec } from "kompou";

const release = env("KOMPOU_TEST_RELEASE", "1.0") === "1.1" ? "1.1" : "1.0";
type Component = ComponentSpec<"INSTALLFOLDER", string>;
const job = (feature: string, directory: "MacLaunchDaemonsFolder" | "MacLaunchAgentsFolder", source: string, name: string): Component => ({
  directory,
  feature,
  files: [{ source: `jobs/${source}.plist`, name: `com.example.kompou.jobs.${name}.plist`, keyPath: true }],
});

const main: Component = {
  directory: "INSTALLFOLDER",
  feature: "Main",
  files: [{ source: "../fixtures/hello.txt", keyPath: true }],
};
const features: { [id: string]: FeatureSpec<string, "INSTALLFOLDER"> } =
  release === "1.0" ? { Main: {}, Legacy: {}, Sync: {}, Helper: {} } : { Main: {}, Share: {}, Assistant: {} };
const components: { [id: string]: Component } =
  release === "1.0"
    ? {
        Main: main,
        LegacyDaemon: job("Legacy", "MacLaunchDaemonsFolder", "legacy-daemon", "legacy-daemon"),
        LegacyAgent: job("Legacy", "MacLaunchAgentsFolder", "legacy-agent", "legacy-agent"),
        LegacyBackground: job("Legacy", "MacLaunchAgentsFolder", "legacy-background", "legacy-background"),
        Sync: job("Sync", "MacLaunchAgentsFolder", "sync-1.0", "sync"),
        Helper: job("Helper", "MacLaunchDaemonsFolder", "helper-1.0", "helper"),
      }
    : {
        Main: main,
        Share: job("Share", "MacLaunchAgentsFolder", "sync-1.1", "share"),
        Assistant: job("Assistant", "MacLaunchDaemonsFolder", "helper-1.1", "helper"),
      };

export default defineProduct({
  product: {
    name: "Kompou Jobs",
    manufacturer: "Kompou tests",
    version: `${release}.0`,
    upgradeCode: "{5D0C1B7E-93A4-4E2F-8B61-7F2E9AD0C413}",
  },
  directories: { INSTALLFOLDER: { parent: "MacApplicationSupportFolder", name: "Kompou Jobs" } },
  features,
  components,
  macos: {
    pkg: {
      identifier: "com.example.kompou.jobs",
      minimumSystemVersion: "11.0",
      postinstall: "jobs/postinstall",
      previousFeatures: release === "1.1" ? { Legacy: [], Sync: ["Share"], Helper: ["Assistant"] } : {},
      uninstaller: false,
    },
  },
});
