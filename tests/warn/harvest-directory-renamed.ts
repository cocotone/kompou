// expect: KOMPOU0206
// harvestDirectory, the name before v0.4.1, still builds, with a warning.
import { defineProduct, harvestDirectory } from "kompou";
const tree = harvestDirectory("../../docs/samples/payload/tree", { directory: "INSTALLFOLDER", feature: "Main" });
export default defineProduct({
  product: { name: "Warn", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{1D1BE737-0B9B-4328-A619-D6EB95048B4C}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Warn" }, ...tree.directories },
  features: { Main: {} },
  components: { ...tree.components },
});
