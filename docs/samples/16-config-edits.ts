// Edits of XML and JSON configuration files: values that depend on the target machine, such as
// folders and a port given on the command line (msiexec /i 16-config-edits.msi PORT=9000).
// Applied after the files are installed, rolled back if the installation fails, undone on uninstall.
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "Sample Config Edits",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{6E0C2B8A-3F4D-4A51-9C7E-58B1D2A9F630}",
    scope: "perUser",
  },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Config Edits" } },
  properties: { PORT: "8080" },
  features: { Main: {} },
  components: {
    Config: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      files: [
        { source: "payload/config/app.config", id: "AppConfig", keyPath: true },
        { source: "payload/config/appsettings.json", id: "AppSettings" },
      ],
      configEdits: [
        // XML: XPath; the add element with key "DataFolder" is created.
        { file: "[#AppConfig]", path: "/configuration/appSettings/add[@key='Port']/@value", value: "[PORT]" },
        { file: "[#AppConfig]", path: "/configuration/appSettings/add[@key='DataFolder']/@value", value: "[INSTALLFOLDER]data" },
        // JSON: JSON pointer; "Port" is written as a number.
        { file: "[#AppSettings]", path: "/Logging/LogLevel/Default", value: "Information" },
        { file: "[#AppSettings]", path: "/DataFolder", value: "[INSTALLFOLDER]data" },
        { file: "[#AppSettings]", path: "/Port", value: "[PORT]", type: "number" },
      ],
    },
  },
});
