// expect: KOMPOU1600 KOMPOU1603 KOMPOU1611 KOMPOU1621 KOMPOU1623 KOMPOU1624
// Firewall rules, configuration edits and scheduled tasks with values Windows cannot use.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: {
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../fixtures/hello.txt",
      firewall: [
        { id: "bad id", name: "App", port: 8080 }, // KOMPOU1600
        { name: "Any", port: 8080, protocol: "any" }, // KOMPOU1603: a port needs tcp or udp
      ],
      configEdits: [{ file: "[INSTALLFOLDER]app.json", path: "/Logging", type: "json", value: "{not json" }], // KOMPOU1611
      scheduledTasks: [
        { name: "Never", program: "[#App]", triggers: [] }, // KOMPOU1621
        { name: "Repeat", program: "[#App]", triggers: [{ daily: { at: "03:00", repeat: "hourly" } }] }, // KOMPOU1623
        { name: "Every", program: "[#App]", triggers: [{ daily: { at: "03:00", every: 0 } }] }, // KOMPOU1624
      ],
    },
  },
});
