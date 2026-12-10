// Demo: app-local DLLs. A per-user package (no administrator rights) that installs vcrt-demo-md.exe
// with the VC++ runtime DLLs it loads next to it (vcRuntimeAppLocal of templates/vcruntime.ts). The
// program loads them from its own folder whether or not the redistributable is installed.
import { defineProduct } from "kompou";
import { vcRuntimeAppLocal } from "../templates/vcruntime";
import { arch, bin, downgradeErrorMessage, manufacturer, programFiles, redist } from "./_demo";

// What vcrt-demo-md.exe loads (find-dependency.bat): there is no vcruntime140_1.dll for x86.
const dlls = arch === "x86" ? ["vcruntime140.dll", "msvcp140.dll"] : ["vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll"];

export default defineProduct({
  product: {
    name: "Kompou VC++ demo (app-local)",
    manufacturer,
    version: "1.0.0",
    upgradeCode: "{C00CA92A-B9AE-437D-83D7-ED45D9F550EF}",
    scope: "perUser",
    platform: arch,
  },
  majorUpgrade: { downgradeErrorMessage },
  directories: { INSTALLFOLDER: { parent: programFiles, name: "Kompou VC++ demo (app-local)" } },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: `${bin}/vcrt-demo-md.exe` },
    ...vcRuntimeAppLocal({ directory: "INSTALLFOLDER", feature: "Main", sourceDir: redist, dlls }),
  },
});
