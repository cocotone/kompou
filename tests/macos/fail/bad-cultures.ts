// expect: KOMPOU0303 KOMPOU1717
// Built with --target pkg (tests/macos/PkgTests.cmake): macos.pkg.cultures with a name that is no culture, and one twice.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{6C0E2B7D-91A4-4F3E-8D25-0B7A6E4C1F95}" },
  features: { Main: { title: "Main" } },
  components: { File: { directory: "MacApplicationSupportFolder", feature: "Main", file: "../../fixtures/hello.txt" } },
  macos: { pkg: { identifier: "com.example.kompou.fail", cultures: ["en-US", "ja-JP", "xx-YY", "ja-JP"] } },
});
