// expect: KOMPOU1009
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{0B7E2C55-6A1D-4F0E-8C3B-2D9A41E7F650}" },
  properties: { MsiHiddenProperties: "PASSWORD" },
});
