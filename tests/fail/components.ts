// expect: KOMPOU1031 KOMPOU1033 KOMPOU1034 KOMPOU1036 KOMPOU1038 KOMPOU1039 KOMPOU1041 KOMPOU1042 KOMPOU1044 KOMPOU1100 KOMPOU1101
// Components that break the component rules.
import { defineProduct } from "kompou";
const reg = (name: string) => ({ key: "Software\\Kompou tests", name, value: "1" });
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}", platform: "x86" },
  directories: { INSTALLFOLDER: { parent: "ProgramFilesFolder", name: "Fail" } },
  features: { Main: {} },
  components: {
    "bad id": { directory: "INSTALLFOLDER", feature: "Main", registry: [reg("A")] }, // KOMPOU1031
    Nowhere: { directory: "Missing", feature: "Main", registry: [reg("B")] }, // KOMPOU1033
    Orphan: { directory: "INSTALLFOLDER", registry: [reg("C")] }, // KOMPOU1034
    TwoKeys: { directory: "INSTALLFOLDER", feature: "Main", registry: [{ ...reg("D"), keyPath: true }, { ...reg("E"), keyPath: true }] }, // KOMPOU1036
    NoKey: { directory: "INSTALLFOLDER", feature: "Main", registry: [reg("F"), reg("G")] }, // KOMPOU1038
    Wide: { directory: "INSTALLFOLDER", feature: "Main", win64: true, registry: [reg("H")] }, // KOMPOU1039: x86 package
    BadGuid: { directory: "INSTALLFOLDER", feature: "Main", guid: "not-a-guid", registry: [reg("I")] }, // KOMPOU1041
    SameGuid1: { directory: "INSTALLFOLDER", feature: "Main", guid: "{8E0C3C11-6F0B-4B1E-9C35-2D35A8F6B001}", registry: [reg("J")] },
    SameGuid2: { directory: "INSTALLFOLDER", feature: "Main", guid: "{8E0C3C11-6F0B-4B1E-9C35-2D35A8F6B001}", registry: [reg("K")] }, // KOMPOU1042
    BadFileName: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "../fixtures/hello.txt", name: "a:b.txt" } }, // KOMPOU1044
    BadFileId: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "../fixtures/hello.txt", id: "9file", name: "nine.txt" } }, // KOMPOU1100
    FileA: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "../fixtures/hello.txt", id: "same.txt", name: "a.txt" } },
    FileB: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "../fixtures/hello.txt", id: "same.txt", name: "b.txt" } }, // KOMPOU1101
  },
});
