// expect: KOMPOU1220
// A dialog of your own (raw tables) whose first control is created hidden.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Warn", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{8E3C1F0A-6B2D-4E9A-A1C7-3F5B9D2E4C61}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Warn" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  ui: { dialogs: "simple" },
  tables: {
    Dialog: [{ Dialog: "TestDlg", HCentering: 50, VCentering: 50, Width: 370, Height: 270, Attributes: 3, Title: "Test", Control_First: "Hidden" }],
    Control: [
      { Dialog_: "TestDlg", Control: "Hidden", Type: "PushButton", X: 20, Y: 20, Width: 56, Height: 17, Attributes: 2, Text: "Hidden", Control_Next: "Shown" },
      { Dialog_: "TestDlg", Control: "Shown", Type: "PushButton", X: 20, Y: 60, Width: 56, Height: 17, Attributes: 3, Text: "Shown", Control_Next: "Hidden" },
      // Created after the button it covers (KOMPOU1221, tests/warn/ui-bitmap-over-control.ts).
      { Dialog_: "TestDlg", Control: "Picture", Type: "Bitmap", X: 0, Y: 50, Width: 370, Height: 40, Attributes: 1, Text: "KompouUIBanner" },
    ],
  },
});
