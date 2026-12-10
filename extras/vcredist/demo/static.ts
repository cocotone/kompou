// Demo: static linking. A per-user package with vcrt-demo-mt.exe, built with /MT: the runtime is in
// the program, so there is nothing to check or to install.
import { defineProduct } from "kompou";
import { arch, bin, downgradeErrorMessage, manufacturer, programFiles } from "./_demo";

export default defineProduct({
  product: {
    name: "Kompou VC++ demo (static)",
    manufacturer,
    version: "1.0.0",
    upgradeCode: "{739FEA0A-B2B0-4F9E-BE30-5BD947FE1B75}",
    scope: "perUser",
    platform: arch,
  },
  majorUpgrade: { downgradeErrorMessage },
  directories: { INSTALLFOLDER: { parent: programFiles, name: "Kompou VC++ demo (static)" } },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: `${bin}/vcrt-demo-mt.exe` },
  },
});
