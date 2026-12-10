// expect: KOMPOU1215.*do not fit
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  ui: {
    dialogs: "folder",
    pages: {
      FormDlg: {
        title: "Form",
        controls: [
          { type: "edit", property: "A", label: "A:" },
          { type: "edit", property: "B", label: "B:" },
          { type: "edit", property: "C", label: "C:" },
          { type: "edit", property: "D", label: "D:" },
          { type: "edit", property: "E", label: "E:" },
          { type: "edit", property: "F", label: "F:" },
        ],
      },
    },
  },
});
