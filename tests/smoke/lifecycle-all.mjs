// Builds the lifecycle packages (tests/lifecycle/product.ts) for one platform and runs the lifecycle
// of tests/smoke/lifecycle.mjs for every kind of installation:
//
//   perUser                    per-user package
//   perUserOrMachine           dual-purpose package, installed for the current user
//   perMachine                 per-machine package                                    (elevated)
//   perUserOrMachine-machine   dual-purpose package, MSIINSTALLPERUSER=""              (elevated)
//   perMachine-late            per-machine, majorUpgrade.schedule afterInstallInitialize (elevated):
//                              a failed upgrade keeps the old version
//
// The per-machine ones run only in an elevated prompt (CI runners are); otherwise they are listed
// as skipped. CI runs this on Windows Server 2022 and 2025 (x64, x86) and Windows 11 on Arm64 (arm64).
//
//   node tests/smoke/lifecycle-all.mjs --kompou build\x64\src\Release\kompou.exe --platform x64
//        [--out lifecycle-out] [--validate] [--only perUser,perMachine]
//
// kompou needs esbuild for the custom action (npm ci, or esbuild.exe next to kompou.exe).
// Exit code 0 when every lifecycle that ran passed.
import { spawnSync } from "node:child_process";
import { mkdirSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const here = dirname(fileURLToPath(import.meta.url));
const root = join(here, "..", "..");
const args = {};
for (let i = 2; i < process.argv.length; i++) {
  const k = process.argv[i].replace(/^-+/, "");
  if (k === "validate") args.validate = true;
  else args[k] = process.argv[++i];
}
const kompou = resolve(args.kompou || "kompou.exe");
const platform = args.platform || "x64";
if (!["x64", "x86", "arm64"].includes(platform)) throw new Error(`unknown platform '${platform}'`);
const out = resolve(args.out || "lifecycle-out");
mkdirSync(out, { recursive: true });
const only = args.only ? args.only.split(",") : null;
const elevated = spawnSync("net.exe", ["session"], { stdio: "ignore" }).status === 0;

const runs = [
  { name: "perUser", scope: "perUser" },
  { name: "perUserOrMachine", scope: "perUserOrMachine" },
  { name: "perMachine", scope: "perMachine", elevated: true },
  { name: "perUserOrMachine-machine", scope: "perUserOrMachine", properties: 'MSIINSTALLPERUSER=""', elevated: true },
  { name: "perMachine-late", scope: "perMachine", schedule: "afterInstallInitialize", elevated: true },
].filter((r) => !only || only.includes(r.name));

function build(run, version) {
  const variant = run.schedule ? `-${run.schedule}` : "";
  const msi = join(out, `lifecycle-${run.scope}${variant}-${platform}-${version}.msi`);
  const env = {
    ...process.env,
    KOMPOU_LIFECYCLE_SCOPE: run.scope,
    KOMPOU_LIFECYCLE_VERSION: version,
    KOMPOU_LIFECYCLE_PLATFORM: platform,
    KOMPOU_LIFECYCLE_SCHEDULE: run.schedule || "afterInstallValidate",
  };
  const r = spawnSync(kompou, ["build", join(root, "tests", "lifecycle", "product.ts"), "-o", msi, ...(args.validate ? ["--validate"] : [])], {
    env,
    encoding: "utf8",
  });
  if (r.status !== 0) throw new Error(`building ${msi} failed:\n${r.stdout}${r.stderr}${r.error || ""}`);
  return msi;
}

const results = [];
for (const run of runs) {
  if (run.elevated && !elevated) {
    results.push({ name: run.name, result: "skipped (needs an elevated prompt)" });
    continue;
  }
  console.log(`\n=== ${run.name} (${platform})`);
  let status;
  try {
    const v1 = build(run, "1.0.0"), v2 = build(run, "1.1.0");
    const r = spawnSync(
      process.execPath,
      [join(here, "lifecycle.mjs"), "--v1", v1, "--v2", v2, "--kompou", kompou, "--log-dir", join(out, "logs", run.name),
        ...(run.properties ? ["--properties", run.properties] : [])],
      { stdio: "inherit" }
    );
    status = r.status === 0 ? "passed" : "FAILED";
  } catch (e) {
    console.log(String(e.message || e));
    status = "FAILED";
  }
  results.push({ name: run.name, result: status });
}

console.log(`\nlifecycles on ${platform}${elevated ? "" : " (not elevated)"}:`);
for (const r of results) console.log(`  ${r.name.padEnd(26)} ${r.result}`);
process.exit(results.some((r) => r.result === "FAILED") ? 1 : 0);
