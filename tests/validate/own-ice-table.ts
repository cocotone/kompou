// A package with an ICE sequence of its own: validating it would run the action from the package, so Kompou refuses it
// (KOMPOU5004, tests/CMakeLists.txt). The action only sets a property.
import { defineProduct } from "kompou";

const product = defineProduct({
  product: { name: "Own ICE table", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{5B0E7C1D-93A4-4E57-8D0B-6A1F27C4E911}" },
});
product.table("CustomAction").add({ Action: "OwnCheck", Type: 51, Source: "OWNCHECKRAN", Target: "1" });
product.table("_ICESequence", { columns: { Action: "s72*", Condition: "S255", Sequence: "I2" } }).add({ Action: "OwnCheck", Sequence: 1 });

export default product;
