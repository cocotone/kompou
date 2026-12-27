// kompou-gui Editor: edit the files of a package definition, build it, and read the diagnostics.
"use strict";

(() => {
  // ------------------------------------------------------------ code view
  // CodeMirror 6 (codemirror.js, the global CM: tools/bundle-codemirror.mjs). Each file keeps its own
  // EditorState, and with it its undo history, selection and folds; the view shows the current one.
  const language = new CM.Compartment();
  const whitespace = new CM.Compartment();
  const wrapping = new CM.Compartment();
  const look = new CM.Compartment();

  const highlightStyle = CM.HighlightStyle.define([
    { tag: [CM.tags.keyword, CM.tags.controlKeyword, CM.tags.operatorKeyword, CM.tags.definitionKeyword, CM.tags.moduleKeyword,
            CM.tags.bool, CM.tags.null, CM.tags.self], color: "var(--tok-keyword)" },
    { tag: [CM.tags.string, CM.tags.special(CM.tags.string), CM.tags.regexp], color: "var(--tok-string)" },
    { tag: [CM.tags.number], color: "var(--tok-number)" },
    { tag: [CM.tags.comment, CM.tags.lineComment, CM.tags.blockComment], color: "var(--tok-comment)", fontStyle: "italic" },
    { tag: [CM.tags.propertyName, CM.tags.definition(CM.tags.propertyName)], color: "var(--tok-prop)" },
    { tag: [CM.tags.invalid], color: "var(--err)" },
  ]);

  // The page's colours (style.css), light or dark, and the text as the user set it (codeText in app.js); `dark` only picks
  // CodeMirror's defaults for what is not set here.
  const editorTheme = ({ dark, size, spacing, line }) => CM.EditorView.theme({
    "&": { height: "100%", color: "var(--text)", backgroundColor: "var(--code-bg)", fontSize: size + "px" },
    "&.cm-focused": { outline: "none" },
    ".cm-scroller": { fontFamily: "var(--mono)", lineHeight: Math.round((size * line) / 10) + "px" },
    ".cm-content": { padding: "8px 0", caretColor: "var(--text)", letterSpacing: spacing ? spacing / 100 + "em" : "normal" },
    ".cm-line": { padding: "0 12px 0 4px" },
    ".cm-cursor, .cm-dropCursor": { borderLeftColor: "var(--text)" },
    "&.cm-focused > .cm-scroller > .cm-selectionLayer .cm-selectionBackground, .cm-selectionBackground, .cm-content ::selection":
      { backgroundColor: "var(--sel)" },
    ".cm-gutters": { backgroundColor: "var(--code-bg)", color: "var(--dim)", border: "none" },
    ".cm-lineNumbers .cm-gutterElement": { minWidth: "40px", padding: "0 8px 0 8px" },
    ".cm-activeLine": { backgroundColor: "var(--subtle-hover)" },
    ".cm-activeLineGutter": { backgroundColor: "transparent", color: "var(--text)" },
    ".cm-matchingBracket, &.cm-focused .cm-matchingBracket": { backgroundColor: "var(--accent-soft)", outline: "1px solid var(--dim)" },
    ".cm-selectionMatch": { backgroundColor: "var(--accent-soft)" },
    ".cm-searchMatch": { backgroundColor: "var(--warn-soft)", outline: "1px solid var(--warn)" },
    ".cm-searchMatch.cm-searchMatch-selected": { backgroundColor: "var(--sel)" },
    ".cm-trailingSpace": { backgroundColor: "var(--err-soft)" },
    ".cm-target": { backgroundColor: "var(--accent-soft)" },
    ".cm-panels": { backgroundColor: "var(--layer)", color: "var(--text)", fontSize: "13px" },
    ".cm-panels.cm-panels-bottom": { borderTop: "1px solid var(--stroke-divider)" },
    ".cm-panels.cm-panels-top": { borderBottom: "1px solid var(--stroke-divider)" },
    ".cm-tooltip": { backgroundColor: "var(--flyout)", color: "var(--text)", border: "1px solid var(--stroke-card)" },
    ".cm-tooltip.cm-tooltip-autocomplete > ul": { fontFamily: "var(--mono)", maxHeight: "16em" },
    ".cm-tooltip.cm-tooltip-autocomplete > ul > li": { padding: "2px 8px" },
    ".cm-tooltip.cm-tooltip-autocomplete > ul > li[aria-selected]": { backgroundColor: "var(--accent-soft)", color: "var(--text)" },
    ".cm-completionMatchedText": { textDecoration: "none", fontWeight: "600" },
    ".cm-tooltip.cm-completionInfo": { padding: "8px 12px", maxWidth: "420px" },
    ".completion-signature": { fontFamily: "var(--mono)", fontSize: "12px", overflowWrap: "anywhere" },
    ".completion-doc": { fontFamily: "var(--sans)", whiteSpace: "pre-wrap" },
    ".completion-signature + .completion-doc, .completion-doc + .completion-doc": { marginTop: "8px" },
    ".cm-foldPlaceholder": { backgroundColor: "var(--accent-soft)", border: "none", color: "var(--muted)" },
  }, { dark });

  // One theme for each look: a theme is a style sheet that stays in the page.
  const themes = new Map();
  function currentTheme() {
    const now = { dark: theme.dark(), size: codeText.get("size"), spacing: codeText.get("spacing"), line: codeText.get("line") };
    const key = JSON.stringify(now);
    if (!themes.has(key)) themes.set(key, editorTheme(now));
    return themes.get(key);
  }

  // A line a diagnostic's "Line n" led to, shown for a moment.
  const setTarget = CM.StateEffect.define();
  const targetLine = CM.StateField.define({
    create: () => CM.Decoration.none,
    update(marks, tr) {
      marks = marks.map(tr.changes);
      for (const e of tr.effects) if (e.is(setTarget)) marks = e.value == null ? CM.Decoration.none :
        CM.Decoration.set([CM.Decoration.line({ class: "cm-target" }).range(e.value)]);
      return marks;
    },
    provide: f => CM.EditorView.decorations.from(f),
  });

  function languageFor(path) {
    if (/\.(ts|mts|cts)$/i.test(path)) return CM.javascript({ typescript: true });
    if (/\.(js|mjs|cjs)$/i.test(path)) return CM.javascript();
    if (/\.json$/i.test(path)) return CM.json();
    return [];
  }

  /// The project for completion.js, or null when no file of the project is shown or completion is turned off.
  function completionProject() {
    if (!completion.enabled()) return null;
    if (!E.entry || !/\.([mc]?[jt]s|json)$/i.test(E.current || "") || !E.current.startsWith(E.root + "\\")) return null;
    return {
      id: E.entry,
      file: slashes(E.current.slice(E.root.length + 1)),
      sources: E.sources.map(slashes),
      stamp: rel => docOf(abs(rel)) ?? E.times[abs(rel)],
      async text(rel) {
        const doc = docOf(abs(rel));
        return doc ? doc.toString() : ((await host.call("readText", abs(rel))).text ?? "");
      },
      list: folder => host.call("listFolder", E.entry, folder),
    };
  }

  /// Loads what the first completion in the file shown needs.
  function prepareCompletion() {
    const project = completionProject();
    if (project) completion.prepare(project);
  }

  const wrappingExtension = () => (codeText.get("wrap") ? CM.EditorView.lineWrapping : []);
  const whitespaceExtension = () => (codeText.get("whitespace") ? [CM.highlightWhitespace(), CM.highlightTrailingWhitespace()] : []);

  function newState(path, text) {
    return CM.EditorState.create({
      doc: text,
      extensions: [
        CM.lineNumbers(),
        CM.highlightActiveLineGutter(),
        CM.foldGutter(),
        CM.lintGutter(),
        CM.highlightSpecialChars(),
        CM.history(),
        CM.drawSelection(),
        CM.dropCursor(),
        CM.EditorState.allowMultipleSelections.of(true),
        CM.indentOnInput(),
        CM.indentUnit.of("  "),
        CM.EditorState.tabSize.of(2),
        CM.syntaxHighlighting(highlightStyle),
        CM.bracketMatching(),
        CM.closeBrackets(),
        CM.autocompletion({ override: [completion.source(completionProject)], icons: false }),
        CM.rectangularSelection(),
        CM.crosshairCursor(),
        CM.highlightActiveLine(),
        CM.highlightSelectionMatches(),
        CM.keymap.of([
          ...CM.closeBracketsKeymap,
          ...CM.defaultKeymap,
          ...CM.searchKeymap,
          ...CM.historyKeymap,
          ...CM.foldKeymap,
          ...CM.lintKeymap,
          { key: "Tab", run: CM.acceptCompletion },
          CM.indentWithTab,
        ]),
        language.of(languageFor(path)),
        whitespace.of(whitespaceExtension()),
        wrapping.of(wrappingExtension()),
        look.of(currentTheme()),
        targetLine,
        CM.EditorView.updateListener.of(onUpdate),
      ],
    });
  }

  // The settings that are the same for every file, applied to the state the view shows.
  function applySettings() {
    view.dispatch({ effects: [whitespace.reconfigure(whitespaceExtension()), wrapping.reconfigure(wrappingExtension()), look.reconfigure(currentTheme())] });
  }

  let view = null;

  // -------------------------------------------------- diagnostics -> location
  function escapeRe(s) {
    return s.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
  }

  /// Finds the line a diagnostic is about: "file:line:col" in the message (esbuild), otherwise the
  /// keys of its `where` path (components.App.files[0]) searched in order in the entry file.
  /// The end of the value that starts at `i` (after a key's colon): the matching bracket of an
  /// object or array, otherwise the end of the line. Strings and comments are skipped.
  function valueEnd(text, i) {
    while (i < text.length && /\s/.test(text[i])) ++i;
    if (text[i] !== "{" && text[i] !== "[") {
      const nl = text.indexOf("\n", i);
      return nl < 0 ? text.length : nl;
    }
    let depth = 0;
    for (; i < text.length; ++i) {
      const c = text[i];
      if (c === '"' || c === "'" || c === "`") {
        for (++i; i < text.length && text[i] !== c; ++i) if (text[i] === "\\") ++i;
      } else if (c === "/" && text[i + 1] === "/") {
        i = text.indexOf("\n", i);
        if (i < 0) return text.length;
      } else if (c === "/" && text[i + 1] === "*") {
        i = text.indexOf("*/", i + 2);
        if (i < 0) return text.length;
        ++i;
      } else if (c === "{" || c === "[") {
        ++depth;
      } else if (c === "}" || c === "]") {
        if (--depth === 0) return i;
      }
    }
    return text.length;
  }

  /// Resolves "." and ".." in a Windows path.
  function normalizePath(p) {
    const out = [];
    for (const part of p.replace(/\//g, "\\").split("\\")) {
      if (part === "." || part === "") continue;
      if (part === "..") out.pop();
      else out.push(part);
    }
    return (p.startsWith("\\\\") ? "\\\\" : "") + out.join("\\");
  }

  /// The project file a path printed by esbuild refers to. esbuild prints paths relative to the
  /// working folder of kompou-gui; when that does not lead to a project file, match the file name.
  function resolveReported(file) {
    const candidates = /^[A-Za-z]:/.test(file) ? [file] : [App.info.cwd + "\\" + file, E.root + "\\" + file];
    const known = E.sources.map(abs);
    for (const c of candidates) {
      const n = normalizePath(c);
      const hit = known.find(k => k.toLowerCase() === n.toLowerCase());
      if (hit) return hit;
    }
    const byName = known.filter(k => basename(k).toLowerCase() === basename(file).toLowerCase());
    return byName.length === 1 ? byName[0] : normalizePath(candidates[0]);
  }

  function locate(diag, entryText) {
    const m = /([A-Za-z]:[\\/][^\s:]+|[^\s:"']+)\.(ts|mts|cts|js|mjs|cjs|json):(\d+):(\d+)/.exec(diag.message || "");
    if (m) return { file: resolveReported(m[1] + "." + m[2]), line: +m[3], col: +m[4] };
    const where = diag.where || "";
    if (!where || where.startsWith("-")) return null;
    const tokens = where.split(/\.|\[(\d+)\]/).filter(t => t && !/^\d+$/.test(t));
    let pos = -1;
    let from = 0;
    let to = entryText.length;
    for (const tok of tokens) {
      const re = new RegExp(`(^|[^\\w$])(["']?)${escapeRe(tok)}\\2\\s*:`, "gm");
      re.lastIndex = from;
      let hit = re.exec(entryText);
      if (hit && hit.index >= to) hit = null;
      if (!hit) {
        // An id given as a value ({ id: "App" }) rather than as a key.
        const re2 = new RegExp(`["']${escapeRe(tok)}["']`, "g");
        re2.lastIndex = from;
        hit = re2.exec(entryText);
        if (hit && hit.index >= to) hit = null;
        if (hit) hit = { index: hit.index, 1: "" };
      }
      if (hit) {
        pos = hit.index + (hit[1] || "").length;
        from = pos + 1;
        to = valueEnd(entryText, entryText.indexOf(":", pos) + 1);
      }
    }
    if (pos < 0) return null;
    const before = entryText.slice(0, pos);
    const line = before.split("\n").length;
    return { file: null, line, col: pos - before.lastIndexOf("\n") };
  }

  // ----------------------------------------------------------------- state
  const E = {
    entry: null,          // absolute path of installer.ts
    root: null,           // its folder
    sources: [],          // relative paths of the files that can be edited here
    folders: new Map(),   // the folders shown open in the Project pane ("" is the root) -> the names in them
    treeHtml: "",         // what the Project pane shows
    buffers: new Map(),   // abs path -> { state, saved (the doc on disk), eol, mtime }
    current: null,        // abs path shown
    times: {},            // abs path -> mtime seen on disk
    building: false,
    buildAgain: false,
    lastBuild: null,
    marks: [],            // { file, line, col, severity, message }
    esbuild: "",
    pollTimer: 0,
    pollCount: 0,
    target: 0,
  };

  const els = {};

  function abs(rel) {
    return E.root + "\\" + rel.replace(/\//g, "\\");
  }

  function docOf(path) {
    const b = E.buffers.get(path);
    return !b ? null : path === E.current && view ? view.state.doc : b.state.doc;
  }

  function isDirty(path) {
    const b = E.buffers.get(path);
    return !!b && !docOf(path).eq(b.saved);
  }

  const unsaved = () => [...E.buffers.keys()].some(isDirty);

  /// The file's text as it is written: with the line ends it had when read (CRLF or LF).
  function textOf(path) {
    const b = E.buffers.get(path);
    const text = docOf(path).toString();
    return b.eol === "\n" ? text : text.split("\n").join(b.eol);
  }

  // ------------------------------------------------------------ code view
  function onUpdate(u) {
    if (u.docChanged) updateDirty();
    if (u.docChanged || u.selectionSet) cursorStatus();
  }

  /// The diagnostics of the build, on the lines of the file shown.
  function renderMarks() {
    if (!view) return;
    const doc = view.state.doc;
    const diagnostics = [];
    for (const m of E.marks) {
      if (m.file.toLowerCase() !== (E.current || "").toLowerCase() || m.line > doc.lines) continue;
      const line = doc.line(m.line);
      const from = Math.min(line.to, line.from + Math.max(0, m.col - 1));
      diagnostics.push({ from, to: line.to, severity: m.severity, message: m.message });
    }
    view.dispatch(CM.setDiagnostics(view.state, diagnostics));
  }

  function cursorStatus() {
    if (!view) return 1;
    const head = view.state.selection.main.head;
    const line = view.state.doc.lineAt(head);
    els.status.textContent = `Ln ${line.number}, Col ${head - line.from + 1}` + (E.current ? `   ·   ${E.current}` : "");
    return line.number;
  }

  function goTo(lineNumber, col = 1) {
    const doc = view.state.doc;
    const line = doc.line(Math.max(1, Math.min(lineNumber, doc.lines)));
    const pos = Math.min(line.to, line.from + Math.max(0, col - 1));
    view.dispatch({
      selection: { anchor: pos },
      effects: [CM.EditorView.scrollIntoView(pos, { y: "center" }), setTarget.of(line.from)],
    });
    view.focus();
    const target = line.from;
    setTimeout(() => {
      const field = view.state.field(targetLine);
      if (field.size && field.iter().from === target) view.dispatch({ effects: setTarget.of(null) });
    }, 2500);
  }

  // ---------------------------------------------------------------- files
  /// Reads a file of the project; null when the project was closed or another one opened meanwhile.
  async function loadBuffer(path) {
    const entry = E.entry;
    const r = await host.call("readText", path);
    if (E.entry !== entry) return null;
    if (r.error) throw new Error(r.error);
    const state = newState(path, r.text);
    const b = { state, saved: state.doc, eol: /\r\n/.test(r.text) ? "\r\n" : "\n", mtime: r.mtime };
    E.buffers.set(path, b);
    E.times[path] = r.mtime;
    return b;
  }

  async function show(path) {
    if (E.current && E.buffers.has(E.current)) E.buffers.get(E.current).state = view.state;
    let b = E.buffers.get(path);
    if (!b) {
      try {
        b = await loadBuffer(path);
      } catch (e) {
        toast(e.message);
        return;
      }
      if (!b) return;
    }
    E.current = path;
    view.setState(b.state);
    applySettings();
    els.fileName.textContent = basename(path);
    els.banner.hidden = true;
    renderMarks();
    renderSources();
    updateDirty();
    cursorStatus();
    prepareCompletion();
  }

  function updateDirty() {
    els.dirty.hidden = !isDirty(E.current);
    markSources();
    App.updateTitle();
  }

  async function save(path = E.current) {
    if (!path) return;
    const b = E.buffers.get(path);
    const doc = docOf(path);
    const r = await host.call("writeText", path, textOf(path));
    if (r.error) return toast(r.error);
    b.saved = doc;
    b.mtime = r.mtime;
    E.times[path] = r.mtime;
    updateDirty();
    if (els.autobuild.checked) build();
  }

  async function saveAll() {
    for (const [path, b] of E.buffers) {
      if (isDirty(path)) {
        const doc = docOf(path);
        const r = await host.call("writeText", path, textOf(path));
        if (r.error) {
          toast(r.error);
          return false;
        }
        b.saved = doc;
        b.mtime = r.mtime;
        E.times[path] = r.mtime;
      }
    }
    updateDirty();
    return true;
  }

  async function refreshSources() {
    const entry = E.entry;
    const sources = await host.call("listSources", entry);
    const entryRel = basename(entry);
    if (!sources.includes(entryRel)) sources.unshift(entryRel);
    // At first, the folders with files to edit are open.
    const open = new Set(E.folders.keys());
    if (!open.size) for (const rel of ["", ...sources.map(slashes)]) for (let f = rel; f; ) open.add((f = f.slice(0, Math.max(0, f.lastIndexOf("/")))));
    const listed = await Promise.all([...open].map(async f => [f, await host.call("listFolder", entry, f)]));
    if (E.entry !== entry) return; // closed, or another one opened, meanwhile
    E.sources = sources;
    // A folder opened or closed by the user meanwhile stays so.
    const first = !E.folders.size;
    for (const [folder, names] of listed) if (first || E.folders.has(folder)) E.folders.set(folder, names);
    renderSources();
  }

  const slashes = path => path.replace(/\\/g, "/");

  /// The files of the project's folder, to look at: only the definition's own files open, nothing can be changed here.
  /// Names that start with a dot are left out, as file managers do.
  function renderSources() {
    const editable = new Set(E.sources.map(slashes));
    const entry = basename(E.entry);
    const rows = (folder, depth) => {
      const names = E.folders.get(folder) || [];
      const path = name => (folder ? folder + "/" : "") + name;
      const byName = (a, b) => a.localeCompare(b, undefined, { numeric: true });
      const folders = names.filter(n => n.endsWith("/") && !n.startsWith(".")).map(n => n.slice(0, -1)).sort(byName);
      const files = names.filter(n => !n.endsWith("/") && (!n.startsWith(".") || editable.has(path(n)))).sort(byName);
      const style = `style="--depth: ${depth}"`;
      return folders.map(name => {
          const rel = path(name), open = E.folders.has(rel);
          return `<li><button class="nav-item folder" data-folder="${esc(rel)}" aria-expanded="${open}" ${style} title="${esc(abs(rel))}">` +
            `<span class="icon" aria-hidden="true">&#xE76C;</span><span class="name">${esc(name)}</span></button></li>` + (open ? rows(rel, depth + 1) : "");
        }).join("") +
        files.map(name => {
          const rel = path(name);
          return editable.has(rel)
            ? `<li><button class="nav-item" data-rel="${esc(rel)}" ${style} title="${esc(abs(rel))}"><span class="name">${esc(name)}</span>` +
              `<span class="dirty" hidden>●</span>${rel === entry ? `<span class="entry">entry</span>` : ""}</button></li>`
            : `<li><div class="nav-item other" ${style} title="${esc(abs(rel))}\nKompou does not edit this file."><span class="name">${esc(name)}</span></div></li>`;
        }).join("") +
        (names.length >= 2000 ? `<li><div class="nav-item other" ${style}><span class="name">(only the first 2000)</span></div></li>` : "");
    };
    const html = rows("", 0);
    if (html !== E.treeHtml) {
      // The row with the keyboard's focus keeps it.
      const key = b => b?.dataset?.folder ?? b?.dataset?.rel;
      const focused = els.sourceList.contains(document.activeElement) ? key(document.activeElement) : null;
      els.sourceList.innerHTML = E.treeHtml = html;
      if (focused != null) $$("button", els.sourceList).find(b => key(b) === focused)?.focus();
    }
    markSources();
  }

  /// Marks the file shown and those with unsaved changes in the Project pane.
  function markSources() {
    for (const b of $$("button[data-rel]", els.sourceList)) {
      const path = abs(b.dataset.rel);
      b.classList.toggle("active", path === E.current);
      $(".dirty", b).hidden = !isDirty(path);
    }
  }

  async function toggleFolder(folder) {
    const entry = E.entry;
    if (!E.folders.delete(folder)) {
      const names = await host.call("listFolder", entry, folder);
      if (E.entry !== entry) return;
      E.folders.set(folder, names);
    }
    renderSources();
  }

  async function open(path) {
    if (E.entry && unsaved() && E.entry.toLowerCase() !== path.toLowerCase()) {
      if (!confirm("There are unsaved changes. Open another definition and discard them?")) return;
    }
    E.entry = path;
    E.root = dirname(path);
    E.buffers.clear();
    E.folders.clear();
    E.times = {};
    E.marks = [];
    E.lastBuild = null;
    recent.add("definitions", path);
    els.welcome.hidden = true;
    els.layout.hidden = false;
    panes.update();
    els.projectName.textContent = basename(E.root) || E.root;
    els.projectRoot.textContent = E.root;
    showTarget();
    renderBuild(null);
    App.updateTitle();
    await refreshSources();
    if (E.entry === path) await show(path);
    await updateEsbuild();
    if (E.entry !== path) return; // closed, or another one opened, meanwhile
    for (const rel of E.sources) if (!(abs(rel) in E.times)) E.times[abs(rel)] = undefined;
    poll(true);
    if (settings.get("buildOnOpen", false)) build();
  }

  /// Closes the project: back to the start page. A build that runs goes on, and its result is not shown.
  function close() {
    if (!E.entry) return false;
    if (unsaved() && !confirm("There are unsaved changes. Close the project and discard them?")) return false;
    clearTimeout(E.pollTimer);
    E.entry = E.root = E.current = E.lastBuild = null;
    E.sources = [];
    E.folders.clear();
    E.buffers.clear();
    E.times = {};
    E.buildAgain = false;
    view.setState(newState("", ""));
    renderBuild(null);
    els.sourceList.innerHTML = E.treeHtml = "";
    els.banner.hidden = true;
    els.layout.hidden = true;
    els.welcome.hidden = false;
    return true;
  }

  /// Shows what the open definition is built into. ICE validation is for an .msi and needs Windows (msi.dll): its check
  /// box is off otherwise, and gets the user's choice back with .msi.
  function showTarget() {
    const target = targets.get(E.entry);
    const ice = target === "msi" && App.info.os === "Windows";
    els.target.value = target;
    els.validate.disabled = !ice;
    els.validate.checked = ice && settings.get("validate", false);
    els.outputPath.textContent = outputs.package(E.entry);
    // The build that runs has its package and its folder already.
    els.target.disabled = els.chooseOutput.disabled = E.building;
    els.defaultOutput.disabled = E.building || outputs.chosen.get(E.entry) === null;
  }

  /// Shows a new choice of the package or of its folder: the last build was of another one.
  function targetChanged() {
    showTarget();
    E.lastBuild = null;
    renderBuild(null);
  }

  async function chooseOutput() {
    const entry = E.entry;
    const r = await host.job("pickFile", "folder", outputs.folder(entry), []);
    if (!r.path) return;
    outputs.chosen.set(entry, r.path.replace(/\//g, "\\")); // as the page writes paths, on macOS and Linux too
    if (E.entry === entry && !E.building) targetChanged();
    else if (E.entry === entry) showTarget();
  }

  async function updateEsbuild() {
    els.esbuildSetting.hidden = !/\.(ts|mts|cts)$/i.test(E.entry || "");
    E.esbuild = await host.call("findEsbuild", E.entry || "", settings.get("esbuild", ""));
    els.defaultEsbuild.disabled = !settings.get("esbuild", "");
    els.chooseEsbuild.textContent = E.esbuild ? "Change…" : "Choose…";
    els.esbuild.classList.toggle("missing", !E.esbuild);
    if (E.esbuild) els.esbuild.textContent = E.esbuild;
    else
      els.esbuild.innerHTML =
        `esbuild was not found. Put esbuild.exe next to kompou-gui.exe (the release zip has it) or on PATH, set KOMPOU_ESBUILD, ` +
        `choose it here, or with Node.js run <code>npm install --save-dev esbuild</code> in the project.`;
  }

  async function chooseEsbuild() {
    const r = await host.job("pickFile", "exe", E.esbuild ? dirname(E.esbuild) : "", []);
    if (!r.path) return;
    settings.set("esbuild", r.path);
    updateEsbuild();
  }

  /// Reads the file shown again, keeping the cursor and the scroll position where they can be.
  async function reload(path) {
    const r = await host.call("readText", path);
    const b = E.buffers.get(path);
    if (!b || path !== E.current) return; // closed, or another file shown, meanwhile
    if (r.error) return toast(r.error);
    const scroll = view.scrollSnapshot();
    const head = view.state.selection.main.head;
    view.dispatch({ changes: { from: 0, to: view.state.doc.length, insert: r.text }, effects: scroll });
    view.dispatch({ selection: { anchor: Math.min(head, view.state.doc.length) } });
    b.saved = view.state.doc;
    b.eol = /\r\n/.test(r.text) ? "\r\n" : "\n";
    b.mtime = r.mtime;
    E.times[path] = r.mtime;
    els.banner.hidden = true;
    updateDirty();
    renderMarks();
  }

  // ---------------------------------------------------------------- watch
  async function poll(initial = false) {
    clearTimeout(E.pollTimer);
    const entry = E.entry;
    if (!entry) return;
    try {
      if (++E.pollCount % 4 === 0) await refreshSources();
      const paths = E.sources.map(abs);
      const times = await host.call("stat", paths);
      if (E.entry !== entry) return; // open() polls the project opened meanwhile
      let changed = false;
      for (const p of paths) {
        const t = times[p];
        if (E.times[p] === undefined) {
          E.times[p] = t;
          continue;
        }
        if (t === E.times[p] || initial) continue;
        E.times[p] = t;
        changed = true;
        const b = E.buffers.get(p);
        if (!b) continue;
        if (!isDirty(p)) {
          // Not edited here: take the new content, in the same state (undo goes back to what was there).
          if (p === E.current) await reload(p);
          else E.buffers.delete(p);
        } else if (p === E.current) {
          els.banner.hidden = false;
        }
      }
      if (changed && els.autobuild.checked) build();
    } catch (e) {
      console.warn(e);
    }
    if (E.entry === entry) E.pollTimer = setTimeout(() => poll(), 1500);
  }

  // ---------------------------------------------------------------- build
  async function build() {
    const entry = E.entry;
    if (!entry) return;
    if (E.building) {
      E.buildAgain = true;
      return;
    }
    if (!(await saveAll()) || E.entry !== entry) return;
    E.building = true;
    els.build.disabled = true;
    showTarget();
    const target = targets.get(entry);
    els.buildStatus.innerHTML = `<span class="running"><span class="spinner small" role="progressbar" aria-label="Building"></span>Building…</span>`;
    summary(`<span class="spinner small" aria-hidden="true"></span>Building…`);
    let result;
    try {
      result = await host.job("build", {
        entry,
        target,
        output: outputs.package(entry),
        validate: els.validate.checked,
        esbuild: settings.get("esbuild", ""),
      });
    } catch (e) {
      result = { ok: false, built: false, diagnostics: [{ severity: "error", code: e.code || "", where: "", message: e.message, fix: e.fix || "" }], log: [] };
    }
    E.building = false;
    els.build.disabled = false;
    if (E.entry) showTarget();
    // Closed, or another definition opened, during the build: the result is not about the one shown now.
    if (E.entry === entry) {
      result.target = target;
      E.lastBuild = result;
      renderBuild(result);
      // The Previewer reads .msi packages only.
      if (result.built && target === "msi") App.views.previewer.open(result.output, { fromBuild: entry, background: App.mode !== "previewer" });
    }
    if (E.buildAgain) {
      E.buildAgain = false;
      build();
    }
  }

  /// The state of the build in the status bar, which shows it while the Build pane is hidden.
  function summary(html) {
    els.summary.innerHTML = html;
    els.summary.hidden = !html;
  }

  function renderBuild(r) {
    els.diagnostics.innerHTML = "";
    els.log.textContent = "";
    els.buildActions.hidden = true;
    E.marks = [];
    if (!r) {
      els.buildStatus.innerHTML = `<span class="note">Not built yet. Ctrl+B builds.</span>`;
      summary("");
      renderMarks();
      return;
    }
    const errors = r.diagnostics.filter(d => d.severity === "error").length;
    const warnings = r.diagnostics.filter(d => d.severity === "warning").length;
    const time = r.milliseconds != null ? ` in ${(r.milliseconds / 1000).toFixed(1)} s` : "";
    els.buildStatus.innerHTML = r.ok
      ? `<span class="ok"><span class="icon" aria-hidden="true">&#xE930;</span>Built${time}</span><span class="note">${r.components} components, ${r.files} files` +
        (warnings ? `, ${warnings} warning(s)` : "") + `</span>`
      : `<span class="fail"><span class="icon" aria-hidden="true">&#xEA39;</span>${r.built ? "Built with errors" : "Build failed"}</span><span class="note">${errors} error(s), ${warnings} warning(s)</span>`;
    const counts = [errors && `${errors} error(s)`, warnings && `${warnings} warning(s)`].filter(Boolean).join(", ");
    summary(
      `<span class="icon ${r.ok ? "ok" : "fail"}" aria-hidden="true">${r.ok ? "&#xE930;" : "&#xEA39;"}</span>` +
      (r.ok ? `Built .${esc(r.target)}` : r.built ? "Built with errors" : "Build failed") + (counts ? `: ${counts}` : ""));
    els.buildActions.hidden = !r.built;
    els.showInPreviewer.hidden = r.target !== "msi";
    els.log.textContent = (r.log || []).join("\n");

    const entryText = E.buffers.has(E.entry) ? docOf(E.entry).toString() : "";
    if (!r.diagnostics.length) els.diagnostics.innerHTML = `<li class="empty">No diagnostics.</li>`;
    r.diagnostics.forEach(d => {
      const loc = locate(d, entryText);
      if (loc)
        E.marks.push({
          file: loc.file || E.entry,
          line: loc.line,
          col: loc.col,
          severity: d.severity === "error" ? "error" : d.severity === "warning" ? "warning" : "info",
          message: (d.code ? d.code + ": " : "") + d.message + (d.fix ? "\n" + d.fix : ""),
        });
      const li = document.createElement("li");
      li.className = d.severity;
      li.innerHTML =
        `<div class="head">${badge(d.severity, d.severity === "error" ? "err" : d.severity === "warning" ? "warn" : "accent")}` +
        `<span class="code-id">${esc(d.code)}</span><span class="where">${esc(d.where)}</span>` +
        (loc ? `<button class="link goto">Line ${loc.line}</button>` : "") +
        `</div><div class="msg">${esc(d.message)}</div>` +
        (d.fix ? `<div class="fix">${esc(d.fix)}</div>` : "");
      if (loc)
        li.querySelector(".goto").onclick = async () => {
          const file = loc.file || E.entry;
          if (file.toLowerCase() !== (E.current || "").toLowerCase()) await show(file);
          goTo(loc.line, loc.col);
        };
      els.diagnostics.appendChild(li);
    });
    renderMarks();
  }

  // ------------------------------------------------------------- the view
  App.views.editor = {
    init() {
      Object.assign(els, {
        welcome: $("#editor-welcome"),
        layout: $("#editor-layout"),
        projectName: $("#project-name"),
        projectRoot: $("#project-root"),
        sourceList: $("#source-list"),
        fileName: $("#file-name"),
        dirty: $("#dirty-mark"),
        banner: $("#disk-banner"),
        code: $("#code"),
        status: $("#cursor-status"),
        build: $("#build"),
        target: $("#opt-target"),
        validate: $("#opt-validate"),
        autobuild: $("#opt-autobuild"),
        outputPath: $("#build-output-path"),
        chooseOutput: $("#choose-output"),
        defaultOutput: $("#default-output"),
        esbuildSetting: $("#esbuild-setting"),
        esbuild: $("#esbuild-status"),
        chooseEsbuild: $("#choose-esbuild"),
        defaultEsbuild: $("#default-esbuild"),
        buildStatus: $("#build-status"),
        buildActions: $("#build-actions"),
        summary: $("#build-summary"),
        showInPreviewer: $("#show-in-previewer"),
        diagnostics: $("#diagnostics"),
        log: $("#build-log"),
      });
      els.target.hidden = !App.info.macosTargets; // a kompou built without them (KOMPOU_MACOS_TARGETS)
      els.target.onchange = () => {
        targets.set(E.entry, els.target.value);
        targetChanged();
      };
      els.chooseOutput.onclick = chooseOutput;
      els.defaultOutput.onclick = () => {
        outputs.chosen.set(E.entry, null);
        targetChanged();
      };
      els.chooseEsbuild.onclick = chooseEsbuild;
      els.defaultEsbuild.onclick = () => {
        settings.set("esbuild", "");
        updateEsbuild();
      };
      els.autobuild.checked = settings.get("autobuild", true);
      els.validate.onchange = () => settings.set("validate", els.validate.checked);
      els.autobuild.onchange = () => settings.set("autobuild", els.autobuild.checked);

      view = new CM.EditorView({ state: newState("", ""), parent: els.code });
      theme.changed.push(applySettings);
      codeText.changed.push(applySettings);
      $("#completion-settings").onclick = () => completion.showSettings(prepareCompletion, () => view.focus());

      els.sourceList.onclick = e => {
        const { folder, rel } = e.target.closest("button")?.dataset ?? {};
        if (folder) toggleFolder(folder);
        else if (rel) show(abs(rel));
      };
      $("#save-file").onclick = () => save();
      $("#open-in-editor").onclick = () => host.call("openInEditor", E.current, cursorStatus());
      $("#reload-file").onclick = () => reload(E.current);
      $("#keep-mine").onclick = () => (els.banner.hidden = true);
      els.build.onclick = build;
      els.summary.onclick = () => panes.toggle("right");
      els.showInPreviewer.onclick = () => {
        App.setMode("previewer");
      };
      $("#reveal-output").onclick = () => E.lastBuild && host.call("reveal", E.lastBuild.output);
      document.addEventListener("keydown", e => {
        if (App.mode !== "editor") return;
        if (e.ctrlKey && e.key.toLowerCase() === "b") (e.preventDefault(), build());
        if (e.ctrlKey && e.key.toLowerCase() === "s") (e.preventDefault(), save());
        // The size of the code, not of the whole page (WebView2's zoom).
        if (e.ctrlKey && !e.altKey && E.entry && ["+", "=", "-", "0"].includes(e.key)) {
          e.preventDefault();
          if (e.key === "0") codeText.set("size", codeText.steps.size.first);
          else codeText.move("size", e.key === "-" ? -1 : 1);
        }
      });
      recent.render("definitions", $("#recent-definitions"), p => App.openPath(p));
    },
    shown() {
      if (!E.entry) recent.render("definitions", $("#recent-definitions"), p => App.openPath(p));
      else view.focus();
    },
    open,
    close,
    unsaved,
    title() {
      if (!E.entry) return "";
      return basename(E.entry) + (unsaved() ? " ●" : "") + "  —  " + E.root;
    },
    lastDir() {
      return E.root || "";
    },
  };
})();
