// The cross test of scripts/test/main.mjs: what kompou writes on one OS must be read the same on every OS.
//
// produce   <cross dir>/<name>/ for this machine's kompou (the producer):
//             msi/        every definition of the root's CI built (porting/common/tests/cross/build-all.mjs): the .msi,
//                         the tables kompou lowered it to (.tables.json), the package read back by this kompou
//                         (.dump.json), build-all.json
//             pkgs/       the macOS test packages (.pkg, .dmg) of tests/macos/ci/build-pkgs.sh, with a fixed
//                         SOURCE_DATE_EPOCH, and their SHA256SUMS (only a kompou with the macOS targets)
//             ui/, preview/   Windows: the packages of examples/ui-showcase and their `kompou preview` (96 and 144 DPI),
//                         which the other OSes draw again
//             sample-bin/ Windows: the sample programs the definitions of docs/samples/09, 17 and the cookbook install,
//                         for the producers of the other OSes
//             bin/        this kompou, for a check on another machine of the same OS
//             meta.json   the producer: OS, CPU, backend, kompou --version, commit, what was built
// check     this machine's kompou (the consumer) against every producer of <cross dir>, each compared with the reference
//           producer (windows-x64; else the first one, with a warning). The cells of a producer's row:
//             tables   what kompou lowered each definition to is the reference's (OS-independent)
//             dump     the producer's packages, read back by the producer's kompou, are the reference's packages read
//                      back by the reference's
//             read     the producer's packages read by this kompou are the reference's (msi.dll on Windows reads what
//                      macOS and Linux wrote; macOS and Linux read what Windows wrote)
//             ice      Windows: ICE validation (msi.dll, darice.cub) of the producer's packages gives what it gives for the
//                      reference's (level minimum: ten of them; full: all)
//             pkgs     the producer's .pkg and .dmg files are the same bytes as the reference's
//             install  Windows with --install-tests: some packages of each producer of another OS installed and removed
//                      (tests/smoke/roundtrip-all.ps1 -Level cross)
//           and of this machine: preview (macOS, Linux: the reference's ui-showcase packages drawn here are the SVGs
//           Windows drew) and, at the full level, import (macOS, Linux: `kompou import` of this machine's own packages
//           builds the same package again, tests/import-roundtrip.cmake).
//           Writes <cross dir>/check-<name>.json and check-<name>.md (and the job summary on GitHub Actions); fails when
//           a cell fails. The differences allowed are porting/common/tests/cross/known-differences.txt.
// report    <cross dir>/report.md: the check-*.json of every consumer as one matrix, producers by consumers.
// fetch     the artifacts cross-* of a run of test.yml into <cross dir>.
import { createHash } from "node:crypto";
import { appendFileSync, chmodSync, copyFileSync, mkdirSync, readFileSync, readdirSync, renameSync, rmSync, statSync, writeFileSync } from "node:fs";
import { basename, join, relative } from "node:path";
import { exists, fail, which } from "../workflow/lib.mjs";
import { builtKompou } from "./build.mjs";

export const REFERENCE = "windows-x64";
const CROSS = "porting/common/tests/cross";
const KNOWN = `${CROSS}/known-differences.txt`;
const SAMPLE_PROGRAMS = ["sample-service.exe", "sample-app.exe", "sample-com-server.dll"];
// The packages ICE-validated at the minimum level: one of each kind, as tests/minimum-tests.txt chooses them.
const ICE_MINIMUM = ["01-minimal", "02-per-user-shortcut", "03-registry-env", "06-custom-actions", "07-upgrade", "hello", "full",
  "localized-msi", "audio-plugin", "platform-x64"];

const node = process.execPath;
const ARCH = { x64: "x64", arm64: "arm64", ia32: "x86" };
const shownPath = (ctx, p) => { const r = relative(ctx.repo, p); return r.startsWith("..") ? p : r || "."; };
const readJson = (file) => JSON.parse(readFileSync(file, "utf8"));

// The name of a producer is the name of a folder of <cross dir>, which fetch replaces and check writes to: one plain name.
export const isProducerName = (name) => typeof name === "string" && /^[a-z0-9][a-z0-9_-]*$/.test(name);

// The meta.json of a producer, which may come from another machine.
export function readMeta(file) {
  const meta = readJson(file);
  if (!isProducerName(meta?.name)) fail(`${file}: the producer's name ${JSON.stringify(meta?.name)} is not lowercase letters, digits, - and _ only`);
  return meta;
}

function defaultName(ctx, backend) {
  const arch = ARCH[process.arch] ?? process.arch;
  return `${ctx.os}-${arch}${backend ? `-${backend}` : ""}`;
}

// The esbuild of node_modules for this machine, unless KOMPOU_ESBUILD says otherwise: a kompou outside its build tree
// (a thin slice of the universal one, the bin/ of a producer) finds it there.
function esbuildEnv(ctx) {
  if (process.env.KOMPOU_ESBUILD) return undefined;
  const platform = { windows: "win32", macos: "darwin", linux: "linux" }[ctx.os];
  const dir = join(ctx.repo, "node_modules", "@esbuild", `${platform}-${process.arch}`);
  for (const file of [join(dir, "esbuild.exe"), join(dir, "bin", "esbuild")]) if (exists(file)) return { KOMPOU_ESBUILD: file };
  return undefined;
}

// The shell for tests/macos/ci/build-pkgs.sh: sh, or on Windows the bash of Git for Windows (not WSL's bash.exe).
function shell(ctx) {
  if (ctx.os !== "windows") return "sh";
  for (const base of [process.env.ProgramFiles, process.env["ProgramFiles(x86)"], process.env.LOCALAPPDATA && join(process.env.LOCALAPPDATA, "Programs")]) {
    const bash = base && join(base, "Git", "bin", "bash.exe");
    if (bash && exists(bash)) return bash;
  }
  return null;
}
const forShell = (ctx, p) => (ctx.os === "windows" ? p.replace(/\\/g, "/") : p);

function producers(ctx) {
  const dir = ctx.opts.crossDir;
  if (!exists(dir)) return [];
  return readdirSync(dir).filter((n) => !n.startsWith(".") && exists(join(dir, n, "meta.json"))).sort()
    .map((n) => ({ ...readMeta(join(dir, n, "meta.json")), dir: join(dir, n) }));
}

// The sample programs of a Windows producer in <cross dir>, for a producer on macOS or Linux.
function crossSampleBin(ctx) {
  for (const p of producers(ctx)) {
    const dir = join(p.dir, "sample-bin");
    if (p.os === "windows" && SAMPLE_PROGRAMS.every((f) => exists(join(dir, f)))) return dir;
  }
  return null;
}

// ---- produce

export async function produce(ctx) {
  const { log, opts } = ctx;
  const k = opts.kompou ? { kompou: opts.kompou, sampleBin: null, backend: "" } : (ctx.built ?? builtKompou(ctx));
  if (!k) fail("no kompou: run the build command first, or give --kompou");
  const name = opts.name ?? defaultName(ctx, k.backend);
  const dir = join(opts.crossDir, name);
  rmSync(dir, { recursive: true, force: true });
  mkdirSync(dir, { recursive: true });
  const env = esbuildEnv(ctx);
  const version = (await ctx.run(k.kompou, ["--version"], { quiet: true })).out.trim();
  log.line(`producer ${name}: ${version} (${shownPath(ctx, k.kompou)})`);
  // The payloads (text files) must be the same bytes on every OS: a checkout with CR LF writes other packages.
  const eol = (await ctx.run("git", ["ls-files", "--eol", "docs/samples/payload/app.txt"], { quiet: true, allowFail: true })).out;
  if (/w\/crlf/.test(eol)) {
    log.warn("this checkout has CR LF line ends (core.autocrlf): the packages differ from those of the other OSes. " +
      "Clone with `git -c core.autocrlf=false -c core.eol=lf clone ...`, as test.yml checks out");
  }

  let sampleBin = opts.sampleBin ?? null;
  if (!sampleBin && k.sampleBin && SAMPLE_PROGRAMS.every((f) => exists(join(k.sampleBin, f)))) sampleBin = k.sampleBin;
  if (!sampleBin) sampleBin = crossSampleBin(ctx);
  if (sampleBin) log.line(`sample programs: ${shownPath(ctx, sampleBin)}`);
  else log.warn("no sample programs (--sample-bin, or the sample-bin of a Windows producer in the cross folder): the definitions that install them are skipped");

  // The definitions.
  await ctx.run(node, [`${CROSS}/build-all.mjs`, "--kompou", k.kompou, "--out", join(dir, "msi"), ...(sampleBin ? ["--sample-bin", sampleBin] : [])], { env });
  const results = readJson(join(dir, "msi", "build-all.json"));

  // The macOS test packages, with a kompou that has the macOS targets.
  const targets = JSON.parse((await ctx.run(k.kompou, ["targets", "--json"], { quiet: true })).out);
  let pkgs = false;
  if (targets.targets.some((t) => t.name === "pkg" && t.available)) {
    const sh = shell(ctx);
    if (sh) {
      await ctx.run(sh, ["tests/macos/ci/build-pkgs.sh", forShell(ctx, k.kompou), forShell(ctx, join(dir, "pkgs"))], { env, quiet: true });
      pkgs = exists(join(dir, "pkgs", "SHA256SUMS"));
      log.line(`macOS packages: ${readFileSync(join(dir, "pkgs", "SHA256SUMS"), "utf8").trim().split("\n").length} files`);
    } else {
      log.warn("no Git for Windows bash: the macOS test packages are not built");
    }
  } else {
    log.line("macOS packages: none (this kompou is built without the macOS targets)");
  }

  // Windows: the sample programs and the previews for the other OSes.
  let ui = false;
  if (ctx.os === "windows") {
    if (sampleBin) {
      mkdirSync(join(dir, "sample-bin"), { recursive: true });
      for (const f of SAMPLE_PROGRAMS) copyFileSync(join(sampleBin, f), join(dir, "sample-bin", f));
    }
    mkdirSync(join(dir, "ui"), { recursive: true });
    for (const f of readdirSync(join(ctx.repo, "examples", "ui-showcase")).filter((f) => f.endsWith(".ts") && !f.startsWith("_")).sort()) {
      await ctx.run(k.kompou, ["build", join("examples", "ui-showcase", f), "-o", join(dir, "ui", f.replace(/\.ts$/, ".msi"))], { env, quiet: true });
    }
    await ctx.run(node, [`${CROSS}/preview.mjs`, "run", "--kompou", k.kompou, "--packages", join(dir, "ui"), "--out", join(dir, "preview")], { quiet: true });
    ui = true;
  }

  mkdirSync(join(dir, "bin"), { recursive: true });
  copyFileSync(k.kompou, join(dir, "bin", basename(k.kompou)));

  const failed = Object.entries(results).filter(([, r]) => !r.skipped && r.exitCode !== 0).map(([s]) => s);
  const skipped = Object.entries(results).filter(([, r]) => r.skipped).map(([s]) => s);
  const commit = (await ctx.run("git", ["rev-parse", "HEAD"], { quiet: true, allowFail: true })).out.trim();
  // The SHA-256 of the sample programs: producers compared with each other must package the same ones.
  const samplePrograms = sampleBin
    ? Object.fromEntries(SAMPLE_PROGRAMS.map((f) => [f, createHash("sha256").update(readFileSync(join(sampleBin, f))).digest("hex")]))
    : null;
  const meta = { name, os: ctx.os, arch: ARCH[process.arch] ?? process.arch, backend: k.backend || "", kompou: version,
    program: basename(k.kompou), commit, sampleBin: Boolean(sampleBin), samplePrograms, pkgs, ui,
    definitions: Object.keys(results).length, failed, skipped, created: new Date().toISOString() };
  writeFileSync(join(dir, "meta.json"), `${JSON.stringify(meta, null, 2)}\n`);
  log.line(`${shownPath(ctx, dir)}: ${meta.definitions - failed.length - skipped.length} of ${meta.definitions} definitions built` +
    (failed.length ? `; FAILED: ${failed.join(", ")}` : "") + (skipped.length ? `; skipped: ${skipped.join(", ")}` : ""));
}

// ---- check

// compare.mjs as a cell: its lines go to the log; the ones that say what differs to the screen too.
async function compareCell(ctx, work, expected, actual, kind, label, extra = []) {
  const json = join(work, `compare-${label}-${kind}.json`);
  const r = await ctx.run(node, [`${CROSS}/compare.mjs`, expected, actual, "--kind", kind, "--label", label, "--known", KNOWN,
    "--json", json, ...(ctx.opts.strict ? ["--strict"] : []), ...extra], { quiet: true, allowFail: true });
  const lines = r.out.split(/\r?\n/);
  for (const l of lines) if (/^(FAILED|DIFFERS|  +\S)/.test(l)) ctx.log.line(`    ${l}`);
  if (!exists(json)) return { status: "failed", text: lines.filter(Boolean).pop() ?? `compare.mjs exited with ${r.code}` };
  const c = readJson(json);
  const status = r.code !== 0 ? "failed" : c.compared === 0 && c.skipped.length ? "skipped" : "ok";
  const text = `${status === "failed" ? `${c.failures} failure(s), ${c.same} same` : `${c.same} same`}` +
    `${c.skipped.length ? `, ${c.skipped.length} skipped` : ""}`;
  return { status, text };
}

// ICE validation of the producer's packages against the reference's, as msi.dll gives it: the exit code and the ICE
// lines, without the package's path.
async function iceCell(ctx, kompou, ref, p, cache) {
  const refBuilt = readJson(join(ref.dir, "msi", "build-all.json"));
  const built = readJson(join(p.dir, "msi", "build-all.json"));
  const stems = Object.keys(built).filter((s) => built[s].exitCode === 0 && refBuilt[s]?.exitCode === 0)
    .filter((s) => ctx.opts.level === "full" || ICE_MINIMUM.includes(s));
  const validate = async (msi) => {
    const r = await ctx.run(kompou, ["validate", msi], { quiet: true, allowFail: true });
    const ices = r.out.split(/\r?\n/).filter((l) => /ICE\d+/.test(l)).map((l) => l.split(msi).join("").trim()).sort();
    return { code: r.code, ices };
  };
  let differ = 0;
  for (const stem of stems) {
    const refMsi = join(ref.dir, "msi", `${stem}.msi`);
    if (!cache.has(refMsi)) cache.set(refMsi, await validate(refMsi));
    const a = cache.get(refMsi);
    const b = p === ref ? a : await validate(join(p.dir, "msi", `${stem}.msi`));
    if (b.code !== a.code || JSON.stringify(b.ices) !== JSON.stringify(a.ices)) {
      differ++;
      ctx.log.line(`    ICE ${p.name}/${stem}: exit ${b.code} (reference ${a.code})`);
      for (const l of b.ices.filter((x) => !a.ices.includes(x))) ctx.log.line(`      + ${l}`);
      for (const l of a.ices.filter((x) => !b.ices.includes(x))) ctx.log.line(`      - ${l}`);
    }
  }
  if (!stems.length) return { status: "skipped", text: "no package" };
  return differ ? { status: "failed", text: `${differ} of ${stems.length} differ` } : { status: "ok", text: `${stems.length} same` };
}

const sha256 = (file) => createHash("sha256").update(readFileSync(file)).digest("hex");

// The .pkg and .dmg files: each folder holds what its SHA256SUMS says, and the lists are the reference's.
function pkgsCell(ctx, refDir, dir) {
  const read = (d) => readFileSync(join(d, "SHA256SUMS"), "utf8").replace(/\r\n/g, "\n");
  const text = read(dir);
  const lines = text.split("\n").filter(Boolean);
  for (const line of lines) {
    const m = /^([0-9a-f]{64}) [ *](?:\.\/)?(.+)$/.exec(line);
    if (!m || !exists(join(dir, m[2])) || sha256(join(dir, m[2])) !== m[1]) return { status: "failed", text: `${m?.[2] ?? line}: not what SHA256SUMS says` };
  }
  if (text !== read(refDir)) {
    const ref = new Set(read(refDir).split("\n").filter(Boolean));
    const differ = lines.filter((l) => !ref.has(l)).map((l) => l.replace(/^.* [ *](?:\.\/)?/, ""));
    for (const f of differ) ctx.log.line(`    differs: ${f}`);
    return { status: "failed", text: `${differ.length} of ${lines.length} differ` };
  }
  return { status: "ok", text: `${lines.length} same bytes` };
}

export async function check(ctx) {
  const { log, opts } = ctx;
  const all = producers(ctx);
  if (!all.length) fail(`no producers in ${shownPath(ctx, opts.crossDir)}: run produce (or fetch)`);
  const own = opts.kompou ? null : (ctx.built ?? builtKompou(ctx));
  const name = opts.name ?? defaultName(ctx, own?.backend ?? "");
  let kompou = opts.kompou ?? own?.kompou ?? null;
  if (!kompou) {
    const mine = all.find((p) => p.name === name);
    if (mine) kompou = join(mine.dir, "bin", mine.program);
  }
  if (!kompou || !exists(kompou)) fail("no kompou to check with: run the build command first, give --kompou, or a producer of this name");
  if (ctx.os !== "windows") chmodSync(kompou, 0o755); // artifacts lose the executable bit
  const version = (await ctx.run(kompou, ["--version"], { quiet: true })).out.trim();
  const ref = all.find((p) => p.name === REFERENCE) ?? all[0];
  if (ref.name !== REFERENCE) log.warn(`no producer ${REFERENCE}: ${ref.name} is the reference`);
  log.line(`consumer ${name}: ${version}; reference ${ref.name}; producers ${all.map((p) => p.name).join(", ")}`);

  const work = join(opts.crossDir, `.check-${name}`);
  rmSync(work, { recursive: true, force: true });
  mkdirSync(work, { recursive: true });
  const env = esbuildEnv(ctx);
  const iceCache = new Map();
  const rows = [];
  for (const p of all) {
    log.line(`\n${p.name} (${p.kompou}${p.commit && ref.commit && p.commit !== ref.commit ? `, commit ${p.commit.slice(0, 7)}` : ""})`);
    if (p !== ref && p.samplePrograms && ref.samplePrograms && JSON.stringify(p.samplePrograms) !== JSON.stringify(ref.samplePrograms)) {
      log.warn(`${p.name} packaged other sample programs than ${ref.name} (another build of them): the definitions that install ` +
        "them differ for that reason alone; produce both with the same --sample-bin");
    }
    const cells = {};
    if (p === ref) {
      cells.tables = await compareCell(ctx, work, join(ref.dir, "msi"), join(p.dir, "msi"), "tables", p.name, ["--require-all"]);
      if (cells.tables.status === "ok") cells.tables.text = `reference, ${cells.tables.text.replace(" same", " built")}`;
      cells.dump = { status: "reference", text: "reference" };
    } else {
      cells.tables = await compareCell(ctx, work, join(ref.dir, "msi"), join(p.dir, "msi"), "tables", p.name);
      cells.dump = await compareCell(ctx, work, join(ref.dir, "msi"), join(p.dir, "msi"), "dump", p.name);
    }
    const reads = join(work, "reads", p.name);
    await ctx.run(node, [`${CROSS}/build-all.mjs`, "--kompou", kompou, "--read", join(p.dir, "msi"), "--out", reads], { quiet: true });
    cells.read = await compareCell(ctx, work, join(ref.dir, "msi"), reads, "dump", `${name}-reads-${p.name}`);
    if (ctx.os === "windows") cells.ice = await iceCell(ctx, kompou, ref, p, iceCache);
    if (p.pkgs && ref.pkgs) cells.pkgs = p === ref ? { status: "reference", text: "reference" } : pkgsCell(ctx, join(ref.dir, "pkgs"), join(p.dir, "pkgs"));
    else if (p.pkgs || ref.pkgs) cells.pkgs = { status: "skipped", text: p.pkgs ? "no reference packages" : "not built" };
    if (ctx.os === "windows" && opts.installTests && p.os !== "windows") {
      const r = await ctx.run(which("pwsh") ? "pwsh" : "powershell", ["-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "tests\\smoke\\roundtrip-all.ps1",
        "-Level", "cross", "-Out", join(p.dir, "msi"), "-LogDir", join(work, "install", p.name)], { allowFail: true });
      cells.install = r.code === 0 ? { status: "ok", text: "installed and removed" } : { status: "failed", text: `roundtrip-all.ps1 exited with ${r.code}` };
    }
    for (const [cell, c] of Object.entries(cells)) log.line(`  ${cell.padEnd(8)} ${c.status === "reference" ? c.text : `${c.status === "failed" ? "FAILED" : c.status.padEnd(6)}  ${c.text}`}`);
    rows.push({ producer: p.name, os: p.os, arch: p.arch, backend: p.backend, kompou: p.kompou, commit: p.commit, cells });
  }

  // What only this machine does.
  const here = {};
  if (ctx.os !== "windows" && ref.ui) {
    log.line("\npreview: the reference's ui-showcase packages drawn here");
    const out = join(work, "preview");
    await ctx.run(node, [`${CROSS}/preview.mjs`, "run", "--kompou", kompou, "--packages", join(ref.dir, "ui"), "--out", out], { quiet: true });
    const r = await ctx.run(node, [`${CROSS}/preview.mjs`, "compare", join(ref.dir, "preview"), out], { quiet: true, allowFail: true });
    const last = r.out.trim().split(/\r?\n/).pop();
    here.preview = { status: r.code === 0 ? "ok" : "failed", text: last };
    if (r.code !== 0) for (const l of r.out.split(/\r?\n/).filter((l) => /differ|missing/i.test(l)).slice(0, 20)) log.line(`    ${l}`);
  }
  const mine = all.find((p) => p.name === name);
  if (ctx.os !== "windows" && opts.level === "full" && mine) {
    log.line("\nimport: this machine's packages imported and built again");
    const built = readJson(join(mine.dir, "msi", "build-all.json"));
    const failed = [];
    let count = 0;
    for (const stem of Object.keys(built).filter((s) => built[s].exitCode === 0)) {
      count++;
      const r = await ctx.run("cmake", [`-DKOMPOU=${kompou}`, `-DMSI=${join(mine.dir, "msi", `${stem}.msi`)}`, `-DOUT=${join(work, "import", stem)}`,
        "-P", "tests/import-roundtrip.cmake"], { quiet: true, allowFail: true, env });
      if (r.code !== 0) {
        failed.push(stem);
        log.line(`    FAILED ${stem}`);
      }
    }
    here.import = failed.length ? { status: "failed", text: `${failed.length} of ${count} differ` } : { status: "ok", text: `${count} same` };
  }
  for (const [cell, c] of Object.entries(here)) log.line(`  ${cell.padEnd(8)} ${c.status === "failed" ? "FAILED" : c.status.padEnd(6)}  ${c.text}`);

  const result = { consumer: name, os: ctx.os, kompou: version, level: opts.level, reference: ref.name, rows, here, created: new Date().toISOString() };
  writeFileSync(join(opts.crossDir, `check-${name}.json`), `${JSON.stringify(result, null, 2)}\n`);
  const md = checkMarkdown(result);
  writeFileSync(join(opts.crossDir, `check-${name}.md`), md);
  if (process.env.GITHUB_STEP_SUMMARY) appendFileSync(process.env.GITHUB_STEP_SUMMARY, `${md}\n`);
  log.line(`\n${shownPath(ctx, join(opts.crossDir, `check-${name}.md`))}`);

  const failures = rows.flatMap((r) => Object.entries(r.cells).filter(([, c]) => c.status === "failed").map(([k]) => `${r.producer}/${k}`))
    .concat(Object.entries(here).filter(([, c]) => c.status === "failed").map(([k]) => `${name}/${k}`));
  if (failures.length) fail(`cross check on ${name}: ${failures.length} failure(s): ${failures.join(", ")}`);
}

const CELLS = ["tables", "dump", "read", "ice", "pkgs", "install"];
const cellText = (c) => (!c ? "" : c.status === "failed" ? `**FAILED** ${c.text}` : c.status === "ok" ? `ok, ${c.text}` : c.text);

function checkMarkdown(r) {
  const used = CELLS.filter((k) => r.rows.some((row) => row.cells[k]));
  const lines = [`### Cross test: read on ${r.consumer}`, "",
    `kompou of this machine: ${r.kompou} (${r.os}); reference: ${r.reference}; level ${r.level}`, "",
    `| producer | ${used.join(" | ")} |`, `| --- | ${used.map(() => "---").join(" | ")} |`];
  for (const row of r.rows) lines.push(`| ${row.producer} | ${used.map((k) => cellText(row.cells[k])).join(" | ")} |`);
  if (Object.keys(r.here).length) {
    lines.push("");
    for (const [k, c] of Object.entries(r.here)) lines.push(`- ${k}: ${cellText(c)}`);
  }
  return `${lines.join("\n")}\n`;
}

// ---- report

export async function report(ctx) {
  const dir = ctx.opts.crossDir;
  const checks = exists(dir) ? readdirSync(dir).filter((f) => /^check-.+\.json$/.test(f)).sort().map((f) => readJson(join(dir, f))) : [];
  if (!checks.length) fail(`no check-*.json in ${shownPath(ctx, dir)}: run check first`);
  const names = [...new Set(checks.flatMap((c) => c.rows.map((r) => r.producer)))].sort((a, b) => (a === REFERENCE ? -1 : b === REFERENCE ? 1 : a.localeCompare(b)));
  const lines = ["## Cross test matrix", "",
    "Each row is a producer (the kompou that wrote the packages), each column a consumer (the kompou, and on Windows msi.dll,",
    `that read them). A cell lists what failed; ok means every check of that pair passed (${CELLS.join(", ")}).`, "",
    `| producer \\ consumer | ${checks.map((c) => c.consumer).join(" | ")} |`, `| --- | ${checks.map(() => "---").join(" | ")} |`];
  let failures = 0;
  for (const n of names) {
    const cells = checks.map((c) => {
      const row = c.rows.find((r) => r.producer === n);
      if (!row) return "—";
      const bad = Object.entries(row.cells).filter(([, x]) => x.status === "failed").map(([k]) => k);
      failures += bad.length;
      return bad.length ? `**FAILED**: ${bad.join(", ")}` : "ok";
    });
    lines.push(`| ${n}${n === checks[0].reference ? " (reference)" : ""} | ${cells.join(" | ")} |`);
  }
  const here = checks.filter((c) => Object.keys(c.here).length);
  if (here.length) {
    lines.push("", "On the consumer itself:", "");
    for (const c of here) {
      for (const [k, x] of Object.entries(c.here)) {
        if (x.status === "failed") failures++;
        lines.push(`- ${c.consumer}, ${k}: ${cellText(x)}`);
      }
    }
  }
  const md = `${lines.join("\n")}\n`;
  writeFileSync(join(dir, "report.md"), md);
  if (process.env.GITHUB_STEP_SUMMARY) appendFileSync(process.env.GITHUB_STEP_SUMMARY, `${md}\n`);
  ctx.log.line(md);
  if (failures) fail(`the cross test matrix has ${failures} failure(s)`);
}

// ---- fetch

export async function fetch(ctx) {
  const { log, opts } = ctx;
  if (!which("gh")) fail("fetch needs the GitHub CLI (gh), signed in (gh auth login)");
  let id = opts.run;
  if (!id) {
    const sha = (await ctx.run("git", ["rev-parse", "HEAD"], { quiet: true })).out.trim();
    const r = await ctx.run("gh", ["run", "list", "--workflow", "test.yml", "--commit", sha, "--status", "success", "--limit", "1",
      "--json", "databaseId", "--jq", ".[0].databaseId"], { quiet: true });
    id = r.out.trim();
    if (!id || id === "null") fail(`no successful run of test.yml for ${sha.slice(0, 7)}: give --run <id> (gh run list --workflow test.yml)`);
  }
  const download = join(opts.crossDir, ".download");
  rmSync(download, { recursive: true, force: true });
  mkdirSync(download, { recursive: true });
  log.line(`run ${id}: downloading the artifacts cross-*`);
  await ctx.run("gh", ["run", "download", String(id), "--pattern", "cross-*", "--dir", download]);
  let count = 0;
  for (const a of readdirSync(download)) {
    if (!statSync(join(download, a)).isDirectory() || !exists(join(download, a, "meta.json"))) continue;
    const meta = readMeta(join(download, a, "meta.json"));
    rmSync(join(opts.crossDir, meta.name), { recursive: true, force: true });
    renameSync(join(download, a), join(opts.crossDir, meta.name));
    log.line(`  ${meta.name}: ${meta.kompou}, ${meta.definitions} definitions${meta.pkgs ? ", macOS packages" : ""}`);
    count++;
  }
  rmSync(download, { recursive: true, force: true });
  if (!count) fail(`run ${id} has no producers (artifacts cross-* with a meta.json)`);
}

