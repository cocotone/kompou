// expect: KOMPOU1202 KOMPOU1204
// The scope dialogs switch the install directory between per-user and per-machine Program Files.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}", scope: "perUserOrMachine" },
  directories: { appDir: { parent: "CommonAppDataFolder", name: "Fail" } },
  features: { Main: {} },
  components: { App: { directory: "appDir", feature: "Main", file: "../fixtures/hello.txt" } },
  ui: { dialogs: "scope", installDirectory: "appDir" }, // KOMPOU1202: lower case; KOMPOU1204: not below Program Files
});
