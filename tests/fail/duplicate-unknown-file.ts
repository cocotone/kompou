// expect: KOMPOU1190
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: {
    Readme: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" },
    // The file id is the component id of a single-file component: "Readme", not the file name.
    Copy: { directory: "INSTALLFOLDER", feature: "Main", duplicateFiles: [{ file: "hello.txt", name: "copy.txt" }] },
  },
});
