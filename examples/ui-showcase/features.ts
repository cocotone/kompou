// "features": welcome -> license -> custom setup (feature tree, disk usage, folder per feature) -> ready.
// The Tools feature has `configurableDirectory`, so its folder can be changed in the tree.
import { defineProduct } from "kompou";
import { layout, product } from "./_shared";

export default defineProduct({
  product: product("features", "{B364F81A-129E-4B68-A772-22E521813034}"),
  ...layout("Kompou Showcase Features"),
  ui: { dialogs: "features", license: "assets/LICENSE.rtf" },
});
