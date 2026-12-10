// "scope": welcome -> license -> who uses it (only me / everyone) -> folder -> custom setup -> ready.
// A dual-purpose package: per-user by default (no UAC prompt); choosing "everyone" installs per-machine
// and shows the UAC shield on the Install button.
import { defineProduct } from "kompou";
import { layout, product } from "./_shared";

export default defineProduct({
  product: { ...product("scope", "{A829DAA6-4594-4547-AD95-D57539B50554}"), scope: "perUserOrMachine" },
  ...layout("Kompou Showcase Scope"),
  ui: { dialogs: "scope", license: "assets/LICENSE.rtf", launch: { file: "README", text: "&View the README" } },
});
