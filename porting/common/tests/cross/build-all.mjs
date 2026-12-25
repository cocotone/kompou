// The OS and backend cross test, step 1: builds every definition with
// one kompou (Windows' kompou.exe or a porting build) and writes, for each, the package, the tables kompou lowered the
// definition to (--dump-tables) and the package read back (`kompou dump --all`). compare.mjs compares two such
// directories.
//
//   node porting/common/tests/cross/build-all.mjs --kompou <kompou> --out <dir> [--sample-bin <dir>] [--only <stem,...>]
//   node porting/common/tests/cross/build-all.mjs --kompou <kompou> --out <dir> --read <dir of another kompou>
//
// --read builds nothing: it reads the packages another kompou built (the ones its build-all.json lists as built) with
// this kompou, into <dir>/<stem>.dump.json (a package of Windows read on macOS / Linux, or the other way round).
//
// The definitions are those of the root's tests/smoke/build-all.ps1 (what ctest's build.* and platform.* build):
// docs/samples, tests/integration, docs/cookbook (not the _shared modules), the examples, and
// tests/platforms/custom-actions.ts once for each platform (platform-<arch>, KOMPOU_TEST_PLATFORM). --sample-bin is the
// folder with sample-service.exe, sample-app.exe and sample-com-server.dll (SAMPLE_BIN_DIR: built on Windows; the
// definitions that need them fail without it).
//
// <dir>/<stem>.msi, <dir>/<stem>.tables.json, <dir>/<stem>.dump.json, and <dir>/build-all.json: for each stem, the exit
// code and the output (of the build, then of the dump).
// It exits with 0 even when definitions fail: which ones may fail is compare.mjs's business.
//
// A definition is skipped, not failed (build-all.json: "skipped" with the reason, no exit code), when what it needs is
// not on this machine: the sample programs (it reads SAMPLE_BIN_DIR, and --sample-bin is not given), or the CA host of
// its platform (KOMPOU1300: a porting build configured without -DKOMPOU_CAHOST_*). compare.mjs reports skipped
// definitions apart, and fails on them with --strict (CI, where everything is there).
import { spawnSync } from "node:child_process";
import { existsSync, mkdirSync, readFileSync, readdirSync, writeFileSync } from "node:fs";
import { basename, dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..", "..", "..", "..");
const args = {};
for (let i = 2; i < process.argv.length; i += 2) args[process.argv[i].replace(/^--/, "")] = process.argv[i + 1];
if (!args.kompou || !args.out) {
  console.error("usage: build-all.mjs --kompou <kompou> --out <dir> [--sample-bin <dir>] [--only <stem,...>]");
  process.exit(2);
}
const kompou = resolve(args.kompou);
const out = resolve(args.out);
mkdirSync(out, { recursive: true });

const version = spawnSync(kompou, ["--version"], { encoding: "utf8" });
if (version.status !== 0) {
  console.error(`build-all: ${kompou} does not run:\n${version.stdout}${version.stderr}${version.error || ""}`);
  process.exit(1);
}
console.log(`build-all: ${version.stdout.trim()} (${kompou})`);

const files = (dir, test) => readdirSync(join(root, dir)).filter(test).sort().map((f) => join(root, dir, f));
const jobs = [];
// The desktop-app of the examples is desktop-app-example: docs/cookbook has a desktop-app too.
const stem = (path) => {
  if (!basename(path).startsWith("installer.")) return basename(path).replace(/\.[jt]s$/, "");
  const name = basename(dirname(path));
  return name === "desktop-app" ? "desktop-app-example" : name;
};
for (const path of [
  ...files("docs/samples", (f) => /\.(ts|js)$/.test(f)),
  ...files("tests/integration", (f) => f.endsWith(".ts")),
  ...files("docs/cookbook", (f) => f.endsWith(".ts") && !f.startsWith("_")),
  ...["hello", "full", "start-menu", "multi-folder", "desktop-app", "localized", "localized-pkg", "audio-plugin"].map((e) => join(root, "examples", e, "installer.ts")),
]) jobs.push({ stem: stem(path), path, platform: "" });
for (const p of ["x64", "x86", "arm64"]) jobs.push({ stem: `platform-${p}`, path: join(root, "tests/platforms/custom-actions.ts"), platform: p });
const only = args.only ? new Set(args.only.split(",")) : undefined;

const run = (argv, extraEnv = {}) => {
  const r = spawnSync(kompou, argv, { encoding: "utf8", env: { ...env, ...extraEnv }, cwd: root });
  return { exitCode: r.status, output: `${r.stdout || ""}${r.stderr || ""}${r.error ? String(r.error) : ""}` };
};
const env = { ...process.env };
if (args["sample-bin"]) env.SAMPLE_BIN_DIR = resolve(args["sample-bin"]);
const results = {};
if (args.read) {
  const from = resolve(args.read);
  const built = JSON.parse(readFileSync(join(from, "build-all.json"), "utf8"));
  for (const [stem, b] of Object.entries(built)) {
    if (only && !only.has(stem)) continue;
    if (b.skipped) {
      results[stem] = { definition: b.definition, platform: b.platform, exitCode: null, skipped: `not built there: ${b.skipped}` };
      continue;
    }
    if (b.exitCode !== 0) continue;
    const r = run(["dump", join(from, `${stem}.msi`), "-o", join(out, `${stem}.dump.json`), "--all"]);
    results[stem] = { definition: b.definition, platform: b.platform, ...r };
    console.log(`${r.exitCode === 0 ? "ok     " : "FAILED "} ${stem}`);
    if (r.exitCode !== 0) console.log(r.output.replace(/^/gm, "        "));
  }
} else {
  for (const job of jobs) {
    if (only && !only.has(job.stem)) continue;
    if (!existsSync(job.path)) throw new Error(`${job.path} not found`);
    const definition = job.path.slice(root.length + 1);
    if (!env.SAMPLE_BIN_DIR && readFileSync(job.path, "utf8").includes("SAMPLE_BIN_DIR")) {
      results[job.stem] = { definition, platform: job.platform, exitCode: null, skipped: "no sample programs (--sample-bin)" };
      console.log(`skipped ${job.stem}: no sample programs (--sample-bin)`);
      continue;
    }
    const msi = join(out, `${job.stem}.msi`);
    let r = run(["build", job.path, "-o", msi, "--dump-tables", join(out, `${job.stem}.tables.json`)],
      { KOMPOU_TEST_PLATFORM: job.platform });
    if (r.exitCode === 0) {
      const d = run(["dump", msi, "-o", join(out, `${job.stem}.dump.json`), "--all"]);
      r = { exitCode: d.exitCode, output: r.output + d.output };
    }
    if (r.exitCode !== 0 && /\bKOMPOU1300\b/.test(r.output)) {
      results[job.stem] = { definition, platform: job.platform, exitCode: null, skipped: "no CA host embedded (KOMPOU1300)", output: r.output };
      console.log(`skipped ${job.stem}: no CA host embedded (KOMPOU1300)`);
      continue;
    }
    results[job.stem] = { definition, platform: job.platform, ...r };
    console.log(`${r.exitCode === 0 ? "ok     " : "FAILED "} ${job.stem}`);
    if (r.exitCode !== 0) console.log(r.output.replace(/^/gm, "        "));
  }
}
writeFileSync(join(out, "build-all.json"), JSON.stringify(results, null, 2) + "\n");
const failed = Object.entries(results).filter(([, r]) => !r.skipped && r.exitCode !== 0).map(([s]) => s);
const skipped = Object.entries(results).filter(([, r]) => r.skipped).map(([s]) => s);
const total = Object.keys(results).length;
console.log(`build-all: ${total - failed.length - skipped.length} of ${total} built` +
  (failed.length ? ` (failed: ${failed.join(", ")})` : "") + (skipped.length ? ` (skipped: ${skipped.join(", ")})` : ""));
