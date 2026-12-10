// expect: KOMPOU0302
// strings/it-IT.json has a trailing comma.
import { defineProduct, loc } from "kompou";
export default defineProduct({
  product: { name: loc("ProductName"), manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}", language: 1040 },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
});
