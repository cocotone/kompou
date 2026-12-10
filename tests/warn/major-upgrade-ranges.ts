// expect: ICE61
// A major upgrade that also removes newer versions and the same version: the Upgrade rows overlap
// the product's own version, which ICE61 reports. Both settings ask for that (docs/diagnostics.md).
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Warn", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{4A5E6ABC-71EA-4417-9BA1-56801E38468A}" },
  majorUpgrade: { allowDowngrades: true, allowSameVersionUpgrades: true },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Warn" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
});
