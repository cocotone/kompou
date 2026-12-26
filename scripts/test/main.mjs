// The tests of Kompou on this machine, as the test workflow (.github/workflows/test.yml) runs them on GitHub Actions.
// Started by scripts/test.sh (macOS, Linux) and scripts\test.bat (Windows):
//
//   node scripts/test/main.mjs [<command>...] [options]
//
// Each job of test.yml runs one or more of these commands; run them here to get the same result without GitHub:
//   build     builds kompou for this OS and runs its tests at the level (build.mjs)
//   produce   the cross test: this kompou builds every definition (.msi) and the macOS test packages (.pkg, .dmg) into
//             <cross dir>/<name>/ (cross.mjs)
//   check     the cross test: every producer found in <cross dir> is read back with this kompou (and msi.dll on Windows)
//             and compared with the reference producer; writes <cross dir>/check-<name>.json and .md (cross.mjs)
//   report    merges the check-*.json of <cross dir> into one matrix, producers by consumers (cross.mjs)
//   fetch     downloads the producers (artifacts cross-*) of a run of test.yml into <cross dir>, so that this machine
//             checks the packages of the other OSes (needs the GitHub CLI, gh)
// Without a command: build, produce, check.
//
// A cross test across machines: run `produce` on each (or `fetch` the ones of a run of test.yml), put their
// <cross dir>/<name>/ folders together, and run `check` on each machine, then `report`.
import { mkdirSync } from "node:fs";
import { dirname, join, relative, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { Log, WorkflowError, fail, projectVersion, run } from "../workflow/lib.mjs";
import { build, defaultPreset } from "./build.mjs";
import { check, fetch, isProducerName, produce, report } from "./cross.mjs";

const repo = resolve(dirname(fileURLToPath(import.meta.url)), "..", "..");
const OS = { win32: "windows", darwin: "macos", linux: "linux" }[process.platform];
const COMMANDS = ["build", "produce", "check", "report", "fetch"];
const script = OS === "windows" ? "scripts\\test.bat" : "sh scripts/test.sh";
let log = null;

const HELP = `${script} [<command>...] [options]: the tests of test.yml on this machine.

commands (default: build produce check):
  build      build kompou for this OS and run its tests at the level
  produce    cross test: build every definition and the macOS test packages with this kompou into <cross dir>/<name>/
  check      cross test: read every producer of <cross dir> with this kompou (Windows: and msi.dll) and compare it
             with the reference (windows-x64, else the first producer); writes check-<name>.json and .md there
  report     merge the check-*.json of <cross dir> into one matrix (report.md)
  fetch      download the producers of a run of test.yml (artifacts cross-*) into <cross dir> (gh)

options:
  --level <level>      minimum (default) or full: the ctest tests (minimum: ctest -L minimum, tests/minimum-tests.txt),
                       and on Windows the x86 and ARM64 builds and the zips (full)
  --cross-dir <dir>    the producers and the reports (default .out/cross)
  --name <name>        this machine's producer and consumer name (default <os>-<arch>[-<backend>], e.g. windows-x64,
                       macos-arm64, linux-x64-gnome)
  --kompou <file>      produce and check with this kompou instead of the one the build step made
  --sample-bin <dir>   the sample programs (sample-service.exe, ...) for docs/samples/09, 17 and the cookbook (default:
                       Windows: build\\x64\\tests\\Release; elsewhere the sample-bin of a Windows producer in <cross dir>);
                       without them those definitions are skipped
  --install-tests      Windows: also install and uninstall packages on this PC (build: the round trips of
                       tests/smoke/roundtrip-all.ps1; check: some packages of each producer)
  --strict             a definition skipped for want of the sample programs or the CA hosts is a failure (on in CI)
  --cahost-dir <dir>   the CA hosts to embed (kompou-cahost-x64.dll, -x86.dll, -arm64.dll). macOS and Linux: default
                       .secrets/cahost when it has them (\`sh scripts/workflow-macos.sh --fetch-cahosts\` downloads them).
                       Windows: build links kompou and kompou-gui again with them after the tests (default: the ones it
                       built), so that its packages embed the same CA hosts as those of macOS and Linux
macOS and Linux:
  --preset <preset>    the porting preset (default: ${defaultPreset("macos", "minimum")} / ${defaultPreset("linux", "minimum")}; full: ${defaultPreset("macos", "full")} / ${defaultPreset("linux", "full")})
  --no-gui             build kompou without kompou-gui (the default of the minimum level)
  --gui                build kompou-gui too (the default of the full level)
  --no-tests           build: configure and build only, no tests (test.yml builds this way while the CA hosts are
                       still being built on Windows, then runs build again with --cahost-dir: only what embeds them
                       is built again)
fetch:
  --run <id>           the run of test.yml (default: the newest successful one of this commit)
  -h, --help           this text

The log of each run is .out/test/logs/.`;

async function main() {
  if (!OS) fail(`unsupported platform ${process.platform}`);
  const opts = { commands: [], level: "minimum", crossDir: join(repo, ".out", "cross"), name: null, kompou: null, sampleBin: null,
    installTests: false, strict: Boolean(process.env.CI), preset: null, cahostDir: null, gui: null, tests: true, run: null };
  const argv = process.argv.slice(2);
  const value = (i, name) => (i + 1 < argv.length ? argv[i + 1] : fail(`${name} needs a value`));
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    switch (a) {
      case "-h": case "--help": console.log(HELP); return 0;
      case "--level": opts.level = value(i++, a); if (!["minimum", "full"].includes(opts.level)) fail(`--level ${opts.level}: expected minimum or full`); break;
      case "--cross-dir": opts.crossDir = resolve(value(i++, a)); break;
      case "--name": opts.name = value(i++, a); if (!isProducerName(opts.name)) fail(`--name ${opts.name}: lowercase letters, digits, - and _ only`); break;
      case "--kompou": opts.kompou = resolve(value(i++, a)); break;
      case "--sample-bin": opts.sampleBin = resolve(value(i++, a)); break;
      case "--install-tests": if (OS !== "windows") fail("--install-tests is for Windows"); opts.installTests = true; break;
      case "--strict": opts.strict = true; break;
      case "--preset": if (OS === "windows") fail("--preset is for macOS and Linux"); opts.preset = value(i++, a); break;
      case "--cahost-dir": opts.cahostDir = resolve(value(i++, a)); break;
      case "--no-gui": opts.gui = false; break;
      case "--gui": opts.gui = true; break;
      case "--no-tests": if (OS === "windows") fail("--no-tests is for macOS and Linux"); opts.tests = false; break;
      case "--run": opts.run = value(i++, a); break;
      default:
        if (COMMANDS.includes(a)) opts.commands.push(a);
        else fail(`unknown command or option ${a} (--help lists them)`);
    }
  }
  if (opts.commands.length === 0) opts.commands = ["build", "produce", "check"];

  const work = join(repo, ".out", "test");
  const now = new Date();
  const two = (n) => String(n).padStart(2, "0");
  const stamp = `${now.getFullYear()}${two(now.getMonth() + 1)}${two(now.getDate())}-${two(now.getHours())}${two(now.getMinutes())}${two(now.getSeconds())}`;
  log = new Log(join(work, "logs", `test-${OS}-${stamp}.log`));
  log.detail(`test ${argv.join(" ")}`);
  log.detail(`node ${process.version}, ${process.platform} ${process.arch}, ${repo}`);
  mkdirSync(work, { recursive: true });

  const ctx = { os: OS, repo, work, version: projectVersion(repo), opts, log, built: null,
    run: (cmd, args, o) => run(log, cmd, args, { cwd: repo, ...o }) };
  log.line(`Kompou ${ctx.version}, ${OS}: ${opts.commands.join(", ")} (level ${opts.level})`);
  log.line(`log: ${relative(repo, log.file)}`);

  const steps = { build, produce, check, report, fetch };
  const results = [];
  let failed = null;
  for (const command of opts.commands) {
    log.step(command);
    const t0 = Date.now();
    try {
      await steps[command](ctx);
      results.push([command, "ok", Date.now() - t0]);
    } catch (e) {
      results.push([command, "FAILED", Date.now() - t0]);
      // check fails after it wrote its report; the other commands stop the run.
      if (!(e instanceof WorkflowError) || command !== "check") {
        summary(results);
        throw e;
      }
      failed = e;
    }
  }
  summary(results);
  if (failed) throw failed;
  return 0;
}

function summary(results) {
  log.line("\ncommands:");
  for (const [command, status, ms] of results) log.line(`  ${command.padEnd(8)} ${status.padEnd(6)} ${(ms / 1000).toFixed(0).padStart(5)} s`);
}

main().then(
  (code) => process.exit(code),
  (e) => {
    const text = `\ntest: ${e instanceof WorkflowError ? e.message : e.stack}\n`;
    process.stderr.write(text);
    if (log) {
      log.detail(text);
      process.stderr.write(`(log: ${relative(repo, log.file)})\n`);
    }
    process.exit(1);
  },
);
