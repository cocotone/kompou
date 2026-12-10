// The npm packages inside kompou-gui's code editor, for the SBOM (tools/make-sbom.mjs, and
// porting/common/tools/third-party.mjs for macOS): the list in the header of src/gui/web/codemirror.js, which
// tools/bundle-codemirror.mjs writes, with what package-lock.json pins for each (version, license, download
// location, SHA-512). Throws when the list is missing or does not match the lock file.
import { readFileSync } from "node:fs";
import { join } from "node:path";

export const codemirrorLicenseFile = (root) => join(root, "third_party", "licenses", "CodeMirror.txt");

export function codemirrorPackages(root) {
  const bundle = join(root, "src", "gui", "web", "codemirror.js");
  const header = readFileSync(bundle, "utf8").split("\n", 4).join("\n");
  const listed = (header.match(/^\/\/ Packages: (.+)$/m) || [])[1];
  if (!listed) throw new Error(`${bundle}: no "// Packages:" line (run node tools/bundle-codemirror.mjs)`);
  const lock = JSON.parse(readFileSync(join(root, "package-lock.json"), "utf8"));
  return listed.trim().split(/\s+/).map((entry) => {
    const at = entry.lastIndexOf("@");
    const name = entry.slice(0, at);
    const version = entry.slice(at + 1);
    const locked = lock.packages?.[`node_modules/${name}`];
    if (!locked) throw new Error(`${name} (src/gui/web/codemirror.js) is not in package-lock.json`);
    if (locked.version !== version)
      throw new Error(`src/gui/web/codemirror.js has ${name} ${version}, package-lock.json ${locked.version} (run node tools/bundle-codemirror.mjs)`);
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
