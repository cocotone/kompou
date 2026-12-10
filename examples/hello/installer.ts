import { defineProduct } from "kompou";

// The smallest useful package: one file into Program Files.
//   kompou build examples/hello/installer.ts --validate
export default defineProduct({
  product: {
    name: "Kompou Hello",
    manufacturer: "Kompou examples",
    version: "1.0.0",
    upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}",
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Kompou Hello" },
  },
  features: {
    Main: { title: "Kompou Hello" },
  },
  components: {
    HelloTxt: { directory: "INSTALLFOLDER", feature: "Main", file: "hello.txt" },
  },
});
