// Major upgrades: the version comes from the build environment, e.g.
//   set SAMPLE_VERSION=1.2.0 && kompou build docs/samples/07-upgrade.ts
// Installing a higher version removes the older one; a lower version is blocked.
import { defineProduct, env, type ProductVersion } from "kompou";

export default defineProduct({
  product: {
    name: "Sample Upgrade",
    manufacturer: "Kompou samples",
    version: env("SAMPLE_VERSION", "1.0.0") as ProductVersion,
    upgradeCode: "{F1F9204F-8149-41AA-A821-2A964839FE57}",
    // productCode is derived from upgradeCode + version, so every version gets a new one.
  },
  majorUpgrade: {
    downgradeErrorMessage: "A newer version of [ProductName] is already installed.",
    // Remove the old version after the new files are in place (keeps unchanged files).
    schedule: "afterInstallExecute",
  },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Upgrade" } },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "payload/app.txt" },
  },
  launchConditions: [{ condition: "VersionNT >= 603", message: "Windows 8.1 or later is required." }],
});
