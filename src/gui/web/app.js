// kompou-gui: the bridge to the C++ host, shared helpers, and switching between the Editor and the
// Previewer. editor.js and previewer.js register themselves in `App.views`.
"use strict";

// ------------------------------------------------------------------ bridge
// Synchronous host calls are `window.kompou_*` functions (choc bindings returning a Promise).
// Long calls take a request id first; the host stores the result and calls
// kompouHost.complete(id, ok), then the page fetches /data/<id>.
const host = (() => {
  const pending = new Map();
  const listeners = new Map();
  let nextId = 1;

  window.kompouHost = {
    async complete(id, ok) {
      const p = pending.get(id);
      if (!p) return;
      pending.delete(id);
      try {
        const response = await fetch("/data/" + id);
        const data = await response.json();
        if (ok) p.resolve(data);
        else p.reject(Object.assign(new Error(data.error || "failed"), data));
      } catch (e) {
        p.reject(e);
      }
    },
    event(name, payload) {
      for (const f of listeners.get(name) || []) f(payload);
    },
  };

  async function ready() {
    for (let i = 0; i < 400 && typeof window.kompou_init !== "function"; ++i) await new Promise(r => setTimeout(r, 25));
    if (typeof window.kompou_init !== "function") throw new Error("The kompou-gui host is not available.");
  }

  return {
    ready,
    call(name, ...args) {
      return window["kompou_" + name](...args);
    },
    job(name, ...args) {
      const id = nextId++;
      return new Promise((resolve, reject) => {
        pending.set(id, { resolve, reject });
        window["kompou_" + name](id, ...args);
      });
    },
    on(name, f) {
      if (!listeners.has(name)) listeners.set(name, []);
      listeners.get(name).push(f);
    },
  };
})();

// ----------------------------------------------------------------- helpers
const $ = (sel, root = document) => root.querySelector(sel);
const $$ = (sel, root = document) => Array.from(root.querySelectorAll(sel));

function esc(s) {
  return String(s ?? "").replace(/[&<>"']/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);
}

function basename(p) {
  return String(p || "").split(/[\\/]/).pop();
}

function dirname(p) {
  const parts = String(p || "").split(/[\\/]/);
  parts.pop();
  return parts.join("\\");
}

function formatSize(n) {
  if (n == null) return "";
  if (n < 1024) return n + " B";
  if (n < 1024 * 1024) return (n / 1024).toFixed(1) + " KB";
  if (n < 1024 * 1024 * 1024) return (n / 1024 / 1024).toFixed(1) + " MB";
  return (n / 1024 / 1024 / 1024).toFixed(2) + " GB";
}

function badge(text, kind = "", title = "") {
  return `<span class="badge ${kind}"${title ? ` title="${esc(title)}"` : ""}>${esc(text)}</span>`;
}

function yesNo(v) {
  if (v === null || v === undefined) return `<span class="no">–</span>`;
  return v ? `<span class="yes icon" title="runs">&#xE73E;</span>` : `<span class="no icon" title="skipped">&#xE711;</span>`;
}

let toastTimer = 0;
function toast(text, ms = 3500) {
  const t = $("#toast");
  t.textContent = text;
  t.hidden = false;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => (t.hidden = true), ms);
}

function showModal(title, html) {
  $("#modal-title").textContent = title;
  $("#modal-body").innerHTML = html;
  $("#modal").hidden = false;
}
function closeModal() {
  $("#modal").hidden = true;
  $("#modal-body").innerHTML = "";
}

// Recent files, kept in the web view's local storage.
const recent = {
  list(kind) {
    try {
      return JSON.parse(localStorage.getItem("recent." + kind) || "[]");
    } catch {
      return [];
    }
  },
  add(kind, path) {
    const l = this.list(kind).filter(p => p.toLowerCase() !== path.toLowerCase());
    l.unshift(path);
    localStorage.setItem("recent." + kind, JSON.stringify(l.slice(0, 8)));
  },
  remove(kind, path) {
    const l = this.list(kind).filter(p => p.toLowerCase() !== path.toLowerCase());
    localStorage.setItem("recent." + kind, JSON.stringify(l));
  },
  render(kind, el, open) {
    const l = this.list(kind);
    if (!l.length) {
      el.innerHTML = "";
      return;
    }
    el.className = "recent";
    const glyph = kind === "packages" ? "&#xE7B8;" : "&#xE8A5;"; // Package, Document
    el.innerHTML = `<h3>Recent</h3><ul>${l
      .map((p, i) => `<li><span class="icon" aria-hidden="true">${glyph}</span><button data-i="${i}">${esc(basename(p))}</button><span class="path" title="${esc(p)}">${esc(dirname(p))}</span></li>`)
      .join("")}</ul>`;
    $$("button", el).forEach(b => (b.onclick = () => open(l[+b.dataset.i])));
  },
};

const settings = {
  get(key, def) {
    const v = localStorage.getItem("setting." + key);
    return v === null ? def : JSON.parse(v);
  },
  set(key, value) {
    localStorage.setItem("setting." + key, JSON.stringify(value));
  },
};

// What a file is, by its name: a package definition, a package, or neither (null). These are the files that
// `kompou build` takes as its entry and that the Previewer reads; the project's other JSON and TypeScript files
// (tsconfig.json, package.json, msi.d.ts, the build's table dumps) are not definitions.
function fileKind(path) {
  const name = basename(path).toLowerCase();
  if (/\.msi$/.test(name)) return "package";
  if (/\.d\.[mc]?ts$|\.(tables|ir)\.json$|^(package|package-lock|jsconfig|kompou-stage)\.json$|^tsconfig(\..+)?\.json$/.test(name)) return null;
  if (/\.(ts|mts|cts|js|mjs|cjs|json)$/.test(name)) return "definition";
  return null;
}

// Where the Open dialogs start. Each kind (definitions, packages, esbuild) has its own folder: the folder of the
// last file of that kind that the user opened themselves (with the dialog, from Recent, by dropping it or on the
// command line; not a package that a build opened). Before there is one, the dialog starts at the work in front of
// the user: the open project or package, else the latest recent file. The host goes up to the nearest folder that
// still exists. The folders of the recent files are also added to the dialog's navigation pane (Windows, GTK).
const folders = {
  remember(kind, path) {
    settings.set("folder." + kind, dirname(path));
  },
  initial(kind) {
    const saved = settings.get("folder." + kind, "");
    if (saved) return saved;
    const recentDir = list => dirname(recent.list(list)[0] || "");
    if (kind === "definition") return App.views.editor?.lastDir?.() || recentDir("definitions");
    if (kind === "msi") return App.views.previewer?.lastDir?.() || recentDir("packages") || settings.get("folder.definition", "");
    return "";
  },
  places(kind) {
    const list = kind === "definition" ? "definitions" : kind === "msi" ? "packages" : null;
    if (!list) return [];
    const seen = new Set();
    return recent
      .list(list)
      .map(dirname)
      .filter(d => d && !seen.has(d.toLowerCase()) && seen.add(d.toLowerCase()))
      .slice(0, 5);
  },
};

// The user's accent colour (Light3 … Dark3 of the system palette) replaces the default Windows blue
// in style.css, and the title bar follows the page's light or dark theme.
function applySystemLook(palette) {
  const names = ["light3", "light2", "light1", "", "dark1", "dark2", "dark3"];
  (palette || []).forEach((c, i) => {
    if (i < names.length && /^#[0-9a-f]{6}$/i.test(c))
      document.documentElement.style.setProperty("--sys-accent" + (names[i] ? "-" + names[i] : ""), c);
  });
  const dark = matchMedia("(prefers-color-scheme: dark)");
  const sync = () => host.call("setTheme", dark.matches);
  dark.addEventListener("change", sync);
  sync();
}

// ---------------------------------------------------------------- examples
// The examples of the release (examples/ next to the program; the host finds them), in the Examples menu of the top
// bar and on the Editor's start page. An example is not opened where it is: that folder can be read-only (a disk
// image, /usr/share/doc, Program Files), and the user's edits and builds would change what the release shipped. It is
// copied to "Kompou Examples" in the user's Documents folder first, with the msi.d.ts its tsconfig.json refers to.
// When a copy is there already, the user chooses between it (with their edits) and a new copy of the original.
const examples = {
  info: null,

  async init() {
    try {
      this.info = await host.call("examples");
    } catch {
      this.info = null;
    }
    const button = $("#examples-button");
    button.hidden = !this.info?.items?.length;
    button.onclick = e => {
      e.stopPropagation();
      $("#examples-menu").hidden ? this.openMenu() : this.closeMenu();
    };
    document.addEventListener("click", e => {
      if (!e.target.closest("#examples-menu")) this.closeMenu();
    });
    this.renderWelcome();
  },

  /// A short name of an example's definition: "hello", "ui-showcase / branded".
  label(item, entry) {
    const stem = entry.file.replace(/\.[^.]+$/, "");
    return item.entries.length === 1 || stem === "installer" ? item.folder : `${item.folder} / ${stem}`;
  },

  entriesHtml(cls) {
    return this.info.items
      .map((item, i) =>
        item.entries
          .map(
            (entry, j) =>
              `<button class="${cls}" role="menuitem" data-i="${i}" data-j="${j}" title="${esc(entry.description)}">` +
              `<span class="icon" aria-hidden="true">&#xE8A5;</span><span class="example-text"><span class="example-name">${esc(this.label(item, entry))}</span>` +
              `<span class="example-description">${esc(entry.description)}</span></span></button>`,
          )
          .join(""),
      )
      .join("");
  },

  bind(root) {
    for (const b of $$("button[data-i]", root))
      b.onclick = () => {
        this.closeMenu();
        const item = this.info.items[+b.dataset.i];
        this.open(item, item.entries[+b.dataset.j]);
      };
  },

  openMenu() {
    if (!this.info?.items?.length) return;
    const menu = $("#examples-menu");
    menu.innerHTML =
      `<div class="menu-head">Examples <span class="menu-note">copied to ${esc(this.info.workspace)} to open</span></div>` +
      this.entriesHtml("menu-item");
    this.bind(menu);
    const r = $("#examples-button").getBoundingClientRect();
    menu.style.top = r.bottom + 4 + "px";
    menu.style.right = Math.max(8, document.documentElement.clientWidth - r.right) + "px";
    menu.hidden = false;
    $(".menu-item", menu)?.focus();
    menu.onkeydown = e => {
      const items = $$(".menu-item", menu);
      const i = items.indexOf(document.activeElement);
      if (e.key === "ArrowDown") (e.preventDefault(), items[(i + 1) % items.length].focus());
      if (e.key === "ArrowUp") (e.preventDefault(), items[(i - 1 + items.length) % items.length].focus());
    };
  },

  closeMenu() {
    const menu = $("#examples-menu");
    if (menu && !menu.hidden) {
      menu.hidden = true;
      menu.innerHTML = "";
    }
  },

  renderWelcome() {
    const el = $("#welcome-examples");
    if (!this.info?.items?.length) {
      el.innerHTML = "";
      return;
    }
    el.className = "examples";
    el.innerHTML =
      `<h3>Examples</h3><p class="hint">Opening one copies it to <code>${esc(this.info.workspace)}</code>, where you can edit and build it.</p>` +
      `<div class="example-grid">${this.entriesHtml("example-card")}</div>`;
    this.bind(el);
  },

  async open(item, entry) {
    let mode = "open";
    if (item.copied) {
      mode = await this.ask(item);
      if (!mode) return;
    }
    const r = await host.call("copyExample", item.folder, mode);
    if (r.error) return toast(r.error, 8000);
    item.copied = true;
    await App.openPath(r.path + "\\" + entry.file);
  },

  /// Asks what to do when the workspace has a copy already: "open" it, make a "new" one, or nothing (null).
  ask(item) {
    return new Promise(resolve => {
      const path = this.info.workspace + "\\" + item.folder;
      showModal(
        `Open the ${item.folder} example`,
        `<p class="question" data-page-text>You copied this example before, to <code>${esc(path)}</code>. Open that copy with your changes, or make a new copy of the original next to it?</p>` +
          `<div class="dialog-commands"><button class="primary" data-mode="open">Open my copy</button><button data-mode="new">Make a new copy</button></div>`,
      );
      let answered = false;
      for (const b of $$("#modal-body button[data-mode]"))
        b.onclick = () => {
          answered = true;
          closeModal();
          resolve(b.dataset.mode);
        };
      // Closed with Esc, the close button or a click outside: nothing.
      const watch = new MutationObserver(() => {
        if ($("#modal").hidden) {
          watch.disconnect();
          if (!answered) resolve(null);
        }
      });
      watch.observe($("#modal"), { attributes: true, attributeFilter: ["hidden"] });
    });
  },
};

// --------------------------------------------------------------------- app
const App = {
  views: {},
  mode: null,
  info: null,

  setMode(mode) {
    this.mode = mode;
    settings.set("mode", mode);
    for (const b of $$(".mode")) b.classList.toggle("active", b.dataset.mode === mode);
    for (const v of $$(".mode-view")) v.hidden = v.id !== mode;
    this.views[mode]?.shown?.();
    this.updateTitle();
  },

  updateTitle() {
    const view = this.views[this.mode];
    const t = view?.title?.() || "";
    $("#topbar-title").textContent = t;
    host.call("setTitle", t ? `${t} — Kompou` : "Kompou");
  },

  /// Opens a path in the view that fits it: a package in the Previewer, a definition in the Editor, a folder by the
  /// definition in it. Anything else is refused with a message, and a recent file that is gone leaves Recent.
  async openPath(path) {
    if (!path) return;
    const name = basename(path) || path;
    let kind = fileKind(path);
    const probe = await host.call("probe", path);
    if (probe.directory) {
      // A folder (dropped, or on the command line): its installer.ts, else its one definition; else the dialog in it.
      if (probe.definition) return this.openPath(probe.definition);
      return this.pick("definition", path);
    }
    if (!probe.exists) {
      const list = kind === "package" ? "packages" : "definitions";
      if (recent.list(list).some(p => p.toLowerCase() === path.toLowerCase())) {
        recent.remove(list, path);
        this.views[kind === "package" ? "previewer" : "editor"]?.shown?.();
        return toast(`${name} is no longer there, so it was removed from Recent.`, 6000);
      }
      return toast(`${name} was not found.`, 6000);
    }
    if (!kind) {
      const project = /\.(d\.[mc]?ts|json)$/i.test(name);
      return toast(
        project
          ? `${name} is not a package definition. Open the definition itself, such as installer.ts.`
          : `Kompou opens package definitions (.ts, .js or .json) and Windows Installer packages (.msi), not ${name}.`,
        6000,
      );
    }
    folders.remember(kind === "package" ? "msi" : "definition", path);
    if (kind === "package") {
      this.setMode("previewer");
      this.views.previewer.open(path);
    } else {
      this.setMode("editor");
      this.views.editor.open(path);
    }
  },

  /// The Open dialog for a kind ("definition", "msi"), in `dir` or where that kind's files were opened last.
  async pick(kind, dir) {
    const r = await host.job("pickFile", kind, dir || folders.initial(kind), folders.places(kind));
    if (r.path) this.openPath(r.path);
  },

  async start() {
    await host.ready();
    this.info = await host.call("init");
    applySystemLook(this.info.accentPalette);
    for (const b of $$(".mode")) b.onclick = () => this.setMode(b.dataset.mode);
    $("#open-definition").onclick = () => this.pick("definition");
    $("#open-msi").onclick = () => this.pick("msi");
    document.addEventListener("click", e => {
      const a = e.target.closest("[data-action]");
      if (a?.dataset.action === "open-definition") this.pick("definition");
      if (a?.dataset.action === "open-msi") this.pick("msi");
    });
    $("#modal-close").onclick = closeModal;
    $("#modal").onclick = e => {
      if (e.target.id === "modal") closeModal();
    };
    document.addEventListener("keydown", e => {
      if (e.key === "Escape" && !$("#modal").hidden) closeModal();
      if (e.key === "Escape") examples.closeMenu();
      if (e.ctrlKey && e.key === "1") (e.preventDefault(), this.setMode("editor"));
      if (e.ctrlKey && e.key === "2") (e.preventDefault(), this.setMode("previewer"));
      if (e.ctrlKey && !e.shiftKey && e.key.toLowerCase() === "o") (e.preventDefault(), this.pick("definition"));
      if (e.ctrlKey && e.shiftKey && e.key.toLowerCase() === "o") (e.preventDefault(), this.pick("msi"));
    });
    // Dropping a file on the window: the host turns the navigation into this event.
    host.on("fileDropped", path => this.openPath(path));

    for (const v of Object.values(this.views)) await v.init?.();
    await examples.init();
    // The start-up path picks the mode; a folder, a file that is gone or one of another kind leaves the last mode.
    const initial = this.info.initialPath;
    if (!(initial && fileKind(initial))) this.setMode(settings.get("mode", "editor"));
    if (initial) await this.openPath(initial);
    if (!this.mode) this.setMode(settings.get("mode", "editor"));
  },
};

window.addEventListener("DOMContentLoaded", () => {
  // The scripts after this one register their views first.
  setTimeout(() => App.start().catch(e => (document.body.innerHTML = `<pre style="padding:20px">${esc(e.stack || e)}</pre>`)), 0);
});
