// Lint precision test: tests/CMakeLists.txt expects LINT-CA001, 003, 006, 008 and 040–042 for ca/noisy.ts.
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "Kompou lint test (noisy)",
    manufacturer: "Kompou tests",
    version: "1.0.0",
    upgradeCode: "{62FB09C2-6D51-4AD5-A8EE-08DC958C50B5}",
    scope: "perUser",
  },
  customActions: {
    Noisy: { script: "ca/noisy.ts", sequence: { after: "CostFinalize" } },
  },
});
