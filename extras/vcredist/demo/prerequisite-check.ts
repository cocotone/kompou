// Demo: a prerequisite check. The package installs vcrt-demo-md.exe (built with /MD) for all users
// and stops with a message when the VC++ runtime is missing or older than the program needs
// (vcRuntimeCheck of templates/vcruntime.ts). The setup folder (templates/layout) installs this
// package after vc_redist.
import { defineProduct } from "kompou";
import { vcRuntimeCheck } from "../templates/vcruntime";
import { arch, bin, downgradeErrorMessage, manufacturer, minVersion, programFiles } from "./_demo";

const vc = vcRuntimeCheck({ arch, minVersion });

export default defineProduct({
  product: {
    name: "Kompou VC++ demo (prerequisite check)",
    manufacturer,
    version: "1.0.0",
    upgradeCode: "{7F500242-264B-45A0-90AC-E8AA1D027CE5}",
    platform: arch,
  },
  majorUpgrade: { downgradeErrorMessage },
  searches: { ...vc.searches },
  launchConditions: [...vc.launchConditions],
  directories: { INSTALLFOLDER: { parent: programFiles, name: "Kompou VC++ demo (prerequisite check)" } },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: `${bin}/vcrt-demo-md.exe` },
  },
});
