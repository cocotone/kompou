// The smallest useful package: one file in Program Files, installed per-machine.
//   kompou build docs/samples/01-minimal.ts --validate
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "Sample Minimal",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{3A2DCDCD-A88A-4DFB-8983-3400E8759125}", // `kompou guid`, never change it
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Minimal" },
  },
  features: {
    Main: { title: "Sample Minimal" },
  },
  components: {
    // Single-file component: the file is the key path, the GUID is derived from its location.
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "payload/app.txt" },
  },
});
