// expect: KOMPOU1171
// A protected access list without SYSTEM: Windows Installer could not repair or remove the file.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Warn", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{4A5E6ABC-71EA-4417-9BA1-56801E38468A}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Warn" } },
  features: { Main: {} },
  components: {
    Notes: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "../fixtures/hello.txt", permissions: "D:P(A;;FA;;;BA)" } },
  },
});
