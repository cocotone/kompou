// Definition keys that no sample uses: component, file, registry, shortcut, environment, service,
// .ini, file association, COM class, type library and file copy settings (see keys-product.ts).
// The class server and the type library are placeholder files: only the tables are checked.
import { defineProduct, env } from "kompou";

const bin = env("SAMPLE_BIN_DIR", "bin");
const key = "Software\Kompou tests\Keys Components";

export default defineProduct({
  product: { name: "Keys Components", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{7C2E5A91-0B3D-4F6E-8A17-29D4C6B8E311}" },
  icons: { "keys.ico": "../../src/res/kompou.ico" },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Keys Components" },
  },
  features: { Main: {}, Extra: { level: 1000 } },
  components: {
    Service: {
      directory: "INSTALLFOLDER",
      features: ["Main", "Extra"],
      win64: true,
      file: `${bin}/sample-service.exe`,
      services: [
        {
          id: "KeysService",
          name: "KompouKeysService",
          displayName: "Kompou Keys Service",
          type: "ownProcess",
          start: "demand",
          errorControl: "ignore",
          vital: false,
          interactive: false,
          account: "NT AUTHORITY\LocalService",
          password: "[KEYS_SERVICE_PASSWORD]",
          arguments: "--keys",
          dependencies: ["RpcSs"],
          startOn: "none",
          stopOn: "uninstall",
          removeOn: "uninstall",
          wait: false,
        },
      ],
      shortcuts: [
        {
          id: "KeysShortcut",
          directory: "INSTALLFOLDER",
          name: "Keys Service",
          shortName: "KEYSSVC",
          target: "[#Service]",
          arguments: "--console",
          icon: "keys.ico",
          iconIndex: 0,
          show: "minimized",
        },
      ],
      classes: [{ clsid: "{7C2E5A91-0B3D-4F6E-8A17-29D4C6B8E313}", context: "localServer32", description: "Kompou keys server", argument: "/automation" }],
      extensions: [{ extension: "keys", progId: "Kompou.Keys", description: "Kompou keys file", icon: "keys.ico", iconIndex: 0 }],
      iniFiles: [{ id: "KeysIni", file: "keys.ini", section: "Service", key: "Port", value: "8080" }],
      duplicateFiles: [{ id: "KeysCopy", file: "Service", name: "keys-copy.exe", shortName: "KEYSCOPY.EXE" }],
      moveFiles: [{ id: "KeysMove", sourceFolder: "INSTALLFOLDER", sourceName: "old.log", destFolder: "INSTALLFOLDER", destName: "previous.log" }],
      removeFiles: [{ id: "KeysLogs", directory: "INSTALLFOLDER", name: "*.log", on: "uninstall" }],
      environment: [{ id: "KeysPath", name: "KOMPOU_KEYS", value: "[INSTALLFOLDER]", system: true, removeOnUninstall: true }],
      removeRegistry: [{ id: "KeysOld", root: "HKLM", key: key + "\Old", name: "Stale" }],
      registry: [{ id: "KeysVersion", root: "HKLM", key, name: "Version", value: "1.0.0" }],
    },
    Server: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: { source: "../fixtures/hello.txt", name: "keys-server.dll", shortName: "KEYSSRV.DLL", vital: false, hidden: true, system: true },
      classes: [
        {
          clsid: "{7C2E5A91-0B3D-4F6E-8A17-29D4C6B8E312}",
          description: "Kompou keys class",
          threadingModel: "both",
          icon: "keys.ico",
          iconIndex: 0,
        },
      ],
    },
    TypeLibrary: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../../docs/samples/payload/typelib/kompou-sample.tlb",
      typeLibs: [{ libId: "{58525714-16CE-4CB2-862B-243D75498D1E}", version: "1.0", language: 1033, helpDirectory: "INSTALLFOLDER" }],
    },
  },
});
