// Lint precision test: tests/CMakeLists.txt expects no LINT warnings for ca/quiet.ts.
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "Kompou lint test (quiet)",
    manufacturer: "Kompou tests",
    version: "1.0.0",
    upgradeCode: "{62FB09C2-6D51-4AD5-A8EE-08DC958C50B5}",
    scope: "perUser",
  },
  customActions: {
    Quiet: { script: "ca/quiet.ts", sequence: { after: "CostFinalize" } },
  },
});
