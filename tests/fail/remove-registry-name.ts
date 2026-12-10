// expect: KOMPOU1052
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: {
    Old: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      // "-" is the table's own encoding of "the whole key"; omit `name` instead.
      removeRegistry: [{ key: "Software\\Fail", name: "-" }],
    },
  },
});
