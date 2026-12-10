// Demo: what goes wrong without any of the ways. The package installs vcrt-demo-md.exe (built with
// /MD) without a prerequisite check: the installation succeeds, but on a PC without the VC++ runtime
// the program does not start (0xC0000135, STATUS_DLL_NOT_FOUND).
import { defineProduct } from "kompou";
import { arch, bin, downgradeErrorMessage, manufacturer, programFiles } from "./_demo";

export default defineProduct({
  product: {
    name: "Kompou VC++ demo (no check)",
    manufacturer,
    version: "1.0.0",
    upgradeCode: "{7E11EE38-7085-4BD8-AFF0-0022D668D424}",
    platform: arch,
  },
  majorUpgrade: { downgradeErrorMessage },
  directories: { INSTALLFOLDER: { parent: programFiles, name: "Kompou VC++ demo (no check)" } },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: `${bin}/vcrt-demo-md.exe` },
  },
});
