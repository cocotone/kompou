// Recipe: two products that install one shared component (with shared-product-b.ts).
// Uninstalling one product keeps the shared file while the other one is installed.
import { defineProduct } from "kompou";
import { sharedDirectories, sharedRuntime } from "./_shared-runtime";

export default defineProduct({
  product: {
    name: "Cookbook Shared A",
    manufacturer: "Kompou cookbook",
    version: "1.0.0",
    upgradeCode: "{1A6F0C84-2D3B-4E97-8C51-7B0E9F4D2A63}",
  },
  directories: {
    ...sharedDirectories,
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Cookbook Shared A" },
  },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "../samples/payload/app.txt" },
    SharedRuntime: sharedRuntime("Main"),
  },
});
