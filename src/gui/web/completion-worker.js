// kompou-gui's code completion, the worker: TypeScript's language service (typescript.js, the global TS) over the
// definition being edited. completion.js starts it, with typescript.js before this file, and sends:
//
//   { type: "init", types }                                  types/msi.d.ts of this kompou-gui, for "kompou"
//   { type: "complete", id, project, sources, files, file, pos, trigger }
//                                                            files: { path: text }, those new or changed since the last
//                                                            request; the answer's `missing` names imported files whose
//                                                            text the page has not sent yet
//   { type: "details", id, name }                            of an entry of the last completion
//
// Paths are relative to the project's folder, with "/". The worker reads nothing itself.
"use strict";

(() => {
  const { ts, libs } = TS;
  const PROJECT = "/project/";
  const LIB = "/lib/";
  const TYPES = "/kompou/msi.d.ts";

  const texts = new Map(); // absolute path -> { text, version }
  let project = null; // the entry's path: another one starts afresh
  let sources = new Set();
  let current = ""; // the file being completed
  let missing = new Set();
  let version = 0;
  let last = null; // { file, pos } of the last completion, for the details of its entries

  function setText(path, text) {
    if (texts.get(path)?.text !== text) texts.set(path, { text, version: String(++version) });
  }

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
    getScriptFileNames: () => (current ? [current, TYPES] : [TYPES]),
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
    current = PROJECT + m.file;
    missing = new Set();
    last = { file: current, pos: m.pos };
    const found = service.getCompletionsAtPosition(current, m.pos, { triggerCharacter: m.trigger });
    return { missing: [...missing], ...entries(found, m) };
  }

  function entries(found, m) {
    if (!found) return { options: [] };
    const text = texts.get(current).text;
    const string = found.entries.some(e => e.kind === ts.ScriptElementKind.string);
    // A value of a string type replaces the whole string; a name, what is typed of it.
    const span = found.optionalReplacementSpan ?? (string ? found.entries[0].replacementSpan : undefined);
    const from = span?.start ?? m.pos - /[\w$]*$/.exec(text.slice(0, m.pos))[0].length;
    return {
      from,
      to: string && span ? span.start + span.length : m.pos,
      string,
      options: found.entries.map(e => ({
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
