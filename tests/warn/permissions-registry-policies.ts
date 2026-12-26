// expect: KOMPOU1174
// Users may write a key where administrators set policies. The second entry only writes a value there, which is fine.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Warn", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{3D0C6B52-91E7-4A6D-8F24-C7A5E09B1D36}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Warn" } },
  features: { Main: {} },
  components: {
    Policies: { directory: "INSTALLFOLDER", feature: "Main", registry: [
      { root: "HKLM", key: "Software\\Policies\\Kompou tests\\Warn", name: "AutoUpdate", type: "integer", value: 1, keyPath: true,
        permissions: "D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KRKW;;;BU)" },
      { root: "HKLM", key: "Software\\Policies\\Kompou tests\\Other", name: "AutoUpdate", type: "integer", value: 1 },
    ] },
  },
});
