// expect: KOMPOU1001 KOMPOU1004 KOMPOU1005 KOMPOU1006 KOMPOU1007
// Product fields and properties that the package cannot use.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "", manufacturer: "", version: "1.0.0", upgradeCode: "" }, // KOMPOU1001 (twice), KOMPOU1004
  properties: {
    ProductName: "Other", // KOMPOU1005: comes from product.name
    SecureCustomProperties: "A;B", // KOMPOU1006: generated
    EMPTY: "", //
  },
  secureProperties: ["notPublic"], // KOMPOU1007
});
