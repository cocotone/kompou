// The package of the lifecycle tests (tests/smoke/lifecycle.mjs): one product in two versions, for
// each scope and platform. Built with
//
//   KOMPOU_LIFECYCLE_VERSION   1.0.0 or 1.1.0 (the payload comes from files/<version>)
//   KOMPOU_LIFECYCLE_SCOPE     perMachine, perUser or perUserOrMachine
//   KOMPOU_LIFECYCLE_PLATFORM  x64, x86 or arm64
//   KOMPOU_LIFECYCLE_SCHEDULE  majorUpgrade.schedule: afterInstallValidate (Kompou's default; a failed
//                             upgrade has already removed the old version) or afterInstallInitialize
//                             (the removal is rolled back with the upgrade). CI tests the second with
//                             per-machine packages only: rolling back the removal of a per-user product
//                             can fail to restore its upgrade code registration ("Error in rollback
//                             skipped. Return: 5"), so that later upgrades no longer find it
//
// What the tests look at: app.txt (its text names the version), extras.txt (feature Extras, not
// installed by default), the registry values under HKMU\Software\Kompou lifecycle\<scope> (with the
// installation folder, which the test reads to find the files), the product registration, and a
// deferred action that fails the installation when FAIL=1.
import { defineProduct, env } from "kompou";

const version = env("KOMPOU_LIFECYCLE_VERSION", "1.0.0") as "1.0.0" | "1.1.0";
const scope = env("KOMPOU_LIFECYCLE_SCOPE", "perUser") as "perMachine" | "perUser" | "perUserOrMachine";
const platform = env("KOMPOU_LIFECYCLE_PLATFORM", "x64") as "x64" | "x86" | "arm64";

// One upgrade code per scope, so that the products of different scopes never upgrade each other.
const upgradeCodes = {
  perMachine: "{8B6F2A41-3C7D-4E19-A5B2-6D0E9F1C4A73}",
  perUser: "{1D4E7B92-5A3F-4C68-8E21-B7F0C3D96A45}",
  perUserOrMachine: "{6A2C9E14-7B5D-4F83-9C06-E1A84B3D2F57}",
} as const;
const key = `Software\\Kompou lifecycle\\${scope}`;
const schedule = env("KOMPOU_LIFECYCLE_SCHEDULE", "afterInstallValidate") as
  | "afterInstallValidate"
  | "afterInstallInitialize";

export default defineProduct({
  product: {
    name: `Kompou lifecycle (${scope}, ${platform})`,
    manufacturer: "Kompou tests",
    version,
    upgradeCode: upgradeCodes[scope],
    scope,
    platform,
  },
  majorUpgrade: { schedule },
  directories: {
    INSTALLFOLDER: {
      parent: platform === "x86" ? "ProgramFilesFolder" : "ProgramFiles64Folder",
      name: `Kompou lifecycle ${scope}`,
    },
  },
  features: {
    Main: {},
    // Not installed by default: ADDLOCAL=Extras adds it, REMOVE=Extras removes it again.
    Extras: { level: 1000 },
  },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: { source: `files/${version}/app.txt`, id: "AppTxt" } },
    Settings: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      registry: [
        { root: "HKMU", key, name: "InstallFolder", value: "[INSTALLFOLDER]", keyPath: true },
        { root: "HKMU", key, name: "Version", value: "[ProductVersion]" },
      ],
    },
    Extras: { directory: "INSTALLFOLDER", feature: "Extras", file: "files/extras.txt" },
  },
  customActions: {
    Fail: {
      script: "ca/fail.ts",
      execute: "deferred",
      // After the files and registry values, before the product is registered: a per-user rollback
      // after PublishProduct can leave the registration behind on some machines.
      sequence: { before: "RegisterUser", condition: 'FAIL = "1" AND NOT REMOVE' },
    },
  },
});
