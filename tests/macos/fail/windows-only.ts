// expect: KOMPOU1704 KOMPOU1705 KOMPOU1700
// Built with --target pkg (tests/CMakeLists.txt): a folder of Windows, declarations that only Windows
// Installer knows, and no macos.pkg.identifier.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{6C0E2B7D-91A4-4F3E-8D25-0B7A6E4C1F93}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: { title: "Main" } },
  components: {
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../../fixtures/hello.txt",
      registry: [{ root: "HKLM", key: "Software\\Kompou tests\\Fail", name: "Installed", value: "1" }],
    },
  },
  launchConditions: [{ condition: "VersionNT >= 603", message: "Windows 8.1 or later is required." }],
});
