// expect: KOMPOU1701 KOMPOU1702 KOMPOU1703 KOMPOU1707 KOMPOU1708 KOMPOU1709 KOMPOU1716
// Built with --target pkg (tests/CMakeLists.txt): what is wrong in the macos section, and a folder of the
// whole computer in a per-user package.
import { defineProduct } from "kompou";
export default defineProduct({
  product: {
    name: "Fail",
    manufacturer: "Kompou tests",
    version: "1.0.0",
    upgradeCode: "{6C0E2B7D-91A4-4F3E-8D25-0B7A6E4C1F94}",
    scope: "perUser",
  },
  features: { Main: { title: "Main" } },
  components: { Agent: { directory: "MacLaunchDaemonsFolder", feature: "Main", file: "../../fixtures/hello.txt" } },
  macos: {
    pkg: {
      identifier: "kompou",
      version: "1.0-beta",
      minimumSystemVersion: "Big Sur",
      welcome: "no-such-welcome.txt",
      // @ts-ignore deliberate error: not a macOS folder
      installLocations: { ProgramFiles64Folder: "/Applications", MacVST3Folder: "VST3" },
    },
  },
});
