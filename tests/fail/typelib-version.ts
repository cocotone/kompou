// expect: KOMPOU0162
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: {
    TypeLibrary: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../../docs/samples/payload/typelib/kompou-sample.tlb",
      // The minor version is 8 bits.
      typeLibs: [{ libId: "{58525714-16CE-4CB2-862B-243D75498D1E}", version: "1.300" }],
    },
  },
});
