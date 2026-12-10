// expect: KOMPOU1222
// A text longer than its control: one line for a long sentence.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Warn", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{5D0B5C7E-2A7B-4C55-9C35-0E6F4D1A7B21}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Warn" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  ui: {
    dialogs: "folder",
    pages: {
      NoteDlg: {
        title: "Note",
        controls: [
          {
            type: "text",
            lines: 1,
            text: "This sentence is much too long for a single line of the page, so the end of it would be cut off with dots.",
          },
        ],
      },
    },
  },
});
