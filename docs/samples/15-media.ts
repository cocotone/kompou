// Where the package keeps its files (Media table): external cabinets next to the .msi, split by
// file count, or an uncompressed source image.
//
//   kompou build docs/samples/15-media.ts -o out/media.msi
//       out/media.msi, out/media1.cab, out/media2.cab (ship the folder)
//   set SAMPLE_LAYOUT=uncompressed && kompou build docs/samples/15-media.ts -o out/loose/media.msi
//       out/loose/media.msi and out/loose/PFiles64/Sample Media/... (the files as they are)
//
// Packages over 2 GB need layout "external": a .msi file cannot exceed 2 GB.
import { defineProduct, env, importDirectory } from "kompou";

const layout = env("SAMPLE_LAYOUT", "external") as "embedded" | "external" | "uncompressed";
const tree = importDirectory("payload/tree", { directory: "INSTALLFOLDER", feature: "Main", exclude: ["*.map", "cache"] });

export default defineProduct({
  product: {
    name: "Sample Media",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{B0E5C7D2-48A1-4F3B-9D6E-2C8A1F5B7E43}",
  },
  media:
    layout === "uncompressed"
      ? { layout }
      : // Two files per cabinet only to show the split; the defaults are 65535 files and 16 MB, or 512 MB external.
        { layout, cabinet: "media.cab", maxCabinetFiles: 2 },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Media" },
    ...tree.directories,
  },
  features: { Main: {} },
  components: {
    Readme: { directory: "INSTALLFOLDER", feature: "Main", file: "payload/readme.txt" },
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "payload/app.txt" },
    ...tree.components,
  },
});
