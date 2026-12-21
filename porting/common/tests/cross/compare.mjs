// The OS and backend cross test, step 2: compares the JSON documents
// of two directories of build-all.mjs (or of `kompou dump`), definition by definition.
//
//   node porting/common/tests/cross/compare.mjs <expected-dir> <actual-dir> --kind <kind> [--label <text>]
//       [--known <known-differences.txt>] [--require-all] [--strict] [--json <file>]
//
// <kind> picks the files: `tables` (<stem>.tables.json, what kompou lowered the definition to: OS-independent),
// `dump` (<stem>.dump.json, the package read back by `kompou dump --all`), or `<suffix>` for <stem>.<suffix>.json.
// The volatile summary properties (PackageCode, CreateTime, LastSaveTime) are left out. A stream that is a PE image on
// both sides ({ bytes, sha1, pe }: the CA host in the Binary table) is compared by its "pe", what the image means
// (src/msi/PeMeaning.h): Windows' UpdateResourceW and porting's Pe.cpp lay the same resources out differently.
//
// A definition built in <expected-dir> (build-all.json, exit code 0) must be built in <actual-dir> too, and its
// documents must be equal, apart from the differences known-differences.txt lists for this kind (and
// this label: one line `<kind>[@<label>] <stem or *> <path regex> # reason`, a path like
// tables.File.rows[0].FileSize). --require-all also fails on a definition that failed in <expected-dir>.
// A definition build-all.mjs skipped in <actual-dir> (no sample programs, no CA host there) is listed as skipped, and is
// a failure only with --strict. Exits with 1 on any other difference, and lists each one. --json writes the counts
// ({ compared, same, failures, skipped }) for scripts/test (the matrix of the cross test).
import { existsSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";

const argv = process.argv.slice(2);
const positional = [];
const opt = {};
for (let i = 0; i < argv.length; i++) {
  if (argv[i].startsWith("--")) {
    const key = argv[i].slice(2);
    opt[key] = key === "require-all" || key === "strict" ? true : argv[++i];
  } else positional.push(argv[i]);
}
if (positional.length !== 2 || !opt.kind) {
  console.error("usage: compare.mjs <expected-dir> <actual-dir> --kind tables|dump|<suffix> [--label <text>] [--known <file>] [--require-all]");
  process.exit(2);
}
const [expectedDir, actualDir] = positional;
const kind = opt.kind;
const label = opt.label || "";
const suffix = kind === "tables" ? "tables" : kind === "dump" ? "dump" : kind;

const known = [];
if (opt.known) {
  for (const [n, raw] of readFileSync(opt.known, "utf8").split("\n").entries()) {
    const line = raw.replace(/\s+#.*$/, "").trim();
    if (!line || line.startsWith("#")) continue;
    const m = line.match(/^(\S+?)(?:@(\S+))?\s+(\S+)\s+(\S+)$/);
    if (!m) throw new Error(`${opt.known}:${n + 1}: expected '<kind>[@<label>] <stem or *> <path regex>'`);
    known.push({ kind: m[1], label: m[2], stem: m[3], path: new RegExp(`^${m[4]}$`), used: false, line: n + 1 });
  }
}
const isKnown = (stem, path) => {
  const k = known.find((k) => k.kind === kind && (!k.label || k.label === label) && (k.stem === "*" || k.stem === stem) && k.path.test(path));
  if (k) k.used = true;
  return Boolean(k);
};

const results = (dir) => {
  const f = join(dir, "build-all.json");
  if (!existsSync(f)) throw new Error(`${f} not found`);
  return JSON.parse(readFileSync(f, "utf8"));
};
const expected = results(expectedDir);
const actual = results(actualDir);

const volatile = new Set(["PackageCode", "CreateTime", "LastSaveTime"]);
const normalize = (doc) => {
  if (doc.summary) for (const k of volatile) delete doc.summary[k];
  return doc;
};
const load = (dir, stem) => normalize(JSON.parse(readFileSync(join(dir, `${stem}.${suffix}.json`), "utf8")));

// The differences between two JSON values, as paths.
function diff(a, b, path, out) {
  if (out.length > 200) return;
  if (Array.isArray(a) && Array.isArray(b)) {
    for (let i = 0; i < Math.max(a.length, b.length); i++) {
      if (i >= a.length) out.push({ path: `${path}[${i}]`, expected: undefined, actual: b[i] });
      else if (i >= b.length) out.push({ path: `${path}[${i}]`, expected: a[i], actual: undefined });
      else diff(a[i], b[i], `${path}[${i}]`, out);
    }
  } else if (a && b && typeof a === "object" && typeof b === "object" && !Array.isArray(a) && !Array.isArray(b)) {
    if (a.pe && b.pe && "sha1" in a && "sha1" in b) return diff(a.pe, b.pe, path ? `${path}.pe` : "pe", out);
    for (const k of new Set([...Object.keys(a), ...Object.keys(b)])) {
      const p = path ? `${path}.${k}` : k;
      if (!(k in a)) out.push({ path: p, expected: undefined, actual: b[k] });
      else if (!(k in b)) out.push({ path: p, expected: a[k], actual: undefined });
      else diff(a[k], b[k], p, out);
    }
  } else if (JSON.stringify(a) !== JSON.stringify(b)) {
    out.push({ path, expected: a, actual: b });
  }
}
// Rows are compared by their position; a table whose rows differ in number is reported once.
function compareDocs(stem, a, b) {
  const out = [];
  diff(a, b, "", out);
  return out.filter((d) => !isKnown(stem, d.path));
}

const show = (v) => (v === undefined ? "(missing)" : JSON.stringify(v).slice(0, 300));
let failures = 0;
let compared = 0;
let same = 0;
const skipped = [];
for (const [stem, e] of Object.entries(expected)) {
  const a = actual[stem];
  if (e.skipped) {
    skipped.push(stem);
    console.log(`skipped  ${stem}: not built in ${expectedDir} (${e.skipped})`);
    if (opt.strict) failures++;
    continue;
  }
  if (a?.skipped) {
    skipped.push(stem);
    console.log(`skipped  ${stem}: not built in ${actualDir} (${a.skipped})`);
    if (opt.strict) failures++;
    continue;
  }
  if (e.exitCode !== 0) {
    if (opt["require-all"]) {
      console.log(`FAILED   ${stem}: not built in ${expectedDir}`);
      failures++;
    }
    continue;
  }
  if (!a || a.exitCode !== 0) {
    if (isKnown(stem, "(build)")) continue;
    console.log(`FAILED   ${stem}: built in ${expectedDir}, not in ${actualDir}`);
    if (a) console.log(a.output.replace(/^/gm, "           "));
    failures++;
    continue;
  }
  if (!existsSync(join(expectedDir, `${stem}.${suffix}.json`)) || !existsSync(join(actualDir, `${stem}.${suffix}.json`))) {
    console.log(`FAILED   ${stem}: no ${stem}.${suffix}.json in both directories`);
    failures++;
    continue;
  }
  compared++;
  const differences = compareDocs(stem, load(expectedDir, stem), load(actualDir, stem));
  if (differences.length === 0) {
    same++;
    console.log(`same     ${stem}`);
    continue;
  }
  failures++;
  console.log(`DIFFERS  ${stem}: ${differences.length}${differences.length > 200 ? "+" : ""} difference(s)`);
  for (const d of differences.slice(0, 20)) console.log(`           ${d.path}: ${show(d.expected)} -> ${show(d.actual)}`);
}
for (const k of known) {
  if (!k.used && k.kind === kind && (!k.label || k.label === label)) {
    console.log(`note: ${opt.known}:${k.line} matched nothing (remove it when the difference is gone)`);
  }
}
console.log(`compare (${kind}${label ? `@${label}` : ""}): ${compared} compared, ${failures} failure(s)` +
  (skipped.length ? `, ${skipped.length} skipped` : ""));
if (opt.json) writeFileSync(opt.json, JSON.stringify({ compared, same, failures, skipped }, null, 2) + "\n");
process.exit(failures ? 1 : 0);
