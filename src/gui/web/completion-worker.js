// kompou-gui's code completion, the worker: TypeScript's language service (typescript.js, the global TS) over the
// definition being edited. completion.js starts it, with typescript.js before this file, and sends:
//
//   { type: "init", types }                                  types/msi.d.ts of this kompou-gui, for "kompou"
//   { type: "complete", id, project, sources, files, file, pos, trigger, value, skip }
//                                                            files: { path: text }, those new or changed since the last
//                                                            request; the answer's `missing` names imported files whose
//                                                            text the page has not sent yet;
//                                                            value: only what the value at pos can be, not other names.
//                                                            In the path of a file, the answer has `path` (see pathAt)
//                                                            in place of options: the page lists the folder;
//                                                            skip: what the user turned off, of "paths" and "guids"
//   { type: "details", id, name }                            of an entry of the last completion
//
// Paths are relative to the project's folder, with "/". The worker reads nothing itself.
//
// A .json definition is the object that defineProduct() takes: it is completed as that argument in a TypeScript file made
// here (JSON_BEFORE + the text + JSON_AFTER), and the answers are brought back to JSON: names in quotes, and of the
// values only strings, true, false and null.
"use strict";

(() => {
  const { ts, libs } = TS;
  const PROJECT = "/project/";
  const LIB = "/lib/";
  const TYPES = "/kompou/msi.d.ts";
  // What only a .json definition can have (docs/definition.md, customActions).
  const JSON_TYPES = "/kompou/json.d.ts";
  const JSON_BEFORE = `import { defineProduct } from "kompou"; defineProduct(`;
  const JSON_AFTER = "\n);";

  // The strings that are paths of files, relative to the definition's folder (src/ir/FromJson.cpp, resolve()), as
  // <the type in msi.d.ts>.<key>, or a function's first argument: the extensions they usually have ([]: any), or null for
  // a folder. The values of icons and binaries are paths; the cells of raw tables, { file }, are found by their form.
  const PAGES = [".rtf", ".txt", ".html"];
  const PATHS = new Map(
    Object.entries({
      "ComponentSpec.file": [],
      "ComponentSpec.files": [],
      "FileSpec.source": [],
      "ProductDefinition.icons": [".ico", ".exe", ".dll"],
      "ProductDefinition.binaries": [],
      "ScriptCustomActionSpec.script": [".ts", ".mts", ".cts", ".js", ".mjs", ".cjs"],
      "UiSpec.license": [".rtf", ".txt", ".md"],
      "UiSpec.bannerBitmap": [".bmp"],
      "UiSpec.dialogBitmap": [".bmp"],
      "MacPkgSpec.welcome": PAGES,
      "MacPkgSpec.readme": PAGES,
      "MacPkgSpec.license": PAGES,
      "MacPkgSpec.conclusion": PAGES,
      "MacPkgSpec.background": [],
      "MacPkgSpec.preinstall": [],
      "MacPkgSpec.postinstall": [],
      "MacUninstallerSpec.script": [],
      "MacDmgSpec.background": [],
      "LinuxSpec.preinstall": [],
      "LinuxSpec.postinstall": [],
      "LinuxSpec.preremove": [],
      "LinuxSpec.postremove": [],
      "importDirectory()": null,
      "harvestDirectory()": null,
      "importRegFile()": [".reg"],
    }),
  );

  const texts = new Map(); // absolute path -> { text, version }
  let project = null; // the entry's path: another one starts afresh
  let sources = new Set();
  let current = ""; // the file being completed
  let missing = new Set();
  let skip = new Set(); // of the request being answered
  let version = 0;
  let last = null; // { file, pos } of the last completion, for the details of its entries

  function setText(path, text) {
    if (texts.get(path)?.text !== text) texts.set(path, { text, version: String(++version) });
  }

  setText(
    JSON_TYPES,
    `import "kompou";
declare module "kompou" {
  interface ScriptCustomActionSpec {
    /** The script itself, as \`kompou build\` bundles it, in place of \`script\`. */
    code?: string;
  }
}`,
  );

  /// The text of a file, or undefined if there is none. A project file the page has not sent is empty until it comes.
  function read(path) {
    const known = texts.get(path);
    if (known) return known.text;
    if (path.startsWith(LIB)) return libs[path.slice(LIB.length)];
    if (!path.startsWith(PROJECT) || !sources.has(path.slice(PROJECT.length))) return undefined;
    missing.add(path.slice(PROJECT.length));
    return "";
  }

  // What `kompou init` writes into tsconfig.json, without the DOM: definitions do not run in a browser.
  const options = {
    target: ts.ScriptTarget.ES2020,
    module: ts.ModuleKind.ESNext,
    moduleResolution: ts.ModuleResolutionKind.Bundler,
    lib: ["lib.es2020.d.ts"],
    types: [],
    strict: true,
    noEmit: true,
    allowJs: true,
  };

  const service = ts.createLanguageService({
    getCompilationSettings: () => options,
    getScriptFileNames: () => [...(current ? [current] : []), TYPES, ...(current.endsWith(".json.ts") ? [JSON_TYPES] : [])],
    getScriptVersion: path => texts.get(path)?.version ?? "0",
    getScriptSnapshot(path) {
      const text = read(path);
      return text === undefined ? undefined : ts.ScriptSnapshot.fromString(text);
    },
    getCurrentDirectory: () => PROJECT,
    getDefaultLibFileName: () => LIB + "lib.es2020.d.ts",
    fileExists: path =>
      texts.has(path) ||
      (path.startsWith(LIB) && path.slice(LIB.length) in libs) ||
      (path.startsWith(PROJECT) && sources.has(path.slice(PROJECT.length))),
    readFile: read,
  });

  function complete(m) {
    if (m.project !== project) {
      for (const path of [...texts.keys()]) if (path.startsWith(PROJECT)) texts.delete(path);
      project = m.project;
    }
    sources = new Set(m.sources);
    for (const [path, text] of Object.entries(m.files)) setText(PROJECT + path, text);
    missing = new Set();
    skip = new Set(m.skip);
    const r = /\.json$/i.test(m.file) ? completeJson(m) : completeScript(m);
    return { ...r, missing: [...missing] };
  }

  function ask(pos, trigger) {
    last = { file: current, pos };
    return service.getCompletionsAtPosition(current, pos, { triggerCharacter: trigger, quotePreference: "double" });
  }

  function completeScript(m) {
    current = PROJECT + m.file;
    const path = !m.value && pathAt(m.pos);
    if (path) return { options: [], path };
    const guid = !m.value && guidAt(m.pos);
    if (guid) return guid;
    const found = ask(m.pos, m.trigger);
    const r = entries(found, m.pos);
    if (!found || found.isMemberCompletion || r.string) return m.value ? { options: [] } : r;
    const text = texts.get(current).text;
    addValues(r, text, m.pos, t => setText(current, t));
    setText(current, text);
    if (m.value) r.options = r.options.filter(o => o.value);
    return r;
  }

  function completeJson(m) {
    const json = texts.get(PROJECT + m.file).text;
    const pos = JSON_BEFORE.length + m.pos;
    const set = text => setText(current, JSON_BEFORE + text + JSON_AFTER);
    current = PROJECT + m.file + ".ts";
    set(json);
    const path = !m.value && pathAt(pos);
    if (path) return { options: [], path: { ...path, from: path.from - JSON_BEFORE.length, to: path.to - JSON_BEFORE.length } };
    const guid = !m.value && guidAt(pos);
    if (guid) return { ...guid, from: guid.from - JSON_BEFORE.length, to: guid.to - JSON_BEFORE.length };
    const found = ask(pos, m.trigger);
    if (!found) return { options: [] };
    let r = entries(found, pos);
    const span = found.optionalReplacementSpan;
    if (found.isMemberCompletion && span && texts.get(current).text[span.start - 1] === '"') {
      // A name in quotes. TypeScript lists all names there, those the object has included: ask again with a plain name in
      // the place of the string, for the names that are left, the required ones first.
      const from = span.start - 1 - JSON_BEFORE.length;
      const end = from + 1 + span.length;
      const to = json[end] === '"' ? end + 1 : end;
      set(json.slice(0, from) + "x".repeat(to - from) + json.slice(to));
      r = { ...entries(ask(pos), pos), from: r.from, to: span.start + span.length, string: true };
    } else if (found.isMemberCompletion) {
      for (const o of r.options) o.insert = JSON.stringify(o.label);
    } else if (!r.string) {
      addValues(r, json, m.pos, set);
      r.options = r.options.filter(o => o.value);
    }
    return { ...r, from: r.from - JSON_BEFORE.length, to: r.to - JSON_BEFORE.length };
  }

  /// The innermost node of the current file at `at`.
  function nodeAt(at) {
    const find = node => ts.forEachChild(node, c => (c.pos <= at && at <= c.end ? (find(c) ?? c) : undefined));
    return find(service.getProgram().getSourceFile(current));
  }

  /// The part between two "/" of a file's path that `at` is in: { folder: what is before it, from, to: the part and the
  /// rest of the string, quote, extensions: as in PATHS }. Undefined anywhere else.
  function pathAt(at) {
    if (skip.has("paths")) return undefined;
    const node = nodeAt(at);
    if (!node || !ts.isStringLiteralLike(node)) return undefined;
    const text = texts.get(current).text;
    const start = node.getStart();
    const quote = text[start];
    const closed = node.end - start > 1 && text[node.end - 1] === quote;
    if (at <= start || (closed && at === node.end)) return undefined;
    const extensions = pathExtensions(node);
    if (extensions === undefined) return undefined;
    const typed = text.slice(start + 1, at);
    if (typed.includes("\\")) return undefined;
    const from = start + 1 + typed.lastIndexOf("/") + 1;
    return { folder: text.slice(start + 1, from), from, to: closed ? node.end - 1 : at, quote, extensions };
  }

  /// A new GUID as an entry for the string that `at` is in, when a GUID goes there and the string is still empty: one that
  /// has a GUID keeps it (an upgradeCode must never change). Undefined anywhere else.
  function guidAt(at) {
    if (skip.has("guids")) return undefined;
    const node = nodeAt(at);
    if (!node || !ts.isStringLiteralLike(node) || at <= node.getStart()) return undefined;
    const from = node.getStart() + 1;
    const typed = /^\{?\}?(?=["'`]|$)/m.exec(texts.get(current).text.slice(from))?.[0];
    if (typed === undefined || at > from + typed.length) return undefined;
    const type = service.getProgram().getTypeChecker().getContextualType(node);
    if (!type || !(type.isUnion() ? type.types : [type]).some(isGuid)) return undefined;
    return { from, to: from + typed.length, string: true, options: [{ label: newGuid(), detail: "new GUID", type: "value", boost: 20 }] };
  }

  // The type Guid by its form, `{${string}-${string}-...}`: the checker does not keep the name of such a type.
  const isGuid = type => !!(type.flags & ts.TypeFlags.TemplateLiteral) && type.texts.join("") === "{----}";

  /// As `kompou guid` prints them: random (version 4), upper case, in braces.
  function newGuid() {
    const b = crypto.getRandomValues(new Uint8Array(16));
    b[6] = (b[6] & 0x0f) | 0x40;
    b[8] = (b[8] & 0x3f) | 0x80;
    const hex = [...b].map(x => x.toString(16).padStart(2, "0")).join("").toUpperCase();
    return `{${hex.replace(/^(.{8})(.{4})(.{4})(.{4})/, "$1-$2-$3-$4-")}}`;
  }

  /// PATHS' extensions of the path that the expression `node` stands for, or undefined if it is not one.
  function pathExtensions(node) {
    let { parent } = node;
    if (ts.isCallExpression(parent))
      return parent.arguments[0] === node && ts.isIdentifier(parent.expression) ? PATHS.get(parent.expression.text + "()") : undefined;
    let value = node;
    if (ts.isArrayLiteralExpression(parent)) (value = parent), (parent = parent.parent);
    if (!ts.isPropertyAssignment(parent) || parent.initializer !== value) return undefined;
    const key = declaredAs(parent);
    if (key) {
      if (/^(Cell|\w+Row)\.file$/.test(key)) return [];
      return (value !== node) === (key === "ComponentSpec.files") ? PATHS.get(key) : undefined;
    }
    // An id of icons or binaries.
    const map = parent.parent.parent;
    const of = value === node && ts.isPropertyAssignment(map) && declaredAs(map);
    return /\.(icons|binaries)$/.test(of) ? PATHS.get(of) : undefined;
  }

  /// Where msi.d.ts declares the key of a property: "<type>.<key>". Undefined for an id.
  function declaredAs(property) {
    const type = service.getProgram().getTypeChecker().getContextualType(property.parent);
    const name = ts.isStringLiteralLike(property.name) || ts.isIdentifier(property.name) ? property.name.text : "";
    for (const t of !type ? [] : type.isUnion() ? type.types : [type]) {
      const declaration = t.getProperty(name)?.declarations?.find(ts.isPropertySignature);
      if (!declaration) continue;
      let owner = declaration.parent;
      while (owner && !ts.isInterfaceDeclaration(owner) && !ts.isTypeAliasDeclaration(owner)) owner = owner.parent;
      return `${owner?.name.text}.${name}`;
    }
    return undefined;
  }

  /// Puts what the value at `pos` of `text` can be, from the type expected there, before the names in scope: the strings
  /// (already in r.options, in quotes), true, false and null, a new GUID, the quotes of a file's path, and the brackets of an object or an
  /// array. They are marked `value`. `set` stores a changed text.
  function addValues(r, text, pos, set) {
    for (const o of r.options) {
      if (o.type !== ts.ScriptElementKind.string) continue;
      // CodeMirror compares what is typed with the label: without the quotes, so that M finds "Main".
      Object.assign(o, { value: true, boost: o.boost + 20, displayLabel: o.label, insert: o.label, label: o.label.replace(/^["'`]|["'`]$/g, "") });
    }
    // The type is that of a name in the value's place.
    if (!/[\w$]/.test(text[pos - 1] ?? "")) set(text.slice(0, pos) + "x" + text.slice(pos));
    const node = nodeAt(pos + (current.endsWith(".json.ts") ? JSON_BEFORE.length : 0));
    if (!node || !ts.isIdentifier(node)) return;
    const isPath = pathExtensions(node) !== undefined;
    const isValue = (ts.isPropertyAssignment(node.parent) && node.parent.initializer === node) || ts.isArrayLiteralExpression(node.parent);
    const checker = service.getProgram().getTypeChecker();
    const type = isValue && checker.getContextualType(node);
    if (!type && !isPath) return;
    const isObject = t => !!(t.flags & ts.TypeFlags.Object) || (t.isIntersection() && t.types.every(isObject));
    const values = new Set();
    if (isPath) values.add('" "');
    for (const t of !type ? [] : type.isUnion() ? type.types : [type]) {
      const name = checker.typeToString(t);
      if (isGuid(t)) {
        if (skip.has("guids")) continue;
        const label = newGuid();
        r.options.push({ label, displayLabel: `"${label}"`, insert: `"${label}"`, detail: "new GUID", type: "value", value: true, boost: 21 });
      } else if (name === "boolean") values.add("true").add("false");
      else if (/^(true|false|null)$/.test(name)) values.add(name);
      else if (checker.isArrayType(t) || checker.isTupleType(t)) values.add("[ ]");
      else if (isObject(t) && !t.getCallSignatures().length) values.add("{ }");
    }
    r.options = r.options.filter(o => !values.has(o.label));
    for (const label of values) r.options.push({ label, type: "value", value: true, boost: label === '" "' ? 21 : 20 });
  }

  function entries(found, pos) {
    if (!found) return { options: [] };
    const text = texts.get(current).text;
    const span = found.optionalReplacementSpan ?? found.entries[0]?.replacementSpan;
    // Inside quotes, the whole string is replaced; elsewhere, what is typed of a name.
    const string = !!span && /["'`]/.test(text[span.start - 1] ?? "") && found.entries.some(e => e.kind === ts.ScriptElementKind.string);
    const from = span?.start ?? pos - /[\w$]*$/.exec(text.slice(0, pos))[0].length;
    return {
      from,
      to: string ? span.start + span.length : pos,
      string,
      // Not the words of a JavaScript file that TypeScript lists where it knows no type ("warning"), nor an empty name.
      options: found.entries.filter(e => e.kind !== ts.ScriptElementKind.warning && e.name).map(e => ({
        label: e.name,
        type: e.kind,
        // TypeScript's order: names in scope, the members an object must have, optional ones, then globals and keywords
        // (sortText "10" to "18"; "z" and more for deprecated ones). Among the values of a string type, those the file has
        // already come first: its own directories and features, before the folders of Windows.
        boost: /^1\d$/.test(e.sortText) ? 20 - e.sortText + (string && text.includes(e.name) ? 10 : 0) : -50,
      })),
    };
  }

  function details(m) {
    const d = last && service.getCompletionEntryDetails(last.file, last.pos, m.name, undefined, undefined, undefined, undefined);
    if (!d) return null;
    const plain = parts => ts.displayPartsToString(parts);
    return {
      signature: d.kind === ts.ScriptElementKind.string || d.kind === ts.ScriptElementKind.keyword ? "" : plain(d.displayParts),
      documentation: plain(d.documentation),
      tags: (d.tags ?? []).map(t => `@${t.name} ${plain(t.text)}`.trim()),
    };
  }

  self.onmessage = ({ data: m }) => {
    if (m.type === "init") {
      setText(TYPES, m.types);
      return;
    }
    try {
      self.postMessage({ id: m.id, result: m.type === "complete" ? complete(m) : details(m) });
    } catch (e) {
      self.postMessage({ id: m.id, error: String(e?.stack || e) });
    }
  };
})();
