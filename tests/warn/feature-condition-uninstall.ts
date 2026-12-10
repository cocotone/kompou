// expect: KOMPOU1027
// A level-0 condition that is still true on uninstall leaves the feature installed.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Warn", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{4A5E6ABC-71EA-4417-9BA1-56801E38468A}" },
  features: { Main: {}, Docs: { conditions: [{ level: 0, condition: "NODOCS" }] } },
});
