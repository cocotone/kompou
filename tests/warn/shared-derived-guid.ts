// expect: KOMPOU1046
// A shared file (sharedDllRefCount) needs the same component GUID in every product; a derived one differs.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Warn", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{4A5E6ABC-71EA-4417-9BA1-56801E38468A}" },
  directories: { SHAREDFOLDER: { parent: "CommonFiles64Folder", name: "Kompou tests" } },
  features: { Main: {} },
  components: { Shared: { directory: "SHAREDFOLDER", feature: "Main", file: "../fixtures/hello.txt", sharedDllRefCount: true } },
});
