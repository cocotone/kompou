// expect: KOMPOU1192
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: {
    // OLDDIR is neither a directory nor a property (no search or `properties` entry defines it).
    Move: { directory: "INSTALLFOLDER", feature: "Main", moveFiles: [{ sourceFolder: "OLDDIR", sourceName: "*.cfg", destFolder: "INSTALLFOLDER" }] },
  },
});
