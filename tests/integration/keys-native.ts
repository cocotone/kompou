// Definition keys that no sample uses: firewall rules, configuration edits, scheduled tasks and
// closeApplications (see keys-product.ts).
import { defineProduct, env } from "kompou";

const bin = env("SAMPLE_BIN_DIR", "bin");

export default defineProduct({
  product: { name: "Keys Native", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{7C2E5A91-0B3D-4F6E-8A17-29D4C6B8E321}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Keys Native" } },
  features: { Main: {} },
  components: {
    Server: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      files: [
        { source: `${bin}/sample-service.exe`, id: "KeysExe", name: "keys-server.exe", keyPath: true },
        { source: "../../docs/samples/payload/config/app.config", id: "KeysConfig", name: "keys-server.exe.config" },
      ],
      firewall: [
        {
          id: "KeysBlock",
          name: "Kompou Keys Telemetry",
          program: "[#KeysExe]",
          port: 9000,
          protocol: "udp",
          direction: "out",
          action: "block",
          remoteAddresses: "LocalSubnet",
          group: "Kompou tests",
        },
      ],
      configEdits: [
        {
          id: "KeysEndpoint",
          file: "[#KeysConfig]",
          format: "xml",
          path: "/configuration/appSettings/k:add[@key='Port']/@value",
          namespaces: { k: "urn:kompou:keys" },
          value: "9000",
          onUninstall: "keep",
        },
      ],
      scheduledTasks: [
        {
          id: "KeysTask",
          name: "Keys Maintenance",
          program: "[#KeysExe]",
          workingDirectory: "[INSTALLFOLDER]",
          highest: true,
          enabled: false,
          hidden: true,
          runOnBattery: true,
          startWhenAvailable: true,
          triggers: [
            { daily: { at: "02:00", every: 2, repeat: "PT6H" } },
            { weekly: { at: "04:30", days: ["monday", "thursday"], repeat: "PT12H" } },
            { boot: { delay: "PT5M" } },
          ],
        },
      ],
    },
  },
  closeApplications: { Server: { target: "keys-server.exe", condition: "NOT REMOVE" } },
});
