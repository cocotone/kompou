// expect: KOMPOU1172
// Users may write the settings key. Windows Installer creates a missing "Software\\Kompou tests" with the same permissions.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Warn", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{8F0C2B7D-5E19-4A63-B1D8-37C96A4E20F5}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Warn" } },
  features: { Main: {} },
  components: {
    Settings: { directory: "INSTALLFOLDER", feature: "Main", registry: [
      { root: "HKLM", key: "Software\\Kompou tests\\Warn", name: "Theme", value: "light", keyPath: true,
        permissions: "D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KRKW;;;BU)" },
    ] },
  },
});
