// Registry values (Registry and RemoveRegistry tables), values imported from a .reg file, and
// environment variables (Environment table).
import { defineProduct, importRegFile } from "kompou";

const KEY = "Software\\Kompou samples\\Registry";

export default defineProduct({
  product: {
    name: "Sample Registry",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{4F60BB6B-A6D3-44FC-A600-D14C199A15F2}",
  },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Registry" } },
  features: { Main: {} },
  components: {
    Settings: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      registry: [
        // HKMU = HKLM for per-machine installs, HKCU for per-user installs.
        { root: "HKMU", key: KEY, name: "InstallDir", value: "[INSTALLFOLDER]", keyPath: true },
        { root: "HKMU", key: KEY, name: "Port", type: "integer", value: 8080 },
        { root: "HKMU", key: KEY, name: "Paths", type: "expandString", value: "%ProgramData%\\Sample" },
        { root: "HKMU", key: KEY, name: "Tags", type: "multiString", value: ["a", "b"] },
        { root: "HKMU", key: KEY, name: "Blob", type: "binary", value: "DEADBEEF" },
        { root: "HKMU", key: KEY + "\\Plugins", type: "createAndRemoveKey" },
      ],
      // Removed when the component is installed (RemoveRegistry table): data an older version left
      // behind. Without `name` the whole key goes.
      removeRegistry: [
        { root: "HKMU", key: "Software\\Kompou samples\\Registry (old)" },
        { root: "HKMU", key: KEY, name: "LegacyPort" },
      ],
      environment: [
        { name: "SAMPLE_HOME", value: "[INSTALLFOLDER]" },
        // Appends to PATH on install and removes the entry on uninstall.
        { name: "PATH", value: "[INSTALLFOLDER]", part: "last" },
      ],
    },

    // A regedit export (payload/defaults.reg): its values become Registry rows, its "[-Key]"
    // sections RemoveRegistry rows. The first value is the component's key path.
    Defaults: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      ...importRegFile("payload/defaults.reg", { keyPath: true }),
    },
  },
});
