// expect: KOMPOU1718 KOMPOU1719
// Built with --target pkg (tests/macos/PkgTests.cmake): what is installed differs between the languages of the package, and so
// does the type of a page. The texts are in strings/.
import { defineProduct, loc } from "kompou";
export default defineProduct({
  product: { name: loc("ProductName"), manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{6C0E2B7D-91A4-4F3E-8D25-0B7A6E4C1F96}" },
  directories: { INSTALLFOLDER: { parent: "MacApplicationSupportFolder", name: loc("FolderName") } },
  features: { Main: { title: "Main" } },
  components: { File: { directory: "INSTALLFOLDER", feature: "Main", file: "../../fixtures/hello.txt" } },
  macos: { pkg: { identifier: "com.example.kompou.fail", cultures: ["en-US", "ja-JP"], readme: loc("Readme") } },
});
