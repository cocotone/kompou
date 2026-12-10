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

  /// Opens a path in the view that fits it: .msi in the Previewer, anything else in the Editor.
  openPath(path) {
    if (!path) return;
    if (/\.msi$/i.test(path)) {
      this.setMode("previewer");
      this.views.previewer.open(path);
    } else {
      this.setMode("editor");
      this.views.editor.open(path);
    }
  },

  async pick(kind) {
    const view = kind === "msi" ? this.views.previewer : this.views.editor;
    const r = await host.job("pickFile", kind, view.lastDir?.() || "");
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
      if (e.ctrlKey && e.key === "1") (e.preventDefault(), this.setMode("editor"));
      if (e.ctrlKey && e.key === "2") (e.preventDefault(), this.setMode("previewer"));
      if (e.ctrlKey && !e.shiftKey && e.key.toLowerCase() === "o") (e.preventDefault(), this.pick("definition"));
      if (e.ctrlKey && e.shiftKey && e.key.toLowerCase() === "o") (e.preventDefault(), this.pick("msi"));
    });
    // Dropping a file on the window: the host turns the navigation into this event.
    host.on("fileDropped", path => this.openPath(path));

    for (const v of Object.values(this.views)) await v.init?.();
    const initial = this.info.initialPath;
    if (initial) this.openPath(initial);
    else this.setMode(settings.get("mode", "editor"));
  },
};

window.addEventListener("DOMContentLoaded", () => {
  // The scripts after this one register their views first.
  setTimeout(() => App.start().catch(e => (document.body.innerHTML = `<pre style="padding:20px">${esc(e.stack || e)}</pre>`)), 0);
});
