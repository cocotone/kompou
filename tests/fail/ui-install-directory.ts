// expect: KOMPOU1201 KOMPOU1209
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  ui: { dialogs: "folder", installDirectory: "Missing", bannerBitmap: "../fixtures/hello.txt" }, // KOMPOU1201, KOMPOU1209
});
