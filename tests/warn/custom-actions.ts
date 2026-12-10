// expect: KOMPOU1305 KOMPOU1306 KOMPOU1310
// Settings an immediate action does not use, and an action that never runs.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Warn", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Warn" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  customActions: {
    WithData: { script: "../fail/ca.ts", data: "[INSTALLFOLDER]", sequence: { after: "CostFinalize" } }, // KOMPOU1305
    Unscheduled: { script: "../fail/ca.ts" }, // KOMPOU1306
    HiddenData: { script: "../fail/ca.ts", hideData: true, sequence: { after: "CostFinalize" } }, // KOMPOU1310
  },
});
