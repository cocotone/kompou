// expect: KOMPOU0101 KOMPOU0103 KOMPOU0104 KOMPOU0105 KOMPOU0111 KOMPOU0112 KOMPOU0113 KOMPOU0120 KOMPOU0121 KOMPOU0130 KOMPOU0131 KOMPOU0132 KOMPOU0133 KOMPOU0140 KOMPOU0150 KOMPOU0151 KOMPOU0152 KOMPOU0153 KOMPOU0160 KOMPOU0161 KOMPOU0170
// @ts-nocheck
// Values of the wrong shape. Reading the definition reports all of them before anything is built.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "not-a-guid", productCode: "also-not" },
  arp: "not an object", // KOMPOU0101
  directories: { INSTALLFOLDER: { name: "Fail" } }, // KOMPOU0103: parent is required
  features: { Main: { display: "open" } }, // KOMPOU0105
  components: {
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      permanent: "yes", // KOMPOU0104
      file: "../fixtures/hello.txt",
      registry: [
        { key: "Software\\Kompou tests", type: "createKey", name: "Value" }, // KOMPOU0130
        { key: "Software\\Kompou tests", name: "NoValue" }, // KOMPOU0131
        { key: "Software\\Kompou tests", name: "Count", type: "integer", value: true }, // KOMPOU0132
        { key: "Software\\Kompou tests", name: "Blob", type: "binary", value: "xyz" }, // KOMPOU0133
      ],
      classes: [{ clsid: "not-a-clsid" }], // KOMPOU0160
      typeLibs: [{ libId: "not-a-libid" }], // KOMPOU0161
    },
  },
  properties: { FLAG: true }, // KOMPOU0111
  icons: { "app.ico": 1 }, // KOMPOU0112
  searches: { FOUND: { registry: { key: "Software\\X" }, file: { name: "a.txt", path: "C:\\" } } }, // KOMPOU0170
  sequences: {
    InstallUISequence: { action: "X" }, // KOMPOU0113
    InstallExecuteSequence: [{ action: "Y", after: "InstallFiles", before: "InstallFinalize" }], // KOMPOU0140
  },
  tables: {
    Custom1: { columns: ["Id"] }, // KOMPOU0150
    Property: "rows", // KOMPOU0151
    Registry: [1], // KOMPOU0152
    Shortcut: [{ Shortcut: [1, 2] }], // KOMPOU0153
  },
});
