// Recipe: the second product of shared-product-a.ts. The component id may differ between the
// products; the GUID, the folder and the key path file must not.
import { defineProduct } from "kompou";
import { sharedDirectories, sharedRuntime } from "./_shared-runtime";

export default defineProduct({
  product: {
    name: "Cookbook Shared B",
    manufacturer: "Kompou cookbook",
    version: "1.0.0",
    upgradeCode: "{6E2B9D07-4F1A-4C38-A5E6-0D8C3B7F1E94}",
  },
  directories: {
    ...sharedDirectories,
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Cookbook Shared B" },
  },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "../samples/payload/settings.ini" },
    SharedRuntime: sharedRuntime("Main"),
  },
});
