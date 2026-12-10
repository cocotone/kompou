// Recipe: an in-process COM server (a .dll) that other programs create by CLSID or ProgId.
//
// - Windows Installer writes the registration (Class and ProgId tables): CLSID\{...}\InprocServer32
//   with the threading model, the versioned and the version-independent ProgId. Repair restores it,
//   uninstall removes it. Do not call DllRegisterServer (self-registration) from the package.
// - An x64 package registers the class for 64-bit programs. 32-bit programs need the 32-bit DLL in
//   an x86 package (product.platform "x86"), or both DLLs in two components of one x64 package:
//   the 32-bit one in ProgramFilesFolder with `win64: false`.
// - The DLL has a version resource, so an upgrade replaces it only by a newer version.
//
// The DLL is the test suite's sample-com-server.dll (tests/fixtures/com):
//   set SAMPLE_BIN_DIR=C:\src\kompou\build\x64\tests\Release
import { defineProduct, env } from "kompou";

const bin = env("SAMPLE_BIN_DIR", "bin");

export default defineProduct({
  product: {
    name: "Cookbook COM Server",
    manufacturer: "Kompou cookbook",
    version: "1.0.0",
    upgradeCode: "{9A3E5C17-4B8D-4F26-A1C0-7D2B6E8F4A95}",
  },
  majorUpgrade: { downgradeErrorMessage: "A newer version of [ProductName] is already installed." },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Cookbook COM Server" } },
  features: { Main: {} },
  components: {
    // The DLL is the component's key path; the class is registered with it.
    Server: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: `${bin}/sample-com-server.dll`,
      classes: [
        {
          clsid: "{6E0F2B4A-93D1-4C57-8A2E-5B1D7C3F9E60}",
          context: "inprocServer32",
          threadingModel: "both",
          description: "Kompou cookbook greeter",
          progId: "KompouCookbook.Greeter.1",
          versionIndependentProgId: "KompouCookbook.Greeter",
        },
      ],
    },
    Readme: { directory: "INSTALLFOLDER", feature: "Main", file: "../samples/payload/readme.txt" },
  },
});
