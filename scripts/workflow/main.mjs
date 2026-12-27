// The local release workflow: build, sign and package Kompou on this machine, with the certificates and passwords of
// .secrets/workflow.json. Started by scripts/workflow-windows.bat, scripts/workflow-macos.sh and
// scripts/workflow-linux.sh (docs/build.md#local-signed-releases):
//
//   node scripts/workflow/main.mjs <windows|macos|linux> [options]
//
// Each OS has its steps (--help lists them); a check of the tools and the settings ("doctor") runs before them, so that
// a missing password stops the run before a long build, not after it.
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { dirname, join, relative, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { fetchCahosts } from "./cahosts.mjs";
import { Log, WorkflowError, exists, fail, guardSettingsFile, loadSettings, projectVersion, run } from "./lib.mjs";

const repo = resolve(dirname(fileURLToPath(import.meta.url)), "..", "..");
const PLATFORM = { windows: "win32", macos: "darwin", linux: "linux" };
let log = null; // once the arguments are read

const OPTIONS = `options:
  --settings <file>    the settings (default .secrets/workflow.json; scripts/workflow/settings.example.json shows them)
  --init               make the settings file from scripts/workflow/settings.example.json, with this OS's block only
  --doctor             only check the tools and the settings
  --only <steps>       run only these steps (comma-separated)
  --skip <steps>       do not run these steps (comma-separated)
  --no-sign            make unsigned packages (no settings file needed)
  --tests <level>      the tests of the build step: full (every test, the default), minimum (ctest -L minimum;
                       tests/minimum-tests.txt) or none
  --skip-tests         the same as --tests none
  --out <dir>          where the packages go (default .out/release on Windows, .out/porting on macOS and Linux)
  -h, --help           this text
Windows:
  --install-tests      also run the install tests (installs and uninstalls test packages on this PC)
macOS and Linux:
  --cahost-dir <dir>   the custom action hosts kompou-cahost-x64.dll, -x86.dll, -arm64.dll (from a Windows build);
                       overrides cahostDir of the settings
  --fetch-cahosts      download the CA hosts from the newest artifact "cahost" of this version on GitHub (test.yml and
                       the release workflows make it) into the CA host folder (default .secrets/cahost), and stop;
                       needs GH_TOKEN, GITHUB_TOKEN or gh
  --incomplete         package without the CA hosts (the name gets -incomplete; a look at the layout only)
macOS:
  --no-notarize        sign with the Developer ID, but do not notarize`;

async function main() {
  const os = process.argv[2];
  if (!(os in PLATFORM)) fail(`usage: node scripts/workflow/main.mjs <windows|macos|linux> [options]`);
  const platform = await import(`./${os}.mjs`);
  const script = { windows: "scripts\\workflow-windows.bat", macos: "scripts/workflow-macos.sh", linux: "scripts/workflow-linux.sh" }[os];

  // ---- arguments
  const opts = { settings: null, out: null, init: false, doctor: false, only: null, skip: [], sign: true, tests: "full", installTests: false,
    cahostDir: null, fetchCahosts: false, incomplete: false, notarize: true };
  const argv = process.argv.slice(3);
  const value = (i, name) => (i + 1 < argv.length ? argv[i + 1] : fail(`${name} needs a value`));
  const list = (text) => text.split(",").map((s) => s.trim()).filter(Boolean);
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    switch (a) {
      case "-h": case "--help":
        console.log(`${script} [options]: builds, signs and packages Kompou on this machine.\n\nsteps: ${platform.steps.join(", ")}\n${platform.describe}\n\n${OPTIONS}`);
        return 0;
      case "--settings": opts.settings = resolve(value(i++, a)); break;
      case "--init": opts.init = true; break;
      case "--doctor": opts.doctor = true; break;
      case "--out": opts.out = resolve(value(i++, a)); break;
      case "--only": opts.only = list(value(i++, a)); break;
      case "--skip": opts.skip.push(...list(value(i++, a))); break;
      case "--no-sign": opts.sign = false; break;
      case "--tests": opts.tests = value(i++, a); if (!["full", "minimum", "none"].includes(opts.tests)) fail(`--tests ${opts.tests}: expected full, minimum or none`); break;
      case "--skip-tests": opts.tests = "none"; break;
      case "--install-tests": if (os !== "windows") fail("--install-tests is for Windows"); opts.installTests = true; break;
      case "--cahost-dir": if (os === "windows") fail("--cahost-dir is for macOS and Linux"); opts.cahostDir = resolve(value(i++, a)); break;
      case "--fetch-cahosts": if (os === "windows") fail("--fetch-cahosts is for macOS and Linux"); opts.fetchCahosts = true; break;
      case "--incomplete": if (os === "windows") fail("--incomplete is for macOS and Linux"); opts.incomplete = true; break;
      case "--no-notarize": if (os !== "macos") fail("--no-notarize is for macOS"); opts.notarize = false; break;
      default: fail(`unknown option ${a} (--help lists them)`);
    }
  }
  const settingsFile = opts.settings ?? join(repo, ".secrets", "workflow.json");
  if (opts.init) return initSettings(os, settingsFile, script);
  if (opts.fetchCahosts) {
    const dir = opts.cahostDir ?? settingsCahostDir(os, settingsFile) ?? join(repo, ".secrets", "cahost");
    return fetchCahosts({ repo, version: projectVersion(repo), dir, shownDir: shownPath(dir) });
  }
  if (process.platform !== PLATFORM[os]) fail(`${script} runs on ${os} only`);
  for (const s of [...(opts.only ?? []), ...opts.skip]) {
    if (!platform.steps.includes(s)) fail(`unknown step ${s} (the steps on ${os}: ${platform.steps.join(", ")})`);
  }
  let steps = platform.steps.filter((s) => (opts.only ? opts.only.includes(s) : true) && !opts.skip.includes(s));
  if (!opts.sign) steps = steps.filter((s) => s !== "sign");
  if (opts.doctor) steps = [];

  // ---- the log
  const work = join(repo, ".out", "workflow");
  const now = new Date();
  const two = (n) => String(n).padStart(2, "0");
  const stamp = `${now.getFullYear()}${two(now.getMonth() + 1)}${two(now.getDate())}-${two(now.getHours())}${two(now.getMinutes())}${two(now.getSeconds())}`;
  log = new Log(join(work, "logs", `workflow-${os}-${stamp}.log`));
  log.detail(`workflow ${os} ${argv.join(" ")}`);
  log.detail(`node ${process.version}, ${process.platform} ${process.arch}, ${repo}`);

  // ---- the settings
  let settings = {};
  if (exists(settingsFile)) {
    guardSettingsFile({ file: settingsFile, repo, log });
    settings = loadSettings({ file: settingsFile, os, log });
  } else if (opts.sign && (opts.doctor || steps.some((s) => platform.signedSteps.includes(s)))) {
    fail(`${relative(repo, settingsFile)} not found: copy scripts/workflow/settings.example.json there and fill in the ${os} block, ` +
      `or run with --no-sign for unsigned packages`);
  }

  const version = projectVersion(repo);
  mkdirSync(work, { recursive: true });
  const ctx = { os, repo, work, version, opts, settings, log, steps, run: (cmd, args, o) => run(log, cmd, args, { cwd: repo, ...o }) };
  log.line(`Kompou ${version}: ${steps.length ? steps.join(", ") : "doctor only"}${opts.sign ? "" : " (unsigned)"}`);
  log.line(`log: ${relative(repo, log.file)}`);

  // ---- doctor, then the steps
  log.step("doctor");
  const problems = [];
  await platform.doctor(ctx, problems);
  if (problems.length) {
    for (const p of problems) log.line(`  problem: ${p}`);
    fail(`the doctor found ${problems.length} problem(s)`);
  }
  log.line("doctor: ok");

  const results = [];
  for (const step of steps) {
    log.step(step);
    const t0 = Date.now();
    try {
      await platform[step](ctx);
      results.push([step, "ok", Date.now() - t0]);
    } catch (e) {
      results.push([step, "FAILED", Date.now() - t0]);
      summary(log, results);
      throw e;
    }
  }
  if (steps.length) summary(log, results);
  if (steps.includes("package") || steps.includes("sign") || steps.includes("verify")) await platform.report?.(ctx);
  return 0;
}

// --init: writes the settings file from the example, with the header comment and the block of this OS only. It never
// overwrites a file, and refuses a place that git would track, as a run does.
function initSettings(os, file, script) {
  const shownFile = shownPath(file);
  if (exists(file)) fail(`${shownFile} already exists: edit it, or delete it to start again`);
  guardSettingsFile({ file, repo, log: { warn: (m) => console.warn(`warning: ${m}`), line: (m) => console.log(m) } });
  const example = JSON.parse(readFileSync(join(repo, "scripts", "workflow", "settings.example.json"), "utf8"));
  const settings = { $comment: example.$comment, [os]: example[os] };
  mkdirSync(dirname(file), { recursive: true, mode: 0o700 });
  writeFileSync(file, `${JSON.stringify(settings, null, 2)}\n`, { mode: 0o600, flag: "wx" });
  console.log(`${shownFile}: written with the ${os} block of scripts/workflow/settings.example.json.`);
  console.log(`Replace the example values with yours (docs/build.md#local-signed-releases), then check them with:`);
  console.log(`  ${os === "windows" ? script : `sh ${script}`} --doctor`);
  return 0;
}

// cahostDir of this OS's block, read without checking the rest of the settings (whose passwords --fetch-cahosts does
// not need).
function settingsCahostDir(os, file) {
  if (!exists(file)) return null;
  let json;
  try {
    json = JSON.parse(readFileSync(file, "utf8"));
  } catch (e) {
    fail(`${shownPath(file)}: ${e.message}`);
  }
  const dir = json?.[os]?.cahostDir;
  return typeof dir === "string" ? resolve(dirname(file), dir) : null;
}

const shownPath = (p) => (relative(repo, p).startsWith("..") ? p : relative(repo, p));

function summary(log, results) {
  log.line("\nsteps:");
  for (const [step, status, ms] of results) log.line(`  ${step.padEnd(8)} ${status.padEnd(6)} ${(ms / 1000).toFixed(0).padStart(5)} s`);
}

main().then(
  (code) => process.exit(code),
  (e) => {
    const text = `\nworkflow: ${e instanceof WorkflowError ? e.message : e.stack}\n`;
    if (log) {
      process.stderr.write(log.mask(text));
      log.detail(text);
      process.stderr.write(`(log: ${relative(repo, log.file)})\n`);
    } else {
      process.stderr.write(text);
    }
    process.exit(1);
  },
);
