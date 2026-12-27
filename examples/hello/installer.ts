import { defineProduct, target } from "kompou";

// The smallest useful package, for Windows and macOS: one file into Program Files, or into
// /Library/Application Support.
//   kompou build examples/hello/installer.ts --validate      a .msi (--validate works on Windows only)
//   kompou build examples/hello/installer.ts --target pkg    a .pkg and its uninstaller
//   kompou build examples/hello/installer.ts --target dmg    a disk image with both
const mac = target() === "pkg" || target() === "dmg";

export default defineProduct({
  product: {
    name: "Kompou Hello",
    manufacturer: "Kompou examples",
    version: "1.0.0",
    upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}",
  },
  directories: {
    INSTALLFOLDER: { parent: mac ? "MacApplicationSupportFolder" : "ProgramFiles64Folder", name: "Kompou Hello" },
  },
  features: {
    Main: { title: "Kompou Hello" },
  },
  components: {
    HelloTxt: { directory: "INSTALLFOLDER", feature: "Main", file: "hello.txt" },
  },
  // Read by the macOS targets only.
  macos: {
    pkg: { identifier: "com.example.kompou.hello" },
  },
});
