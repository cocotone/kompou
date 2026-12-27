// expect: KOMPOU1804 KOMPOU1805
// Built with --target deb (tests/linux/LinuxTests.cmake): a definition for Windows, with its folder and a registry value.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{0E7B5D19-64C2-4D8A-A3F1-9C28E5B7D046}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: { title: "Main" } },
  components: {
    File: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../../fixtures/hello.txt",
      registry: [{ root: "HKLM", key: "Software\\Kompou tests\\Fail", name: "x", value: "1" }],
    },
  },
  linux: { packageName: "kompou-fail", maintainer: "Kompou tests <kompou@example.com>" },
});
