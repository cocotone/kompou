// The lifecycle of one product, from a failed first installation to the last uninstallation, with
// the state checked after every step (tests/lifecycle/product.ts, two versions):
//
//   1. rollback   v1 with FAIL=1 fails and leaves nothing
//   2. install    v1
//   3. repair     a deleted file and a deleted registry value come back (msiexec /fomus)
//   4. change     ADDLOCAL=Extras adds extras.txt, REMOVE=Extras removes it again
//   5. rollback   the upgrade to v2 with FAIL=1 fails. When v2 removes v1 inside its own transaction
//                 (majorUpgrade.schedule afterInstallInitialize or later), v1 is left as it was;
//                 when it removes v1 before (afterInstallValidate, the default), v1 is gone too,
//                 nothing is left, and v1 is installed again for the next step
//   6. upgrade    v2 replaces v1
//   7. downgrade  v1 over v2 is refused, v2 stays
//   8. uninstall  v2, and nothing is left
//
//   node tests/smoke/lifecycle.mjs --v1 lifecycle-perUser-x64-1.0.0.msi --v2 lifecycle-perUser-x64-1.1.0.msi
//        [--properties 'MSIINSTALLPERUSER=""'] [--kompou build\x64\src\Release\kompou.exe] [--log-dir logs]
//
// --properties go to every installation (e.g. MSIINSTALLPERUSER="" for a per-machine installation of
// a perUserOrMachine package). Per-machine packages need an elevated prompt (CI runners are).
// kompou (default: kompou on PATH) reads the product codes and the scope of the packages.
// Exit code 0 when every step passed, 1 otherwise; on a failure the product is uninstalled.
import { spawnSync } from "node:child_process";
import { existsSync, mkdirSync, readFileSync, rmSync } from "node:fs";
import { basename, join, resolve } from "node:path";

const args = {};
for (let i = 2; i < process.argv.length; i += 2) args[process.argv[i].replace(/^-+/, "")] = process.argv[i + 1] ?? "";
if (!args.v1 || !args.v2) {
  console.error("usage: node tests/smoke/lifecycle.mjs --v1 <msi> --v2 <msi> [--properties \"A=1 B=\"] [--kompou <exe>] [--log-dir <dir>]");
  process.exit(1);
}
const v1 = resolve(args.v1), v2 = resolve(args.v2);
const kompou = args.kompou || "kompou";
const logDir = resolve(args["log-dir"] || ".");
mkdirSync(logDir, { recursive: true });
const properties = (args.properties || "").split(/\s+/).filter(Boolean);

function inspect(msi) {
  const r = spawnSync(kompou, ["inspect", msi], { encoding: "utf8", maxBuffer: 64 << 20 });
  if (r.status !== 0) throw new Error(`kompou inspect ${msi} failed: ${r.stderr || r.error}`);
  const d = JSON.parse(r.stdout);
  // Where RemoveExistingProducts runs: after InstallInitialize, the removal of the old version is
  // part of the new version's transaction and is rolled back with it.
  const seq = (name) => d.sequences.InstallExecuteSequence.find((e) => e.action === name)?.sequence ?? 0;
  return {
    productCode: d.package.productCode,
    version: d.package.productVersion,
    platform: d.package.platform,
    name: d.package.productName,
    upgradeInTransaction: seq("RemoveExistingProducts") > seq("InstallInitialize"),
  };
}
const p1 = inspect(v1), p2 = inspect(v2);
if (p1.version === p2.version) throw new Error("--v1 and --v2 have the same version");
// The scope of the installation: the registry key and the folder follow from the product name.
const scope = /\((\w+),/.exec(p1.name)?.[1];
const perMachine = scope === "perMachine" || (scope === "perUserOrMachine" && properties.some((p) => /^MSIINSTALLPERUSER=(""|)$/i.test(p)));
const hive = perMachine ? "HKLM" : "HKCU";
// The platform of the Template summary property: "Intel" for x86, "x64", "Arm64".
const view = p1.platform === "Intel" ? "/reg:32" : "/reg:64";
const settingsKey = `${hive}\\Software\\Kompou lifecycle\\${scope}`;
const tag = `${basename(v1, ".msi")}${perMachine && scope === "perUserOrMachine" ? "-machine" : ""}`;

// ---- helpers
let logIndex = 0;
function msiexec(what, ...argv) {
  const log = join(logDir, `${tag}.${String(++logIndex).padStart(2, "0")}-${what}.log`);
  // Run directly (not through cmd.exe, which does not wait for a GUI program such as msiexec), with
  // the command line as msiexec wants it: paths in quotes, PROPERTY=value as given (NAME="" too).
  // (msiexec answers a quoted option or an unknown one with its help dialog, which waits for a
  // click: the timeout ends such a run instead of hanging.)
  const quote = (a) => (/^[A-Z_][A-Za-z0-9_.]*=/.test(a) || /^\/[\w*+!]+$/.test(a) || /^\{[0-9A-F-]+\}$/i.test(a) ? a : `"${a}"`);
  const line = [...argv, "/qn", "/l*v", log].map(quote).join(" ");
  const r = spawnSync("msiexec.exe", [line], { windowsHide: true, windowsVerbatimArguments: true, timeout: 10 * 60 * 1000 });
  if (r.error) throw new Error(`msiexec ${line}: ${r.error.message}`);
  const text = existsSync(log) ? readFileSync(log).toString("utf16le") : "";
  return { code: r.status, log, text };
}
function regValue(name) {
  const r = spawnSync("reg.exe", ["query", settingsKey, "/v", name, view], { encoding: "utf8" });
  if (r.status !== 0) return undefined;
  const m = new RegExp(`^\\s+${name}\\s+REG_\\w+\\s+(.*)$`, "m").exec(r.stdout);
  return m ? m[1].trim() : "";
}
function regDelete(name) {
  spawnSync("reg.exe", ["delete", settingsKey, "/v", name, "/f", view], { encoding: "utf8" });
}
function keyExists(key, regView = view) {
  return spawnSync("reg.exe", ["query", key, regView], { encoding: "utf8" }).status === 0;
}
// The product code as Windows Installer writes it in its registry keys ("packed").
function packed(guid) {
  const h = guid.replace(/[{}-]/g, "");
  const rev = (s) => s.split("").reverse().join("");
  const swap = (s) => s.replace(/(.)(.)/g, "$2$1");
  return rev(h.slice(0, 8)) + rev(h.slice(8, 12)) + rev(h.slice(12, 16)) + swap(h.slice(16));
}
// Registered: the Add/Remove Programs entry or the product key of Windows Installer (a rollback
// must remove both). The entry is in HKLM for both scopes; the product key of a per-machine product
// is in HKLM, of a per-user one in HKCU.
function registered(product) {
  const arp = `HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\${product.productCode}`;
  const products = perMachine ? "HKLM\\Software\\Classes\\Installer\\Products" : "HKCU\\Software\\Microsoft\\Installer\\Products";
  return keyExists(arp, "/reg:64") || keyExists(arp, "/reg:32") || keyExists(`${products}\\${packed(product.productCode)}`, "/reg:64");
}

let folder;  // the installation folder, read from the registry after the first installation
const failures = [];
function check(ok, what) {
  console.log(`  ${ok ? "PASS" : "FAIL"}  ${what}`);
  if (!ok) failures.push(what);
  return ok;
}
function expectCode(r, code, what) {
  check(r.code === code, `${what}: exit code ${r.code}, expected ${code}${r.code === code ? "" : ` (log: ${r.log})`}`);
}
// The state of an installed product: its entry, the other version's absence, the files and values.
function expectInstalled(product, other, { extras = false } = {}) {
  check(registered(product), `${product.version} is registered`);
  check(!registered(other), `${other.version} is not registered`);
  check(regValue("Version") === product.version, `registry Version = ${product.version} (is ${regValue("Version")})`);
  const app = folder && join(folder, "app.txt");
  const text = app && existsSync(app) ? readFileSync(app, "utf8") : "";
  check(text.includes(`version ${product.version}`), `app.txt is the one of ${product.version}`);
  check(existsSync(join(folder, "extras.txt")) === extras, `extras.txt is ${extras ? "" : "not "}installed`);
}
function expectNothing(what) {
  check(!registered(p1) && !registered(p2), `${what}: no product is registered`);
  check(!keyExists(settingsKey), `${what}: no registry key ${settingsKey}`);
  if (folder) check(!existsSync(folder), `${what}: no folder ${folder}`);
}

console.log(`lifecycle of ${p1.name} (${perMachine ? "per-machine" : "per-user"} installation)${properties.length ? `, ${properties.join(" ")}` : ""}`);
const step = (title) => console.log(title);
try {
  step(`1. rollback: ${p1.version} with FAIL=1`);
  expectCode(msiexec("install-fail", "/i", v1, "FAIL=1", ...properties), 1603, "the installation fails");
  expectNothing("after the rollback");

  step(`2. install ${p1.version}`);
  expectCode(msiexec("install", "/i", v1, ...properties), 0, "the installation");
  folder = regValue("InstallFolder");
  if (!check(!!folder && existsSync(folder), `the installation folder ${folder} exists`)) throw new Error("not installed");
  expectInstalled(p1, p2);

  step("3. repair a deleted file and a deleted registry value");
  rmSync(join(folder, "app.txt"));
  regDelete("Version");
  expectCode(msiexec("repair", "/fomus", p1.productCode), 0, "the repair");
  expectInstalled(p1, p2);

  step("4. change: add the Extras feature, then remove it");
  expectCode(msiexec("add-extras", "/i", v1, "ADDLOCAL=Extras", ...properties), 0, "ADDLOCAL=Extras");
  expectInstalled(p1, p2, { extras: true });
  expectCode(msiexec("remove-extras", "/i", v1, "REMOVE=Extras", ...properties), 0, "REMOVE=Extras");
  expectInstalled(p1, p2);

  step(`5. rollback: the upgrade to ${p2.version} with FAIL=1 (${p2.upgradeInTransaction ? "keeps" : "removes"} ${p1.version})`);
  expectCode(msiexec("upgrade-fail", "/i", v2, "FAIL=1", ...properties), 1603, "the upgrade fails");
  if (p2.upgradeInTransaction) {
    expectInstalled(p1, p2);
  } else {
    expectNothing(`after the rollback of ${p2.version}`);
    expectCode(msiexec("install-again", "/i", v1, ...properties), 0, `${p1.version} is installed again`);
    expectInstalled(p1, p2);
  }

  step(`6. upgrade to ${p2.version}`);
  expectCode(msiexec("upgrade", "/i", v2, ...properties), 0, "the upgrade");
  expectInstalled(p2, p1);

  step(`7. downgrade to ${p1.version} is refused`);
  const down = msiexec("downgrade", "/i", v1, ...properties);
  expectCode(down, 1603, "the downgrade");
  check(/A newer version of .* is already installed/.test(down.text), "the log has the downgrade message");
  expectInstalled(p2, p1);

  step(`8. uninstall ${p2.version}`);
  expectCode(msiexec("uninstall", "/x", v2), 0, "the uninstallation");
  expectNothing("after the uninstallation");
} catch (e) {
  failures.push(String(e.message || e));
  console.log(`  FAIL  ${e.message || e}`);
}

if (failures.length) {
  // Leave the machine clean for the next run.
  for (const p of [p2, p1]) if (registered(p)) msiexec("cleanup", "/x", p.productCode);
  console.log(`${failures.length} check(s) failed; logs in ${logDir}`);
  process.exit(1);
}
console.log("all steps passed");
