// A package with a custom action named like one of the ICEs of darice.cub: in the merge for the validation the package's
// row would win and run instead, so Kompou refuses it (KOMPOU5004, tests/CMakeLists.txt). The action only sets a property.
import { defineProduct } from "kompou";

const product = defineProduct({
  product: { name: "Own ICE action", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{C2D9A6F4-1B78-4F03-A5E2-08D47B93F612}" },
});
product.table("CustomAction").add({ Action: "ICE03", Type: 51, Source: "OWNCHECKRAN", Target: "1" });

export default product;
