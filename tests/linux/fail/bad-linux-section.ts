// expect: KOMPOU1800 KOMPOU1803 KOMPOU1812
// Built with --target deb (tests/linux/LinuxTests.cmake): no package name and no maintainer, and two packages in one dependency.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{5B9A2C70-1E3D-4F86-B7C4-D0A6F81E2935}" },
  directories: { INSTALLFOLDER: { parent: "LinuxOptFolder", name: "kompou-fail" } },
  features: { Main: { title: "Main" } },
  components: { File: { directory: "INSTALLFOLDER", feature: "Main", file: "../../fixtures/hello.txt" } },
  linux: { deb: { depends: ["libc6, libm6"] } },
});
