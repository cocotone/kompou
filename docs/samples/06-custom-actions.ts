// JavaScript custom actions (prefer standard tables when one fits: `kompou build` lints this).
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "Sample Custom Actions",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{A89678FF-B23B-4E38-AAEB-D901E35FD713}",
    scope: "perUser",
  },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Custom Actions" } },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "payload/app.txt" },
  },
  customActions: {
    // Immediate: can read and set properties.
    Detect: { script: "ca/detect.ts", sequence: { after: "CostFinalize" } },
    // Rollback first, then the deferred action it undoes.
    NoteRollback: {
      script: "ca/note.ts",
      execute: "rollback",
      data: "[INSTALLFOLDER]",
      sequence: { after: "InstallFiles", condition: "NOT REMOVE" },
    },
    // Deferred: only sees `session.data` (CustomActionData).
    Note: {
      script: "ca/note.ts",
      execute: "deferred",
      data: "[INSTALLFOLDER]",
      sequence: { after: "NoteRollback", condition: "NOT REMOVE" },
    },
  },
});
