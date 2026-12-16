// A volume name that the disk image cannot hold (KOMPOU4106): built with --target dmg (tests/CMakeLists.txt).
// Names on the volume have at most 255 UTF-16 code units; this one has 256.
import { defineProduct } from "kompou";
export default defineProduct({
  product: {
    name: "Long Name",
    manufacturer: "Kompou tests",
    version: "1.0.0",
    upgradeCode: "{0B5E8C3A-2F71-4D96-A8E4-5C19D7B2F603}",
  },
  directories: { INSTALLFOLDER: { parent: "MacApplicationSupportFolder", name: "Long Name" } },
  features: { Main: { title: "Main" } },
  components: { Readme: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  macos: {
    pkg: { identifier: "com.example.kompou.longname" },
    dmg: { volumeName: "V".repeat(256) },
  },
});
