// expect: KOMPOU1221
// A bitmap created after a button that it lies on top of.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Warn", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{3A7D2C94-1E5F-4B8A-9C6D-7E2F1A0B5C38}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Warn" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  ui: { dialogs: "simple" },
  tables: {
    Dialog: [{ Dialog: "TestDlg", HCentering: 50, VCentering: 50, Width: 370, Height: 270, Attributes: 3, Title: "Test", Control_First: "Hidden" }],
    Control: [
      { Dialog_: "TestDlg", Control: "Hidden", Type: "PushButton", X: 20, Y: 20, Width: 56, Height: 17, Attributes: 3, Text: "Hidden", Control_Next: "Shown" },
      { Dialog_: "TestDlg", Control: "Shown", Type: "PushButton", X: 20, Y: 60, Width: 56, Height: 17, Attributes: 3, Text: "Shown", Control_Next: "Hidden" },
      // Created after the button it covers: KOMPOU1221 as well.
      { Dialog_: "TestDlg", Control: "Picture", Type: "Bitmap", X: 0, Y: 50, Width: 370, Height: 40, Attributes: 1, Text: "KompouUIBanner" },
    ],
  },
});
