// kompou-gui's code completion, the page's side: starts completion-worker.js and gives CodeMirror its answers.
"use strict";

const completion = (() => {
  // What the user can turn off (the gear button of the Code pane), all on at first: [name, title, what it does,
  // the settings it needs]. Read at every request, so a change applies at once.
  const openKeys = () => (App.info.os === "macOS" ? "Ctrl+Space or Option+I" : "Ctrl+Space");
  const SETTINGS = [
    ["enabled", "Code completion", () => "Offers names and values in definitions. When off, the editor offers nothing.", []],
    ["typing", "Open the list while typing", () => `When off, only ${openKeys()} opens it.`, ["enabled"]],
    ["values", "Open the list after a colon", () => "Offers what the value of a key can be, before you type any of it.", ["enabled", "typing"]],
    ["paths", "File paths", () => "Lists the files and folders on disk in the path of a file.", ["enabled"]],
    ["guids", "New GUIDs", () => "Offers a new GUID for an empty value that takes one, such as upgradeCode.", ["enabled"]],
    ["details", "Description of the selected entry", () => "Shows its type and comment next to the list.", ["enabled"]],
  ];
  const on = name => settings.get("completion." + name, true);

  const pending = new Map();
  let nextId = 1;
  let worker = null; // a promise of the Worker, from the first use
  let broken = null; // why it stopped, if it did

  // The worker runs from a Blob of the two scripts. They are fetched as the page fetches its other data, so that it does
  // not matter whether the system's web view starts workers from the page's own scheme.
  async function start() {
    const get = async path => {
      const r = await fetch(path);
      if (!r.ok) throw new Error(`${path}: ${r.status}`);
      return r.text();
    };
    const [typescript, code, types] = await Promise.all(["/typescript.js", "/completion-worker.js", "/msi.d.ts"].map(get));
    const w = new Worker(URL.createObjectURL(new Blob([typescript, "\n", code], { type: "text/javascript" })));
    w.onmessage = ({ data }) => {
      const p = pending.get(data.id);
      pending.delete(data.id);
      if (data.error) p?.reject(new Error(data.error));
      else p?.resolve(data.result);
    };
    w.onerror = e => {
      broken = new Error(e.message || "the completion worker failed");
      for (const p of pending.values()) p.reject(broken);
      pending.clear();
    };
    w.postMessage({ type: "init", types });
    return w;
  }

  async function ask(message) {
    const w = await (worker ??= start());
    if (broken) throw broken;
    return new Promise((resolve, reject) => {
      const id = nextId++;
      pending.set(id, { resolve, reject });
      w.postMessage({ ...message, id });
    });
  }

  // Without completion the editor works as before: say why on the console only.
  const failed = e => {
    console.warn("completion:", e);
    return null;
  };

  /// The names at `pos` of `project.file`. `project`:
  ///   id       the entry's path
  ///   file     the file being edited, relative to the entry's folder, with "/"
  ///   sources  the project's files, likewise
  ///   stamp    path => a value that changes with the file's text
  ///   text     async path => its text, with the editor's changes
  ///   list     async folder => the names in a folder, given relative to the entry's folder; folders end in "/"
  const sent = { id: null, stamps: new Map() };
  async function request(project, pos, how = {}) {
    if (sent.id !== project.id) {
      sent.id = project.id;
      sent.stamps = new Map();
    }
    // The files it imports are asked for by the answers, level by level; after that only changes are sent.
    let want = new Set([project.file, ...sent.stamps.keys()]);
    for (let round = 0; ; ++round) {
      const files = {};
      for (const path of want) {
        const stamp = project.stamp(path);
        if (sent.stamps.has(path) && sent.stamps.get(path) === stamp) continue;
        files[path] = await project.text(path);
        sent.stamps.set(path, stamp);
      }
      if (sent.id !== project.id) return null; // another definition was opened meanwhile
      const r = await ask({ type: "complete", project: project.id, sources: project.sources, files, file: project.file, pos, ...how });
      if (!r.missing.length || round === 8) return r;
      want = new Set(r.missing);
    }
  }

  async function info(option) {
    const d = await ask({ type: "details", name: option.label }).catch(failed);
    if (!d || !(d.signature || d.documentation || d.tags.length)) return null;
    const dom = document.createElement("div");
    const add = (cls, text) => {
      if (text) dom.appendChild(Object.assign(document.createElement("div"), { className: cls, textContent: text }));
    };
    add("completion-signature", d.signature);
    add("completion-doc", d.documentation);
    for (const t of d.tags) add("completion-doc", t);
    return dom;
  }

  // The names in the folder of a file's path (the worker's `path`), as completions. The files with an extension the key
  // usually has come first, then folders; ".." and names that start with a dot last. Taking a folder lists what is in it.
  async function filesOf(project, { folder, from, to, quote, extensions }, pos) {
    const names = await project.list(folder).catch(failed);
    if (!names) return null;
    if (/^(\.\.\/)*$/.test(folder)) names.push("../");
    const usual = name => !!extensions?.some(e => name.toLowerCase().endsWith(e));
    const rest = to - pos;
    const apply = (view, option, start, end) => {
      view.dispatch({
        ...CM.insertCompletionText(view.state, option.insert, start, end + rest),
        annotations: CM.pickedCompletion.of(option),
      });
      if (option.label.endsWith("/")) CM.startCompletion(view);
    };
    const options = names
      .filter(name => extensions || name.endsWith("/"))
      .map(label => ({
        label,
        insert: label.replace(/\\/g, "\\\\").replaceAll(quote, "\\" + quote),
        boost: label.startsWith(".") ? -20 : usual(label) ? 20 : label.endsWith("/") ? 10 : 0,
        apply,
      }));
    return options.length ? { from, options, validFor: /^[^"'`/\n]*$/ } : null;
  }

  // The brackets of an object or an array, or the quotes of a path: the cursor goes between them, and the list opens for
  // what they can hold.
  function brackets(view, option, from, to) {
    const [open, close] = option.label.split(" ");
    const inside = open === "{" ? "  " : "";
    view.dispatch({
      changes: { from, to, insert: open + inside + close },
      selection: { anchor: from + 1 + inside.length / 2 },
      annotations: CM.pickedCompletion.of(option),
      userEvent: "input.complete",
    });
    CM.startCompletion(view);
  }

  return {
    /// Whether completion is turned on at all.
    enabled: () => on("enabled"),

    /// The dialog with the settings; `changed()` is called after each change, `closed()` when it is closed.
    showSettings(changed, closed) {
      showModal(
        "Code completion",
        `<div class="completion-settings">${SETTINGS.map(
          ([name, title, text, needs]) =>
            `<div class="completion-setting${needs.length > 1 ? " nested" : ""}"><label><input type="checkbox" data-setting="${name}" ` +
            `aria-describedby="completion-${name}">${title}</label><div class="hint" id="completion-${name}">${text()}</div></div>`,
        ).join("")}</div>`,
        closed,
      );
      const boxes = $$("#modal-body input[data-setting]");
      const update = () => {
        for (const [i, [name, , , needs]] of SETTINGS.entries()) {
          boxes[i].checked = on(name);
          boxes[i].disabled = !needs.every(on);
        }
      };
      for (const box of boxes)
        box.onchange = () => {
          settings.set("completion." + box.dataset.setting, box.checked);
          update();
          changed();
        };
      update();
      boxes[0].focus();
    },

    /// Loads the language service and the project ahead of the first completion.
    prepare: project => request(project, 0).then(() => {}, failed),

    /// A CodeMirror completion source; `current()` gives the project (see request), or null for a file without completion.
    source: current => async context => {
      const project = current();
      if (!project || !(context.explicit || on("typing"))) return null;
      const before = context.state.sliceDoc(Math.max(0, context.pos - 1), context.pos);
      const word = context.matchBefore(/[\w$]+/);
      // While typing: in a name, and after the characters that start a member, a string or a path.
      const trigger = !context.explicit && /[."'`/]/.test(before) ? before : undefined;
      // And after the colon of a name, for its value: in JSON at once, elsewhere after the space.
      const value = on("values") && !context.explicit && !word && !!context.matchBefore(/\.json$/i.test(project.file) ? /"\s*: ?/ : /[\w$"'\]]\s*: /);
      // And after the "{ that begins a GUID.
      const brace = !!context.matchBefore(/["'`]\{/);
      if (!context.explicit && !trigger && !value && !brace && (!word || /^\d/.test(word.text))) return null;
      const skip = ["paths", "guids"].filter(name => !on(name));
      const r = await request(project, context.pos, { trigger, value, skip }).catch(failed);
      if (r?.path) {
        const files = await filesOf(project, r.path, context.pos);
        return context.aborted ? null : files;
      }
      if (!r || !r.options.length || context.aborted) return null;
      // CodeMirror matches the entries with the text up to the cursor. What follows it in a string is replaced as well.
      const rest = r.to - context.pos;
      const apply = (view, option, from, to) => {
        const text = option.insert ?? option.label;
        // The brace that the editor closed after the "{" of a GUID typed since.
        const closed = text.endsWith("}") && view.state.sliceDoc(to + rest, to + rest + 1) === "}" ? 1 : 0;
        view.dispatch({ ...CM.insertCompletionText(view.state, text, from, to + rest + closed), annotations: CM.pickedCompletion.of(option) });
      };
      return {
        from: r.from,
        options: r.options.map(o => ({ ...o, ...(on("details") && { info }), ...(/^[{["] /.test(o.label) ? { apply: brackets } : (rest > 0 || o.insert || o.detail) && { apply }) })),
        validFor: r.string ? /^[^"'`\n]*$/ : /^[\w$]*$/,
      };
    },
  };
})();
