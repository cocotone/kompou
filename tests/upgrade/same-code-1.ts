// `kompou diff` checks (tests/CMakeLists.txt): version 1.0.0 keeps the ProductCode of the other
// version (KOMPOU6004), and the File row's version goes down from 2.0.0.0 to 1.0.0.0 (KOMPOU6012).
// The File row is written as a raw row so that its Version can be chosen; the packages are only
// compared, never installed.
import { defineProduct } from "kompou";
export default defineProduct({
  product: {
    name: "Upgrade Checks",
    manufacturer: "Kompou tests",
    version: "1.0.0",
    upgradeCode: "{6E7C0A3B-52D4-4F19-9B0E-3A1C5D7F9E21}",
    productCode: "{6E7C0A3B-52D4-4F19-9B0E-3A1C5D7F9E22}",
  },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Upgrade Checks" } },
  features: { Main: {} },
  components: { A: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  tables: { File: [{ File: "lib.dll", Component_: "A", FileName: "lib.dll", FileSize: 1, Version: "2.0.0.0", Attributes: 0, Sequence: 2 }] },
});
