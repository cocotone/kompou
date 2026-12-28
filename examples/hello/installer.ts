import { defineProduct, target } from "kompou";

// The smallest useful package, for Windows, macOS and Linux: one file into Program Files, into
// /Library/Application Support, or into /opt.
//   kompou build examples/hello/installer.ts --validate      a .msi (--validate works on Windows only)
//   kompou build examples/hello/installer.ts --target pkg    a .pkg and its uninstaller
//   kompou build examples/hello/installer.ts --target dmg    a disk image with both
//   kompou build examples/hello/installer.ts --target deb    a .deb for Debian and Ubuntu (experimental)
//   kompou build examples/hello/installer.ts --target rpm    an .rpm for Fedora, RHEL and openSUSE (experimental)
// The last two need a kompou with the Linux targets (docs/linux.md).
const mac = target() === "pkg" || target() === "dmg";
const linux = target() === "deb" || target() === "rpm";

export default defineProduct({
  product: {
    name: "Kompou Hello",
    manufacturer: "Kompou examples",
    version: "1.0.0",
    upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}",
  },
  directories: {
    INSTALLFOLDER: {
      parent: linux ? "LinuxOptFolder" : mac ? "MacApplicationSupportFolder" : "ProgramFiles64Folder",
      name: linux ? "kompou-hello" : "Kompou Hello",
    },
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
  // Read by the Linux targets only.
  linux: {
    packageName: "kompou-hello",
    maintainer: "Kompou examples <kompou@example.com>",
    rpm: { license: "MIT" },
  },
});
