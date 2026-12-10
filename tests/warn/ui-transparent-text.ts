// expect: KOMPOU1223
// A transparent text over a bitmap without a colour of its own: invisible with a contrast theme.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Warn", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{5C2E8A17-9B3D-4F60-A1E4-2D7B9C8F0A63}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Warn" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  ui: { dialogs: "simple" },
  tables: {
    Dialog: [{ Dialog: "TestDlg", HCentering: 50, VCentering: 50, Width: 370, Height: 270, Attributes: 3, Title: "Test", Control_First: "OK" }],
    Control: [
      { Dialog_: "TestDlg", Control: "Picture", Type: "Bitmap", X: 0, Y: 0, Width: 370, Height: 44, Attributes: 1, Text: "KompouUIBanner" },
      // Transparent (0x10000) + visible, default style: KOMPOU1223.
      { Dialog_: "TestDlg", Control: "Heading", Type: "Text", X: 15, Y: 6, Width: 280, Height: 15, Attributes: 65537, Text: "Heading" },
      // Its own colour: no warning.
      { Dialog_: "TestDlg", Control: "Colored", Type: "Text", X: 15, Y: 23, Width: 280, Height: 15, Attributes: 65537, Text: "{\\KompouUI_Font_OnBitmap}Colored" },
      { Dialog_: "TestDlg", Control: "OK", Type: "PushButton", X: 300, Y: 243, Width: 56, Height: 17, Attributes: 3, Text: "OK" },
    ],
  },
});
