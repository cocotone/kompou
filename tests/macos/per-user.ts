// A package for one user (product.scope "perUser"), as a .pkg (tests/CMakeLists.txt, macos.per-user): the
// installer offers only the home folder, so MacApplicationSupportFolder is ~/Library/Application Support
// and the package installs without root (auth "none"). The macOS job of .github/workflows/macos-pkg.yml
// installs it with `installer -target CurrentUserHomeDirectory`.
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "Kompou Per User",
    manufacturer: "Kompou tests",
    version: "2.0.0",
    upgradeCode: "{8C4D2E6F-1A3B-4C5D-8E7F-9A0B1C2D3E4F}",
    scope: "perUser",
  },
  directories: {
    INSTALLFOLDER: { parent: "MacApplicationSupportFolder", name: "Kompou Per User" },
  },
  features: { Main: { title: "Kompou Per User" } },
  components: {
    Readme: { directory: "INSTALLFOLDER", feature: "Main", files: [{ source: "../fixtures/hello.txt", keyPath: true }] },
  },
  macos: { pkg: { identifier: "com.example.kompou.peruser", minimumSystemVersion: "11.0" } },
});
