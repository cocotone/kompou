// Shared by shared-product-a.ts and shared-product-b.ts (files starting with "_" are modules, not
// packages). Both products install the same component: same GUID, same folder, same files.
// Windows Installer counts the products that use it and removes it with the last one.
//
// Rules for a shared component:
// - A fixed `guid`, used by every product that installs the component. A derived GUID would
//   depend on each product's upgradeCode (KOMPOU1046 warns when sharedDllRefCount is set without one).
// - The same folder in every product (here CommonFiles64Folder\Kompou cookbook\Shared), so the
//   key path is the same file.
// - Never change the component's files incompatibly under the same GUID: add a new component
//   (new GUID, new folder or file name) instead.
import type { ComponentSpec } from "kompou";

export const sharedDirectories = {
  VENDORCOMMON: { parent: "CommonFiles64Folder", name: "Kompou cookbook" },
  SHAREDFOLDER: { parent: "VENDORCOMMON", name: "Shared" },
} as const;

export function sharedRuntime<F extends string>(feature: F): ComponentSpec<"SHAREDFOLDER", F> {
  return {
    directory: "SHAREDFOLDER",
    feature,
    guid: "{5B8E1F3A-7C2D-4A96-B0E4-3D9F6A1C8B27}",
    // Also counts installs made by older setups that did not use Windows Installer.
    sharedDllRefCount: true,
    file: "../samples/payload/readme.txt",
  };
}
