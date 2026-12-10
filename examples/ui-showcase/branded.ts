// Branding: your own banner and background bitmaps, a different font and replaced texts,
// on top of the "folder" dialogs.
import { defineProduct } from "kompou";
import { layout, product } from "./_shared";

export default defineProduct({
  product: product("branded", "{63AEAB58-73A4-42CD-9457-95D70744AC02}"),
  ...layout("Kompou Showcase Branded"),
  ui: {
    dialogs: "folder",
    license: "assets/LICENSE.rtf",
    bannerBitmap: "assets/banner.bmp", // 493 x 58
    dialogBitmap: "assets/dialog.bmp", // 493 x 312, text starts 180 px from the left
    font: { face: "Segoe UI", size: 8 },
    strings: {
      WelcomeTitle: "Let's set up [ProductName]",
      WelcomeText: "This wizard installs a few sample files so you can see branded Kompou dialogs. Click Next to begin.",
      ExitTitle: "All done!",
    },
    exitText: "Thanks for trying the Kompou UI showcase.",
    launch: { file: "README", text: "&View the README" },
  },
});
