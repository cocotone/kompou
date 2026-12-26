// expect: KOMPOU1173
// Users may write the key of an Excel add-in, below the key of a company that every new Windows has. Without Office on the PC, Windows
// Installer creates "Software\\Microsoft\\Office" with the same permissions. The second entry only writes a value there, which is fine.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Warn", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{B5E1D8A4-2C73-4F96-A0D5-6E18F3C7294B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Warn" } },
  features: { Main: {} },
  components: {
    Addin: { directory: "INSTALLFOLDER", feature: "Main", registry: [
      { root: "HKLM", key: "Software\\Microsoft\\Office\\Excel\\Addins\\Kompou.Warn", name: "LoadBehavior", type: "integer", value: 3, keyPath: true,
        permissions: "D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KRKW;;;BU)" },
      { root: "HKLM", key: "Software\\Microsoft\\Office\\Word\\Addins\\Kompou.Warn", name: "LoadBehavior", type: "integer", value: 3 },
    ] },
  },
});
