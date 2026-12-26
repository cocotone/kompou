// The keys of createKey after an uninstallation: which of them kompou inspect says are deleted (inspect.created-keys).
// Windows Installer deletes a key that is empty once it has removed a value of it or of a key below it.
import { defineProduct } from "kompou";

const key = (name: string) => "Software\\Kompou tests\\Created Keys\\" + name;
const create = (name: string) => ({ root: "HKLM", key: key(name), type: "createKey" }) as const;
const value = (name: string) => ({ root: "HKLM", key: key(name), name: "Value", value: "1", keyPath: true }) as const;

export default defineProduct({
  product: { name: "Created Keys", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{3D0A6C5E-91B7-4E0C-8F43-6B2D7A15C9E4}" },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Created Keys" },
    FOLDER32: { parent: "ProgramFilesFolder", name: "Created Keys (32-bit)" },
  },
  features: { Main: {} },
  components: {
    // Deleted: the package has a value in the key, or below it (in another component).
    WithValue: { directory: "INSTALLFOLDER", feature: "Main", registry: [create("A value"), value("A value")] },
    Below: { directory: "INSTALLFOLDER", feature: "Main", registry: [value("B below\\Sub")] },
    // Not deleted: no value at all, only in a key with a longer name, only in the 32-bit view, only in a permanent component.
    Created: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../fixtures/hello.txt",
      registry: [create("B below"), create("C none"), create("D name"), create("E view"), create("F permanent")],
    },
    LongerName: { directory: "INSTALLFOLDER", feature: "Main", registry: [value("D name 2")] },
    View32: { directory: "FOLDER32", feature: "Main", registry: [value("E view")] },
    Permanent: { directory: "INSTALLFOLDER", feature: "Main", permanent: true, registry: [value("F permanent")] },
  },
});
