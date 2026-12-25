// The npm packages inside kompou-gui's page, for the SBOM (tools/make-sbom.mjs, and
// porting/common/tools/third-party.mjs for macOS): the lists in the headers of src/gui/web/codemirror.js (the code
// editor) and typescript.js (its completion), which tools/bundle-codemirror.mjs and tools/bundle-typescript.mjs write,
// with what package-lock.json pins for each (version, license, download location, SHA-512). Throws when a list is
// missing or does not match the lock file.
import { readFileSync } from "node:fs";
import { join } from "node:path";

export const codemirrorLicenseFile = (root) => join(root, "third_party", "licenses", "CodeMirror.txt");

export const typescriptLicenseFile = (root) => join(root, "third_party", "licenses", "TypeScript.txt");

export const codemirrorPackages = (root) => bundledPackages(root, "codemirror");
export const typescriptPackages = (root) => bundledPackages(root, "typescript");

function bundledPackages(root, bundled) {
  const file = `src/gui/web/${bundled}.js`;
  const tool = `tools/bundle-${bundled}.mjs`;
  const bundle = join(root, file);
  const header = readFileSync(bundle, "utf8").split("\n", 4).join("\n");
  const listed = (header.match(/^\/\/ Packages: (.+)$/m) || [])[1];
  if (!listed) throw new Error(`${bundle}: no "// Packages:" line (run node ${tool})`);
  const lock = JSON.parse(readFileSync(join(root, "package-lock.json"), "utf8"));
  return listed.trim().split(/\s+/).map((entry) => {
    const at = entry.lastIndexOf("@");
    const name = entry.slice(0, at);
    const version = entry.slice(at + 1);
    const locked = lock.packages?.[`node_modules/${name}`];
    if (!locked) throw new Error(`${name} (${file}) is not in package-lock.json`);
    if (locked.version !== version)
      throw new Error(`${file} has ${name} ${version}, package-lock.json ${locked.version} (run node ${tool})`);
    return {
      name,
      version,
      license: locked.license,
      resolved: locked.resolved,
      sha512: Buffer.from(String(locked.integrity).replace(/^sha512-/, ""), "base64").toString("hex"),
      purl: `pkg:npm/${name.replace("@", "%40")}@${version}`,
    };
  });
}
