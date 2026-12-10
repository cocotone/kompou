// expect: KOMPOU1301 KOMPOU1304 KOMPOU1307
// Script custom actions that Windows Installer cannot run as declared.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  customActions: {
    ThisCustomActionIdIsLongerThanSixtyCharactersSoItsHelpersDoNotFit: { script: "ca.ts", sequence: { after: "CostFinalize" } }, // KOMPOU1301
    NotImpersonated: { script: "ca.ts", impersonate: false, sequence: { after: "CostFinalize" } }, // KOMPOU1304
    DeferredInUi: { script: "ca.ts", execute: "deferred", sequence: { table: "InstallUISequence", after: "CostFinalize" } }, // KOMPOU1307
  },
});
