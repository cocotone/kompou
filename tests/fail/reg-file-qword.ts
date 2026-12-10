// expect: hex\(b\) is not supported
import { defineProduct, importRegFile } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: {
    // The Registry table cannot write REG_QWORD values.
    Settings: { directory: "INSTALLFOLDER", feature: "Main", ...importRegFile("../fixtures/qword.reg", { keyPath: true }) },
  },
});
