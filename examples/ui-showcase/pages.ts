// ui.pages: two pages of our own in the "setupType" wizard.
//   welcome -> license -> edition (after the license) -> setup type -> [feature tree] -> connection -> ready
// The connection page has no `after`, so it comes in front of the ready page; Typical and Complete
// skip the feature tree and go to it directly. The values end up in the registry.
import { defineProduct } from "kompou";
import { layout, product } from "./_shared";

const shared = layout("Kompou Showcase Pages");
const KEY = "Software\\Kompou examples\\UI Showcase (pages)";

export default defineProduct({
  product: product("pages", "{6C0E7E0B-3B0E-4F4B-9D4E-2B8E5A51C0A7}"),
  ...shared,
  components: {
    ...shared.components,
    Settings: {
      directory: "INSTALLFOLDER",
      feature: "Core",
      registry: [
        { root: "HKMU", key: KEY, name: "Edition", value: "[EDITION]", keyPath: true },
        { root: "HKMU", key: KEY, name: "Region", value: "[REGION]" },
        { root: "HKMU", key: KEY, name: "Server", value: "[SERVER]" },
        { root: "HKMU", key: KEY, name: "UseTls", value: "[USETLS]" },
      ],
    },
  },
  ui: {
    dialogs: "setupType",
    license: "assets/LICENSE.rtf",
    pages: {
      EditionDlg: {
        after: "LicenseDlg",
        title: "Edition",
        description: "Pick the edition and the region you work in.",
        controls: [
          {
            type: "radioButtons",
            property: "EDITION",
            value: "standard",
            choices: [
              { value: "standard", text: "&Standard: for one person" },
              { value: "team", text: "&Team: shared settings for a group" },
            ],
          },
          {
            type: "comboBox",
            property: "REGION",
            label: "&Region:",
            choices: [
              { value: "eu", text: "Europe" },
              { value: "us", text: "North America" },
              { value: "ap", text: "Asia Pacific" },
            ],
          },
        ],
      },
      ConnectionDlg: {
        title: "Connection",
        description: "Where [ProductName] gets its data from.",
        nextCondition: 'SERVER <> ""',
        controls: [
          { type: "text", text: "Enter the name of the server. You can change it later in the settings." },
          { type: "edit", property: "SERVER", label: "&Server name:", value: "data.example.com", maxLength: 253 },
          { type: "edit", property: "APIKEY", label: "&API key (optional):", password: true },
          { type: "checkBox", property: "USETLS", text: "&Use an encrypted connection (TLS)", checked: true },
        ],
      },
    },
  },
});
