// Definition keys that no sample uses: script custom action settings and where they are scheduled
// (see keys-product.ts).
import { defineProduct } from "kompou";

export default defineProduct({
  product: { name: "Keys Actions", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{7C2E5A91-0B3D-4F6E-8A17-29D4C6B8E331}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Keys Actions" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  customActions: {
    // In both UI and execute sequences, at a number of its own in the UI sequence.
    KeysDetect: {
      script: "../../docs/samples/ca/detect.ts",
      ignoreResult: true,
      sequence: [
        { table: "InstallUISequence", sequence: 1010 },
        { table: "InstallExecuteSequence", before: "CostFinalize" },
      ],
    },
    KeysNoteRollback: {
      script: "../../docs/samples/ca/note.ts",
      execute: "rollback",
      impersonate: false,
      data: "[INSTALLFOLDER]",
      hideData: true,
      sequence: { table: "InstallExecuteSequence", after: "InstallFiles", condition: "NOT REMOVE" },
    },
    KeysNote: {
      script: "../../docs/samples/ca/note.ts",
      execute: "deferred",
      impersonate: false,
      data: "[INSTALLFOLDER]",
      hideData: true,
      sequence: { after: "KeysNoteRollback", condition: "NOT REMOVE" },
    },
  },
});
