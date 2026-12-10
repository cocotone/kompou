// Many files: importDirectory creates one component per file and one directory per sub-folder.
import { defineProduct, importDirectory } from "kompou";

const tree = importDirectory("payload/tree", {
  directory: "INSTALLFOLDER",
  feature: "Main",
  // Glob patterns: a name at any depth ("*.map"), or a path below payload/tree ("cache/**").
  // payload/tree/app.map and payload/tree/cache are left out.
  exclude: ["*.map", "cache/**"],
  // Applied to every imported file and component.
  file: { readOnly: true },
  component: { neverOverwrite: false },
});

export default defineProduct({
  product: {
    name: "Sample Folder Import",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{31796D8F-72F4-47B1-B4C1-2AB93248CA2F}",
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Folder Import" },
    ...tree.directories,
  },
  features: { Main: {} },
  components: {
    // A multi-file component needs exactly one key path.
    Docs: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      files: [{ source: "payload/readme.txt", keyPath: true }, "payload/app.txt"],
    },
    ...tree.components,
  },
});
