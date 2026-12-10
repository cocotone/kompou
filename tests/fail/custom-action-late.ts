// expect: KOMPOU1309
// A deferred action must run between InstallInitialize and InstallFinalize. (Checked once the
// sequences are complete, after the other checks, so it has a definition of its own.)
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  customActions: { DeferredLate: { script: "ca.ts", execute: "deferred", sequence: { after: "InstallFinalize" } } },
});
