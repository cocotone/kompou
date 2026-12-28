// Checks the practices (practices/*.json, docs in practices/README.md):
//
//   node tools/check-practices.mjs [practice.json ...]      (default: every practices/*.json but the schema)
//
// 1. Each file against practices/practice.schema.json, with the part of JSON Schema (draft-07) the schema uses.
// 2. What the schema cannot say:
//    - every fact, source and target a practice refers to exists, and every fact and source is used;
//    - the ${...} placeholders of the product, folders, artifacts and checks name a parameter of type "name" (or ${archFolder},
//      in a target with archFolders), and archFolders has a folder for each value of the parameter that chooses the architectures;
//    - the supported targets are all for one platform, windows (a .msi), macos (a .pkg) or linux (a .deb, .rpm); a practice
//      for macOS gives product.identifier, one for Linux product.packageName, maintainer and license;
//    - every parent folder is a StandardDirectory of types/msi.d.ts (a MacFolder in a practice for macOS, not one for
//      the whole computer only in a location per user; a LinuxFolder in one for Linux, which has no location per user), and a folder given by a parameter is a folder parameter of
//      that target, documented in a restricted source (an SDK that is not public);
//    - the defaults of choice parameters are among their values;
//    - a dependency's knowledge file exists and has the strategies the practice uses and avoids;
//    - no source was checked after the practice's checkedOn;
//    - a fact from a restricted source (an SDK that is not public) says, in both languages, to look it up in the SDK.
// Exits 1 with the problems listed, else prints one line per practice.
import { readFileSync, readdirSync } from "node:fs";
import { basename, dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const dir = join(root, "practices");
const schema = JSON.parse(readFileSync(join(dir, "practice.schema.json"), "utf8"));
const files = process.argv.length > 2
  ? process.argv.slice(2).map((f) => resolve(f))
  : readdirSync(dir).filter((f) => f.endsWith(".json") && !f.endsWith(".schema.json")).sort().map((f) => join(dir, f));

// The standard folders of msi.d.ts (the union type StandardDirectory).
const dts = readFileSync(join(root, "types", "msi.d.ts"), "utf8");
const union = /export type StandardDirectory =([^;]*);/.exec(dts) || fail0("types/msi.d.ts has no StandardDirectory");
const standardFolders = new Set([...union[1].matchAll(/"([A-Za-z0-9_]+)"/g)].map((m) => m[1]));
// The folders of macOS (the union type MacFolder); those marked "per-machine packages only" have no place per user.
const macUnion = /export type MacFolder =([^;]*);/.exec(dts) || fail0("types/msi.d.ts has no MacFolder");
const macFolders = new Set([...macUnion[1].matchAll(/"([A-Za-z0-9_]+)"/g)].map((m) => m[1]));
const machineOnlyFolders = new Set(
  macUnion[1].split("\n").filter((l) => /per-machine packages only/.test(l)).map((l) => /"([A-Za-z0-9_]+)"/.exec(l)?.[1]).filter(Boolean));
// The folders of Linux (the union type LinuxFolder).
const linuxUnion = /export type LinuxFolder =([^;]*);/.exec(dts.replace(/\/\/[^\n]*/g, "")) || fail0("types/msi.d.ts has no LinuxFolder");
const linuxFolders = new Set([...linuxUnion[1].matchAll(/"([A-Za-z0-9_]+)"/g)].map((m) => m[1]));

function fail0(message) {
  console.error(`check-practices: ${message}`);
  process.exit(1);
}

// ---- 1. JSON Schema, the keywords practice.schema.json uses
function typeOf(v) {
  if (v === null) return "null";
  if (Array.isArray(v)) return "array";
  if (Number.isInteger(v)) return "integer";
  return typeof v;
}
function resolveRef(ref) {
  if (!ref.startsWith("#/")) throw new Error(`unsupported $ref ${ref}`);
  return ref.slice(2).split("/").reduce((o, k) => o[k], schema);
}
function validate(value, s, path, errors) {
  if (s.$ref) return validate(value, resolveRef(s.$ref), path, errors);
  const before = errors.length;
  if (s.type && !(typeOf(value) === s.type || (s.type === "number" && typeOf(value) === "integer"))) {
    errors.push(`${path}: is ${typeOf(value)}, not ${s.type}`);
    return;
  }
  if ("const" in s && value !== s.const) errors.push(`${path}: must be ${JSON.stringify(s.const)}`);
  if (s.enum && !s.enum.includes(value)) errors.push(`${path}: ${JSON.stringify(value)} is not one of ${s.enum.join(", ")}`);
  if (typeof value === "string") {
    if (s.minLength && value.length < s.minLength) errors.push(`${path}: is empty`);
    if (s.pattern && !new RegExp(s.pattern).test(value)) errors.push(`${path}: ${JSON.stringify(value)} does not match ${s.pattern}`);
  }
  if (Array.isArray(value)) {
    if (s.minItems && value.length < s.minItems) errors.push(`${path}: needs at least ${s.minItems} item(s)`);
    if (s.uniqueItems && new Set(value.map((v) => JSON.stringify(v))).size !== value.length) errors.push(`${path}: has duplicates`);
    if (s.items) value.forEach((v, i) => validate(v, s.items, `${path}[${i}]`, errors));
  }
  if (typeOf(value) === "object") {
    const keys = Object.keys(value);
    if (s.minProperties && keys.length < s.minProperties) errors.push(`${path}: needs at least ${s.minProperties} member(s)`);
    for (const r of s.required || []) if (!(r in value)) errors.push(`${path}: lacks ${r}`);
    for (const k of keys) {
      if (s.properties && k in s.properties) validate(value[k], s.properties[k], `${path}.${k}`, errors);
      else if (s.additionalProperties === false) errors.push(`${path}: unknown member ${k}`);
      else if (typeof s.additionalProperties === "object") validate(value[k], s.additionalProperties, `${path}.${k}`, errors);
    }
  }
  const passes = (o) => {
    const e = [];
    validate(value, o, path, e);
    return e.length === 0;
  };
  if (s.anyOf && !s.anyOf.some(passes)) errors.push(`${path}: matches none of the alternatives`);
  if (s.not && passes(s.not)) errors.push(`${path}: ${s.not.description || `has what it must not have (${JSON.stringify(s.not)})`}`);
  if (s.oneOf) {
    const passing = s.oneOf.filter((o) => {
      const e = [];
      validate(value, o, path, e);
      return e.length === 0;
    }).length;
    if (passing !== 1) errors.push(`${path}: matches ${passing} of the alternatives, not one`);
  }
  if (s.if && errors.length === before) {
    const e = [];
    validate(value, s.if, path, e);
    if (e.length === 0 && s.then) validate(value, s.then, path, errors);
  }
}

// ---- 2. What the schema cannot say
function consistency(p, errors) {
  // The platform: that of the supported targets, which must agree.
  const platforms = new Set(Object.values(p.targets).filter((t) => t.supported).map((t) => t.platform));
  if (platforms.size > 1) errors.push(`targets: the supported targets are for ${[...platforms].join(" and ")}; a practice is for one platform`);
  const platform = [...platforms][0] || "windows";
  if (!["windows", "macos", "linux"].includes(platform)) errors.push(`targets: Kompou makes no package for ${platform}`);
  const mac = platform === "macos", linux = platform === "linux";
  if (mac && !p.product?.identifier) errors.push("product.identifier: a practice for macOS gives the package identifier");
  if (!mac && p.product?.identifier) errors.push("product.identifier: only a practice for macOS has it");
  for (const k of ["packageName", "maintainer", "license"]) {
    if (linux && !p.product?.[k]) errors.push(`product.${k}: a practice for Linux gives it`);
    if (!linux && p.product?.[k]) errors.push(`product.${k}: only a practice for Linux has it`);
  }

  const factIds = new Set();
  for (const f of p.facts) {
    if (factIds.has(f.id)) errors.push(`facts: ${f.id} is there twice`);
    factIds.add(f.id);
    if (!(f.source in p.sources)) errors.push(`facts.${f.id}: no source ${f.source}`);
    // A fact from an SDK that is not public tells the reader to look it up there.
    else if (p.sources[f.source].kind === "restricted" && !(/\bSDK\b/.test(f.en) && /SDK/.test(f.ja)))
      errors.push(`facts.${f.id}: its source ${f.source} is restricted, so en and ja must say to look it up in the SDK`);
  }
  const usedFacts = new Set();
  const useFacts = (where, ids) => {
    for (const id of ids || []) {
      if (!factIds.has(id)) errors.push(`${where}: no fact ${id}`);
      usedFacts.add(id);
    }
  };
  const usedSources = new Set(p.facts.map((f) => f.source));
  if (p.folderNames) {
    if (!(p.folderNames.source in p.sources)) errors.push(`folderNames: no source ${p.folderNames.source}`);
    usedSources.add(p.folderNames.source);
  }

  const names = new Set(Object.entries(p.parameters).filter(([, v]) => v.type === "name").map(([k]) => k));
  const folders = new Set(Object.entries(p.parameters).filter(([, v]) => v.type === "folder").map(([k]) => k));
  const usedFolders = new Set();
  for (const [k, v] of Object.entries(p.parameters)) {
    const choice = v.type === "choice" || v.type === "choices";
    if (choice && !v.values) errors.push(`parameters.${k}: a ${v.type} needs values`);
    if (!choice && v.values) errors.push(`parameters.${k}: a ${v.type} has no values`);
    if (v.target && !(v.target in p.targets)) errors.push(`parameters.${k}.target: no target ${v.target}`);
    if (v.source !== undefined && v.type !== "folder") errors.push(`parameters.${k}.source: only a folder has a source`);
    if (v.type === "folder") {
      // A folder is entered by the user because no public documentation gives it: its source is an SDK that is not
      // public (restricted), and the title tells where to look.
      const source = p.sources[v.source];
      if (!source) errors.push(`parameters.${k}.source: no source ${v.source}`);
      else if (source.kind !== "restricted") errors.push(`parameters.${k}.source: ${v.source} is public, so give the folder as parent and path`);
      usedSources.add(v.source);
      if (!/\bSDK\b/.test(v.title.en) || !/SDK/.test(v.title.ja)) errors.push(`parameters.${k}.title: must say, in en and ja, that the folder comes from the SDK`);
    }
    if (v.default !== undefined) {
      const defaults = Array.isArray(v.default) ? v.default : [v.default];
      if (Array.isArray(v.default) !== (v.type === "choices")) errors.push(`parameters.${k}: the default of a ${v.type} must be ${v.type === "choices" ? "a list" : "one value"}`);
      for (const d of defaults) if (v.values && !v.values.includes(d)) errors.push(`parameters.${k}: the default ${d} is not one of its values`);
    }
  }
  const placeholders = (where, text, extra = []) => {
    for (const m of String(text).matchAll(/\$\{([^}]*)\}/g))
      if (!names.has(m[1]) && !extra.includes(m[1])) errors.push(`${where}: \${${m[1]}} is not a name parameter`);
  };
  if (p.product) for (const k of ["name", "manufacturer", "identifier", "packageName", "maintainer", "license"]) if (p.product[k]) placeholders(`product.${k}`, p.product[k]);
  const location = (where, loc, target, scope) => {
    if (loc.parameter !== undefined) {
      if (!folders.has(loc.parameter)) errors.push(`${where}.parameter: ${loc.parameter} is not a folder parameter`);
      else if (p.parameters[loc.parameter].target !== target)
        errors.push(`${where}.parameter: ${loc.parameter} is asked for target ${p.parameters[loc.parameter].target}, not ${target}`);
      usedFolders.add(loc.parameter);
      return;
    }
    if (mac && !macFolders.has(loc.parent)) errors.push(`${where}.parent: ${loc.parent} is not a MacFolder of types/msi.d.ts`);
    if (linux && !linuxFolders.has(loc.parent)) errors.push(`${where}.parent: ${loc.parent} is not a LinuxFolder of types/msi.d.ts`);
    if (linux && scope === "perUser") errors.push(`${where}: a Linux package installs for the whole computer`);
    if (!mac && !linux && !standardFolders.has(loc.parent)) errors.push(`${where}.parent: ${loc.parent} is not a StandardDirectory of types/msi.d.ts`);
    if (mac && scope === "perUser" && machineOnlyFolders.has(loc.parent))
      errors.push(`${where}.parent: ${loc.parent} is for packages per machine only`);
    loc.path.forEach((n, i) => placeholders(`${where}.path[${i}]`, n));
  };
  const scopes = p.parameters.scope?.values || ["perMachine", "perUser"];
  const install = (where, inst, target) => {
    for (const [scope, loc] of Object.entries(inst)) {
      if (!scopes.includes(scope)) errors.push(`${where}.${scope}: not a value of the scope parameter`);
      location(`${where}.${scope}`, loc, target, scope);
    }
  };

  for (const [scope, sc] of Object.entries(p.scopes || {})) {
    if (!scopes.includes(scope)) errors.push(`scopes.${scope}: not a value of the scope parameter`);
    useFacts(`scopes.${scope}.facts`, sc.facts);
  }
  // The architectures: a choice or choices among those of archFolders. A Linux package is for one, product.platform.
  const archNames = new Set(Object.values(p.targets).flatMap((t) => Object.keys(t.artifact?.archFolders || {})));
  const archParameter = Object.entries(p.parameters).find(([, v]) => v.values?.length && v.values.every((a) => archNames.has(a)));
  const archs = archParameter?.[1].values || p.parameters.archs?.values;
  if (linux && archParameter && archParameter[1].type !== "choice") errors.push(`parameters.${archParameter[0]}: a Linux package is for one architecture, so it is a choice`);
  if (linux) for (const a of archs || []) if (!["x64", "arm64", "x86"].includes(a)) errors.push(`parameters.${archParameter[0]}: ${a} is not a product.platform`);
  for (const [id, t] of Object.entries(p.targets)) {
    const where = `targets.${id}`;
    useFacts(`${where}.facts`, t.facts);
    useFacts(`${where}.requires`, t.requires);
    if (t.install) install(`${where}.install`, t.install, id);
    const a = t.artifact;
    if (!a) continue;
    const extra = a.archFolders ? ["archFolder"] : [];
    for (const k of ["name", "binary"]) if (a[k]) placeholders(`${where}.artifact.${k}`, a[k], extra);
    if (a.kind === "bundle" && a.binary && !a.binary.includes("${archFolder}") && a.archFolders)
      errors.push(`${where}.artifact.binary: has archFolders but no \${archFolder}`);
    if (a.kind === "file" && (a.binary || a.archFolders)) errors.push(`${where}.artifact: a file has no binary or archFolders`);
    if (a.archFolders && archs)
      for (const arch of archs) if (!(arch in a.archFolders)) errors.push(`${where}.artifact.archFolders: no folder for ${arch}`);
    if (a.archFolders && archs)
      for (const arch of Object.keys(a.archFolders)) if (!archs.includes(arch)) errors.push(`${where}.artifact.archFolders: ${arch} is not a value of archs`);
  }
  const supported = new Set(Object.entries(p.targets).filter(([, t]) => t.supported).map(([k]) => k));
  for (const [id, c] of Object.entries(p.content || {})) {
    useFacts(`content.${id}.facts`, c.facts);
    install(`content.${id}.install`, c.install);
    for (const t of c.for) if (!supported.has(t)) errors.push(`content.${id}.for: ${t} is not a supported target`);
  }
  for (const [id, d] of Object.entries(p.dependencies || {})) {
    useFacts(`dependencies.${id}.facts`, d.facts);
    let knowledge;
    try {
      knowledge = JSON.parse(readFileSync(join(root, d.knowledge), "utf8"));
    } catch (e) {
      errors.push(`dependencies.${id}.knowledge: ${d.knowledge} cannot be read (${e.message})`);
      continue;
    }
    for (const s of [...d.use, ...d.avoid])
      if (!(s in (knowledge.strategies || {}))) errors.push(`dependencies.${id}: ${d.knowledge} has no strategy ${s}`);
    for (const s of d.use) if (d.avoid.includes(s)) errors.push(`dependencies.${id}: ${s} is both used and avoided`);
  }
  const checkIds = new Set();
  for (const c of p.checks) {
    const where = `checks.${c.id}`;
    if (checkIds.has(c.id)) errors.push(`${where}: is there twice`);
    checkIds.add(c.id);
    useFacts(`${where}.fact`, [c.fact]);
    for (const t of c.targets) if (!supported.has(t)) errors.push(`${where}.targets: ${t} is not a supported target`);
    if (c.path) placeholders(`${where}.path`, c.path, ["archFolder"]);
    if (["bundleLayout", "fileAt", "fileNotAt"].includes(c.kind) && !c.path) errors.push(`${where}: a ${c.kind} check needs path`);
  }

  for (const k of folders) if (!usedFolders.has(k)) errors.push(`parameters.${k}: no install location uses this folder`);
  for (const id of factIds) if (!usedFacts.has(id)) errors.push(`facts.${id}: is not used by a scope, target, content, dependency or check`);
  for (const [k, s] of Object.entries(p.sources)) {
    if (!usedSources.has(k)) errors.push(`sources.${k}: no fact uses it`);
    if (s.checkedOn > p.checkedOn) errors.push(`sources.${k}: checked on ${s.checkedOn}, after the practice's checkedOn ${p.checkedOn}`);
  }
}

let failed = false;
for (const file of files) {
  const errors = [];
  let p;
  try {
    p = JSON.parse(readFileSync(file, "utf8"));
  } catch (e) {
    errors.push(`not JSON: ${e.message}`);
  }
  if (p) {
    validate(p, schema, "$", errors);
    if (!errors.length) consistency(p, errors);
    if (p.id && basename(file) !== `${p.id}.json`) errors.push(`id ${p.id} does not match the file name`);
  }
  if (errors.length) {
    failed = true;
    console.error(`${basename(file)}:\n  ${errors.join("\n  ")}`);
  } else {
    console.log(`${basename(file)}: ok (${p.facts.length} facts from ${Object.keys(p.sources).length} sources, ` +
      `${Object.keys(p.targets).length} targets, ${p.checks.length} checks; checked on ${p.checkedOn})`);
  }
}
process.exit(failed ? 1 : 0);
