// Checks a package tarball downloaded with `npm pack` against the version and SHA-512 integrity that
// package-lock.json pins, so that a release ships only the esbuild.exe this repository was
// tested with (tools/resolve-esbuild.bat).
//
//   node tools/verify-npm-tarball.mjs <package> <version> <tarball>
//   e.g. node tools/verify-npm-tarball.mjs @esbuild/win32-arm64 0.28.2 build\esbuild\...\x.tgz
//
// Exit code 0 when it matches, 1 otherwise.
import { readFileSync } from "node:fs";
import { createHash } from "node:crypto";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

const [name, version, tarball] = process.argv.slice(2);
if (!name || !version || !tarball) {
  console.error("usage: node tools/verify-npm-tarball.mjs <package> <version> <tarball>");
  process.exit(1);
}
const root = join(dirname(fileURLToPath(import.meta.url)), "..");
const lock = JSON.parse(readFileSync(join(root, "package-lock.json"), "utf8"));
const entry = lock.packages?.[`node_modules/${name}`];
if (!entry) {
  console.error(`verify-npm-tarball: ${name} is not in package-lock.json`);
  process.exit(1);
}
if (entry.version !== version) {
  console.error(`verify-npm-tarball: package-lock.json pins ${name} ${entry.version}, not ${version}`);
  process.exit(1);
}
const [algorithm, expected] = String(entry.integrity).split("-", 2);
if (algorithm !== "sha512" || !expected) {
  console.error(`verify-npm-tarball: no sha512 integrity for ${name} in package-lock.json`);
  process.exit(1);
}
const actual = createHash("sha512").update(readFileSync(tarball)).digest("base64");
if (actual !== expected) {
  console.error(`verify-npm-tarball: ${tarball} does not match the integrity of ${name}@${version} in package-lock.json`);
  process.exit(1);
}
console.error(`verify-npm-tarball: ${name}@${version} matches package-lock.json`);
