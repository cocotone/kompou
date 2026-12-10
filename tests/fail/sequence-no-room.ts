// expect: KOMPOU1404
// No free sequence number between the anchor and the next action.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  tables: { CustomAction: [{ Action: "A", Type: 51, Source: "A_SET", Target: "1" }, { Action: "B", Type: 51, Source: "B_SET", Target: "1" }, { Action: "C", Type: 51, Source: "C_SET", Target: "1" }] },
  sequences: { InstallExecuteSequence: [{ action: "A", sequence: 1234 }, { action: "B", sequence: 1235 }, { action: "C", after: "A" }] },
});
