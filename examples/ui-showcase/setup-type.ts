// "setupType": welcome -> license -> setup type (Typical / Custom / Complete) -> [custom setup] -> ready.
// Typical installs the features with level <= INSTALLLEVEL (1); Samples (level 2) needs Complete or Custom.
import { defineProduct } from "kompou";
import { layout, product } from "./_shared";

export default defineProduct({
  product: product("setupType", "{A8C30581-E634-4A37-BF6E-C95BCADE90FF}"),
  ...layout("Kompou Showcase SetupType"),
  ui: { dialogs: "setupType", license: "assets/LICENSE.rtf", launch: { file: "README", text: "&View the README" } },
});
