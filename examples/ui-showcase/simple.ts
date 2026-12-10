// "simple": one page with the license and an Install button, then progress and finish.
import { defineProduct } from "kompou";
import { layout, product } from "./_shared";

export default defineProduct({
  product: product("simple", "{04756D93-8AC3-44CC-BD82-5B3846788D98}"),
  ...layout("Kompou Showcase Simple"),
  ui: {
    dialogs: "simple",
    license: "assets/LICENSE.rtf",
    launch: { file: "README", text: "&View the README" },
  },
});
