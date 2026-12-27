// expect: KOMPOU1812 KOMPOU1817
// Built with --target rpm (tests/linux/LinuxTests.cmake): no license, and a dependency as Debian writes it.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{C2E8415D-93B7-4A06-8F1C-7D5E20B9A364}" },
  directories: { INSTALLFOLDER: { parent: "LinuxOptFolder", name: "kompou-fail" } },
  features: { Main: { title: "Main" } },
  components: { File: { directory: "INSTALLFOLDER", feature: "Main", file: "../../fixtures/hello.txt" } },
  linux: { packageName: "kompou-fail", maintainer: "Kompou <kompou@example.com>", rpm: { requires: ["glibc (>= 2.17)"] } } as never,
});
