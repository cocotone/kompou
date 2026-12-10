// "folder": welcome -> license -> destination folder (with a Browse dialog) -> ready.
import { defineProduct } from "kompou";
import { layout, product } from "./_shared";

export default defineProduct({
  product: product("folder", "{E2F8F390-04B4-4659-A891-8FB2EB2143FF}"),
  ...layout("Kompou Showcase Folder"),
  ui: {
    dialogs: "folder",
    license: "assets/LICENSE.rtf",
    installDirectory: "INSTALLFOLDER",
    launch: { file: "README", text: "&View the README", checked: false },
    exitText: "The README is in the folder you chose.",
  },
});
