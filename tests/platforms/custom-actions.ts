// A package with script custom actions for the platform in KOMPOU_TEST_PLATFORM (x64, x86 or arm64).
// tests/CMakeLists.txt builds it for every CA host embedded in kompou.exe, so the x86 and arm64
// hosts (built by the x86 / arm64 presets) are exercised as well.
import { defineProduct, env } from "kompou";

const platform = env("KOMPOU_TEST_PLATFORM", "x64") as "x64" | "x86" | "arm64";

export default defineProduct({
  product: {
    name: `Kompou platform test (${platform})`,
    manufacturer: "Kompou tests",
    version: "1.0.0",
    upgradeCode: "{5E0C64C1-8C3B-4F7A-9E53-1C2D7B0A6F14}",
    scope: "perUser",
    platform,
  },
  directories: {
    INSTALLFOLDER: {
      parent: platform === "x86" ? "ProgramFilesFolder" : "ProgramFiles64Folder",
      name: "Kompou platform test",
    },
  },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" },
  },
  customActions: {
    Detect: { script: "../../docs/samples/ca/detect.ts", sequence: { after: "CostFinalize" } },
    NoteRollback: {
      script: "../../docs/samples/ca/note.ts",
      execute: "rollback",
      data: "[INSTALLFOLDER]",
      sequence: { after: "InstallFiles", condition: "NOT REMOVE" },
    },
    Note: {
      script: "../../docs/samples/ca/note.ts",
      execute: "deferred",
      data: "[INSTALLFOLDER]",
      sequence: { after: "NoteRollback", condition: "NOT REMOVE" },
    },
  },
});
