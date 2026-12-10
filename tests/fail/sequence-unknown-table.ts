// expect: KOMPOU1405
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  tables: { CustomAction: [{ Action: "A", Type: 51, Source: "A_SET", Target: "1" }] },
  sequences: { InstallSequence: [{ action: "A", after: "CostFinalize" }] },
});
