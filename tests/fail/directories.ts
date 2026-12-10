// expect: KOMPOU1010 KOMPOU1011 KOMPOU1014 KOMPOU1015 KOMPOU1016
// Directories that cannot be written to the Directory table.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}", platform: "x86" },
  directories: {
    "1st": { parent: "ProgramFilesFolder", name: "First" }, // KOMPOU1010: not an identifier
    ProgramFilesFolder: { parent: "TARGETDIR", name: "Programs" }, // KOMPOU1011: a standard folder
    LoopA: { parent: "LoopB", name: "A" }, // KOMPOU1014
    LoopB: { parent: "LoopA", name: "B" },
    BadName: { parent: "ProgramFilesFolder", name: "a:b" }, // KOMPOU1015
    Wide: { parent: "ProgramFiles64Folder", name: "Wide" }, // KOMPOU1016: x86 package
  },
});
