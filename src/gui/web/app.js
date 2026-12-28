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

/// A path as the OS writes it: the page writes those of macOS and Linux with "\\" (porting/common/gui/posix.js).
function ownPath(path) {
  return App.info.os === "Windows" ? path : path.replace(/\\/g, "/");
}

/// Copies a text. Not with navigator.clipboard, which a web view can lack or refuse.
function copyText(text) {
  const area = document.createElement("textarea");
  area.value = text;
  area.style.position = "fixed";
  area.style.opacity = "0";
  document.body.appendChild(area);
  area.select();
  const ok = document.execCommand("copy");
  area.remove();
  toast(ok ? "Copied the path." : "The path could not be copied.");
}

/// Opens the dialog; `closed()` is called once when the user closes it.
let modalClosed = null;
function showModal(title, html, closed = null) {
  modalClosed = closed;
  $("#modal-title").textContent = title;
  $("#modal-body").innerHTML = html;
  $("#modal-body").onchange = null; // of the form that was there before
  $("#modal").hidden = false;
}
function closeModal() {
  $("#modal").hidden = true;
  $("#modal-body").innerHTML = "";
  const closed = modalClosed;
  modalClosed = null;
  closed?.();
}

// The menus: those of the top bar (Examples, Settings, Help) and Text above the code, under their button, and the one of a right click, at the pointer. One is
// open at a time; a click elsewhere or Esc closes it.
const menus = {
  /// The button opens the menu with the HTML of `html()` (its items are .menu-item buttons), which `bind(menu)` connects.
  /// With `toRight` it starts at the button's left edge, instead of ending at its right one.
  attach(button, menu, html, bind, toRight = false) {
    button.onclick = () => {
      const wasOpen = !menu.hidden;
      this.close();
      if (wasOpen) return;
      menu.innerHTML = html();
      bind(menu);
      const r = button.getBoundingClientRect();
      menu.style.top = r.bottom + 4 + "px";
      menu.hidden = false;
      const width = document.documentElement.clientWidth;
      if (toRight) menu.style.left = Math.max(8, Math.min(r.left, width - menu.offsetWidth - 8)) + "px";
      else menu.style.right = Math.max(8, width - r.right) + "px";
      $(".menu-item, [data-step], [aria-pressed=true]", menu)?.focus();
    };
    this.arrows(menu);
  },

  /// The menu of a right click, or of the menu key, on `el`: [glyph, text, run] for each item, null for a line.
  context(e, el, items) {
    e.preventDefault();
    this.close();
    const menu = $("#context-menu");
    menu.innerHTML = items
      .map(item => (item ? `<button class="menu-item" role="menuitem"><span class="icon" aria-hidden="true">${item[0]}</span>${esc(item[1])}</button>` : "<hr>"))
      .join("");
    const runs = items.filter(Boolean).map(item => item[2]);
    $$(".menu-item", menu).forEach((b, i) => (b.onclick = () => (this.close(), runs[i]())));
    menu.hidden = false;
    // The menu key gives no place in the element: the menu opens under it.
    const r = el.getBoundingClientRect();
    const inside = e.clientX >= r.left && e.clientX <= r.right && e.clientY >= r.top && e.clientY <= r.bottom;
    const page = document.documentElement;
    menu.style.left = Math.max(8, Math.min(inside ? e.clientX : r.left, page.clientWidth - menu.offsetWidth - 8)) + "px";
    menu.style.top = Math.max(8, Math.min(inside ? e.clientY : r.bottom, page.clientHeight - menu.offsetHeight - 8)) + "px";
    this.arrows(menu);
    $(".menu-item", menu)?.focus();
  },

  arrows(menu) {
    menu.onkeydown = e => {
      const items = $$(".menu-item", menu);
      if (!items.length) return;
      const i = items.indexOf(document.activeElement);
      if (e.key === "ArrowDown") (e.preventDefault(), items[(i + 1) % items.length].focus());
      if (e.key === "ArrowUp") (e.preventDefault(), items[(i - 1 + items.length) % items.length].focus());
    };
  },

  close() {
    for (const menu of $$(".menu")) {
      menu.hidden = true;
      menu.innerHTML = "";
    }
  },

  init() {
    document.addEventListener("click", e => {
      if (!e.target.closest(".menu, [aria-haspopup]")) this.close();
    });
    document.addEventListener("contextmenu", e => {
      if (!e.defaultPrevented) this.close();
    });
  },
};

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
  clear(kind) {
    localStorage.removeItem("recent." + kind);
  },
  render(kind, el, open) {
    const l = this.list(kind);
    const again = () => this.render(kind, el, open);
    if (!l.length) {
      el.innerHTML = "";
      return;
    }
    el.className = "recent";
    const glyph = kind === "packages" ? "&#xE7B8;" : "&#xE8A5;"; // Package, Document
    el.innerHTML = `<div class="recent-head"><h3>Recent</h3><button class="link" data-command="clear" title="Empty this list. The files stay where they are.">Clear</button></div><ul>${l
      .map((p, i) => `<li><span class="icon" aria-hidden="true">${glyph}</span><button data-i="${i}">${esc(basename(p))}</button><span class="path" title="${esc(p)}">${esc(dirname(p))}</span></li>`)
      .join("")}</ul>`;
    $$("li button", el).forEach(b => (b.onclick = () => open(l[+b.dataset.i])));
    $('[data-command="clear"]', el).onclick = () => (this.clear(kind), again());
    $$("li", el).forEach((li, i) => {
      li.oncontextmenu = e =>
        menus.context(e, li, [
          [glyph, "Open", () => open(l[i])],
          ["&#xE838;", "Show in Explorer", () => this.reveal(l[i])],
          ["&#xE8C8;", "Copy path", () => copyText(ownPath(l[i]))],
          null,
          ["&#xE711;", "Remove from Recent", () => (this.remove(kind, l[i]), again())],
        ]);
    });
  },
  async reveal(path) {
    const { exists } = await host.call("probe", path);
    if (exists) host.call("reveal", path);
    else toast(`${basename(path)} was not found.`, 6000);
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

// A setting that is kept for each definition, by its path: `field` of the entries of the list `name`. A definition with
// the default, null, is not listed.
const perDefinition = (name, field) => {
  const key = path => path.replace(/\\/g, "/").toLowerCase();
  return {
    get: path => settings.get(name, []).find(e => e.path === key(path))?.[field] ?? null,
    set(path, value) {
      const others = settings.get(name, []).filter(e => e.path !== key(path));
      settings.set(name, value === null ? others : [{ path: key(path), [field]: value }, ...others].slice(0, 100));
    },
  };
};

// What the Editor builds a definition into, as `kompou build --target`: "msi" is the default. App.info.targets has those that
// this kompou-gui was built with (KOMPOU_MACOS_TARGETS, KOMPOU_LINUX_TARGETS); a choice that it cannot build is kept, but not used.
const targets = {
  systems: { msi: "Windows", pkg: "macOS", dmg: "macOS", deb: "Linux", rpm: "Linux" },
  experimental: ["deb", "rpm"], // docs/linux.md
  label(target) {
    return `.${target} (${this.systems[target]}${this.experimental.includes(target) ? ", experimental" : ""})`;
  },
  chosen: perDefinition("targets", "target"),
  get(path) {
    const chosen = this.chosen.get(path);
    return App.info.targets.includes(chosen) ? chosen : "msi";
  },
  set(path, target) {
    this.chosen.set(path, target === "msi" ? null : target);
  },
};

// What the Editor does for a definition: ICE validation, and a build after every save. A definition without a choice of its own
// has the one that was for every definition up to v1.4.0, if there is one.
const buildOption = (name, first) => {
  const chosen = perDefinition(name + "ByDefinition", "on");
  const common = () => settings.get(name, first);
  return {
    get: path => chosen.get(path) ?? common(),
    set: (path, on) => chosen.set(path, on === common() ? null : on),
  };
};
const buildOptions = { validate: buildOption("validate", false), autobuild: buildOption("autobuild", true) };

// The folder a package is written to: the one the user chose for the definition, or kompou-out\msi, pkg, ... next to the
// definition. Not msi, pkg, ... alone: a definition can have a folder of that name with files to install, and would then
// install the packages of the builds before; importDirectory() leaves kompou-out out (src/frontend/runtime.js). The build makes
// the folder when it is not there.
const outputs = {
  chosen: perDefinition("outputs", "folder"),
  folder(path) {
    return this.chosen.get(path) ?? dirname(path) + "\\kompou-out\\" + targets.get(path);
  },
  package(path) {
    return this.folder(path).replace(/\\+$/, "") + "\\" + basename(path).replace(/\.[^.]+$/, "") + "." + targets.get(path);
  },
};

// The panes beside the content: the Editor's Project (left) and Build (right), the Previewer's sections (left). Each can be
// hidden, with the buttons of the top bar or Ctrl+3 and Ctrl+4, and its edge dragged; where they are does not change.
// What the user set is kept for the next start. A window too narrow for it shows them narrower, without forgetting it.
const panes = {
  // The width at first, and its limits, in px. In a narrow window, the first of a mode gives way first.
  all: {
    build: { mode: "editor", side: "right", name: "Build pane", width: 380, min: 320, max: 720 },
    project: { mode: "editor", side: "left", name: "Project pane", width: 240, min: 160, max: 480 },
    sections: { mode: "previewer", side: "left", name: "list of sections", width: 280, min: 200, max: 480 },
  },
  content: 340, // what is left for the content at least: a window of the smallest size has both panes at first
  state: {}, // id -> { width, hidden }: only what the user changed

  init() {
    this.state = settings.get("panes", {});
    for (const id of Object.keys(this.all)) this.bind(id);
    for (const side of ["left", "right"]) $(`#toggle-${side}`).onclick = () => this.toggle(side);
    window.addEventListener("resize", () => this.update());
    this.update();
  },

  set(id, change) {
    this.state[id] = { ...this.state[id], ...change };
    settings.set("panes", this.state);
    this.update();
  },

  shown(id) {
    return !this.state[id]?.hidden;
  },

  /// The widths the panes of a mode have in this window.
  widths(mode) {
    const ids = Object.keys(this.all).filter(id => this.all[id].mode === mode && this.shown(id));
    const widths = {};
    for (const id of ids) widths[id] = Math.max(this.all[id].min, Math.min(this.state[id]?.width ?? this.all[id].width, this.all[id].max));
    let over = ids.reduce((sum, id) => sum + widths[id], this.content) - window.innerWidth;
    for (const id of ids) {
      const cut = Math.max(0, Math.min(over, widths[id] - this.all[id].min));
      widths[id] -= cut;
      over -= cut;
    }
    return widths;
  },

  /// The nearest width to `width` that the pane can have without making another one narrower.
  limit(id, width) {
    const { mode, min, max } = this.all[id];
    const { [id]: own, ...others } = this.widths(mode);
    const room = window.innerWidth - this.content - Object.values(others).reduce((sum, w) => sum + w, 0);
    return Math.round(Math.max(min, Math.min(width, max, room)));
  },

  update() {
    for (const [id, p] of Object.entries(this.all)) {
      const width = this.widths(p.mode)[id];
      const splitter = $(`#${id}-splitter`);
      $(`#${id}-pane`).hidden = splitter.hidden = width === undefined;
      if (width === undefined) continue;
      $(`#${p.mode}-layout`).style.setProperty("--" + id, width + "px");
      for (const [name, value] of [["valuenow", width], ["valuemin", p.min], ["valuemax", p.max]]) splitter.setAttribute("aria-" + name, value);
    }
    for (const [side, key] of [["left", 3], ["right", 4]]) {
      const id = this.at(side);
      const button = $(`#toggle-${side}`);
      button.disabled = !id;
      button.setAttribute("aria-pressed", !!id && this.shown(id));
      button.title = id ? `${this.shown(id) ? "Hide" : "Show"} the ${this.all[id].name} (Ctrl+${key})` : `The ${side} pane (Ctrl+${key})`;
    }
  },

  /// The pane on a side of what the window shows now; none on a start page.
  at(side) {
    return Object.keys(this.all).find(id => this.all[id].side === side && this.all[id].mode === App.mode && !$(`#${App.mode}-layout`).hidden);
  },

  toggle(side) {
    const id = this.at(side);
    if (!id) return;
    // What is hidden cannot keep the focus.
    if (this.shown(id) && $(`#${id}-pane`).contains(document.activeElement)) $(`#toggle-${side}`).focus();
    this.set(id, { hidden: this.shown(id) });
  },

  bind(id) {
    const { side, mode, min, width: first } = this.all[id];
    const splitter = $(`#${id}-splitter`);
    const wider = side === "left" ? 1 : -1; // the direction that makes the pane wider
    splitter.onpointerdown = e => {
      if (e.button !== 0) return;
      e.preventDefault();
      splitter.setPointerCapture(e.pointerId);
      splitter.classList.add("dragging");
      const before = this.state[id];
      const from = this.widths(mode)[id];
      let width = from;
      const end = () => {
        splitter.onpointermove = splitter.onpointerup = splitter.onpointercancel = null;
        splitter.classList.remove("dragging");
      };
      splitter.onpointermove = m => {
        width = from + (m.clientX - e.clientX) * wider;
        this.state[id] = { ...before, width: this.limit(id, width) };
        this.update();
      };
      splitter.onpointerup = () => {
        end();
        if (width === from) return;
        // Pushed well past its narrowest: hidden, and as wide as before when it is shown again.
        if (width < min / 2) this.set(id, { width: from, hidden: true });
        else this.set(id, {});
      };
      splitter.onpointercancel = () => {
        end();
        this.state[id] = before;
        this.update();
      };
    };
    splitter.ondblclick = () => this.set(id, { width: first });
    splitter.onkeydown = e => {
      const step = { ArrowLeft: -16, ArrowRight: 16 }[e.key];
      if (!step || e.ctrlKey || e.altKey || e.metaKey) return;
      e.preventDefault();
      this.set(id, { width: this.limit(id, this.widths(mode)[id] + step * wider) });
    };
  },
};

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
// in style.css.
function applySystemLook(palette) {
  const names = ["light3", "light2", "light1", "", "dark1", "dark2", "dark3"];
  (palette || []).forEach((c, i) => {
    if (i < names.length && /^#[0-9a-f]{6}$/i.test(c))
      document.documentElement.style.setProperty("--sys-accent" + (names[i] ? "-" + names[i] : ""), c);
  });
}

// The light or dark theme: the user's choice in the Theme menu, or the system's, also when that changes while the app runs.
// style.css reads it from data-theme; the host gives it to the title bar.
const theme = {
  choices: [["system", "&#xE7F4;", "System"], ["light", "&#xE706;", "Light"], ["dark", "&#xE708;", "Dark"]],
  system: matchMedia("(prefers-color-scheme: dark)"),
  changed: [], // functions to call after a change

  choice() {
    const saved = settings.get("theme", "system");
    return this.choices.some(([id]) => id === saved) ? saved : "system";
  },
  dark() {
    return this.choice() === "system" ? this.system.matches : this.choice() === "dark";
  },
  choose(id) {
    settings.set("theme", id);
    this.apply();
  },

  apply() {
    document.documentElement.dataset.theme = this.dark() ? "dark" : "light";
    // On macOS and Linux the title bar's theme is also what the page gets as the system's. With "system" the host gives the
    // window the system's theme back, and the query changes after this call.
    host.call("setTheme", this.dark(), this.choice() !== "system");
    for (const f of this.changed) f();
  },

  init() {
    this.system.addEventListener("change", () => this.apply());
    this.apply();
  },
};

// The esbuild that compiles TypeScript definitions: the one the user chose, for every project, or else the one the host finds
// for the open definition.
const esbuild = {
  entry: "", // the definition it was looked for
  path: "", // "" when none was found
  changed: [], // functions to call when it was looked for

  chosen: () => settings.get("esbuild", ""),
  async find(entry = this.entry) {
    this.entry = entry;
    const path = await host.call("findEsbuild", entry, this.chosen());
    if (this.entry !== entry) return; // another definition was opened meanwhile
    this.path = path;
    for (const f of this.changed) f();
  },
  async choose() {
    const r = await host.job("pickFile", "exe", this.path ? dirname(this.path) : "", []);
    if (!r.path) return;
    settings.set("esbuild", r.path);
    await this.find();
  },
  reset() {
    settings.set("esbuild", "");
    return this.find();
  },
};

// The Settings menu of the top bar: what is for every project. What is for one project is in its panes.
const settingsMenu = {
  init() {
    const menu = $("#settings-menu");
    menus.attach(
      $("#settings-button"),
      menu,
      () =>
        `<section><h3>Appearance</h3><div class="setting"><span class="name">Theme</span><div class="seg" role="group" aria-label="Theme">` +
        theme.choices.map(([id, glyph, text]) => `<button data-theme-choice="${id}"><span class="icon" aria-hidden="true">${glyph}</span>${text}</button>`).join("") +
        `</div></div></section>` +
        `<section><h3>Build tools</h3><div class="setting"><span class="name">esbuild` +
        `<button class="subtle info" data-command="explain" aria-expanded="false" aria-controls="esbuild-note" aria-label="What esbuild is for" title="What esbuild is for"><span class="icon" aria-hidden="true">&#xE946;</span></button></span>` +
        `<button class="small" data-command="choose">Change…</button><button class="small" data-command="reset" title="Use the esbuild that Kompou finds by itself again">Reset</button>` +
        `<div class="note" id="esbuild-note" hidden>Compiles TypeScript definitions. Kompou finds one by itself: the project's own first, then the one next to kompou-gui.</div>` +
        `<div class="value"></div></div></section>`,
      () => {
        const explain = $('[data-command="explain"]', menu), note = $("#esbuild-note");
        explain.onclick = () => explain.setAttribute("aria-expanded", !(note.hidden = !note.hidden));
        for (const b of $$("[data-theme-choice]", menu)) b.onclick = () => theme.choose(b.dataset.themeChoice);
        $('[data-command="choose"]', menu).onclick = () => esbuild.choose();
        $('[data-command="reset"]', menu).onclick = () => esbuild.reset();
        this.update();
        esbuild.find();
      },
    );
    theme.changed.push(() => this.update());
    esbuild.changed.push(() => this.update());
  },
  /// Shows the settings in the menu, when it is open.
  update() {
    const menu = $("#settings-menu");
    if (menu.hidden && !menu.innerHTML) return;
    for (const b of $$("[data-theme-choice]", menu)) {
      const chosen = b.dataset.themeChoice === theme.choice();
      b.classList.toggle("active", chosen);
      b.setAttribute("aria-pressed", chosen);
    }
    $(".value", menu).textContent = esbuild.path || "Not found";
    $('[data-command="choose"]', menu).textContent = esbuild.path ? "Change…" : "Choose…";
    $('[data-command="reset"]', menu).disabled = !esbuild.chosen();
  },
  /// Opens the menu, or closes it: Ctrl+, and the menu bar of macOS.
  toggle() {
    if ($("#modal").hidden) $("#settings-button").click();
  },
};

// How the text of the code editor looks, for every file: the Text menu above the code, and Ctrl++, Ctrl+- and Ctrl+0 for the
// size. Only what the user changed is kept.
const codeText = {
  steps: {
    size: { name: "Size", first: 13, min: 8, max: 40, step: 1, text: v => `${v} px` },
    spacing: { name: "Letter spacing", first: 0, min: -10, max: 30, step: 1, text: v => `${v > 0 ? "+" : ""}${v} %` }, // of the size
    line: { name: "Line height", first: 15, min: 11, max: 25, step: 1, text: v => (v / 10).toFixed(1) }, // tenths of the size
  },
  options: {
    wrap: { name: "Wrap long lines", first: false },
    whitespace: { name: "Show whitespace", first: true, title: "Show spaces as dots and tabs as arrows; trailing whitespace is marked" },
  },
  changed: [], // functions to call after a change

  get(name) {
    // Whitespace had its own setting before this menu.
    if (name === "whitespace") return settings.get("showWhitespace", this.options.whitespace.first);
    const saved = settings.get("codeText", {})[name];
    const step = this.steps[name];
    if (!step) return saved ?? this.options[name].first;
    return Number.isFinite(saved) ? Math.max(step.min, Math.min(saved, step.max)) : step.first;
  },
  set(name, value) {
    if (name === "whitespace") settings.set("showWhitespace", value);
    else settings.set("codeText", { ...settings.get("codeText", {}), [name]: value });
    this.apply();
  },
  /// Makes a value one step larger (1) or smaller (-1).
  move(name, by) {
    const { min, max, step } = this.steps[name];
    this.set(name, Math.max(min, Math.min(this.get(name) + by * step, max)));
  },
  /// Gives the values with steps back as they were at first; the options stay.
  reset() {
    settings.set("codeText", { wrap: this.get("wrap") });
    this.apply();
  },
  apply() {
    for (const f of this.changed) f();
    this.update($("#text-menu"));
  },

  init() {
    menus.attach(
      $("#text-button"),
      $("#text-menu"),
      () =>
        Object.entries(this.steps).map(([id, { name }]) =>
          `<div class="step" role="group" aria-label="${name}"><span>${name}</span><button data-step="${id}" data-by="-1" aria-label="${name}: less">−</button>` +
          `<output data-value="${id}"></output><button data-step="${id}" data-by="1" aria-label="${name}: more">+</button></div>`).join("") +
        `<button class="small" data-command="reset">Reset</button><hr>` +
        Object.entries(this.options).map(([id, { name, title }]) => `<label${title ? ` title="${title}"` : ""}><input type="checkbox" data-option="${id}"> ${name}</label>`).join(""),
      menu => {
        for (const b of $$("[data-step]", menu)) b.onclick = () => this.move(b.dataset.step, +b.dataset.by);
        for (const box of $$("[data-option]", menu)) box.onchange = () => this.set(box.dataset.option, box.checked);
        $('[data-command="reset"]', menu).onclick = () => this.reset();
        this.update(menu);
      },
      true, // over the ends of the lines, not their starts
    );
  },
  /// Shows the values in the menu, when it is open.
  update(menu) {
    for (const out of $$("[data-value]", menu)) out.textContent = this.steps[out.dataset.value].text(this.get(out.dataset.value));
    // Not `disabled`, which takes the focus from a button that is being pressed.
    for (const b of $$("[data-step]", menu)) b.setAttribute("aria-disabled", this.get(b.dataset.step) === this.steps[b.dataset.step][+b.dataset.by < 0 ? "min" : "max"]);
    for (const box of $$("[data-option]", menu)) box.checked = this.get(box.dataset.option);
    for (const b of $$('[data-command="reset"]', menu)) b.disabled = Object.entries(this.steps).every(([id, { first }]) => this.get(id) === first);
  },
};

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
    menus.attach(
      button,
      $("#examples-menu"),
      () =>
        `<div class="menu-head">Examples <span class="menu-note">copied to ${esc(this.info.workspace)} to open</span></div>` +
        this.entriesHtml("menu-item"),
      menu => this.bind(menu),
    );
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
        menus.close();
        const item = this.info.items[+b.dataset.i];
        this.open(item, item.entries[+b.dataset.j]);
      };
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

// --------------------------------------------------------------- practices
// How a kind of product is installed (practices/README.md), in the Practices dialog of the top bar. Kompou's own
// practices come with it (practices/ next to the program; on macOS inside kompou-gui.app). The user's own are read
// first and take the place of one with the same id: the files and folders they add here (kept by the host for
// kompou and kompou-gui alike, as `kompou practices add` does) and "Kompou Practices" in their Documents folder.
// The paths here are the host's, as it gives them: the page only shows them and hands them back.
const practices = {
  info: null,

  init() {
    $("#practices-button").onclick = () => this.show();
  },

  async load() {
    try {
      this.info = await host.call("practices");
    } catch (e) {
      this.info = { practices: [], problems: [{ path: "", message: String(e.message || e) }], places: [], added: [] };
    }
  },

  async show() {
    await this.load();
    showModal("Practices", this.html());
    this.bind();
  },

  originLabel(p) {
    return { vendor: "Kompou", added: "Added by you", documents: "Your folder", environment: "KOMPOU_PRACTICE_PATH", "command line": "Command line" }[p.origin] || p.origin;
  },

  html() {
    const { practices: list = [], problems = [], added = [], userFolder = "" } = this.info;
    const used = list.filter(p => !p.hiddenBy);
    const hidden = list.filter(p => p.hiddenBy);
    const row = (p, i) =>
      `<li class="practice${p.hiddenBy ? " hidden-practice" : ""}">` +
      `<span class="icon" aria-hidden="true">&#xE73E;</span>` +
      `<span class="practice-text"><span class="practice-name">${esc(p.title.en || p.id)}</span>` +
      (p.title.ja ? `<span class="practice-sub" lang="ja">${esc(p.title.ja)}</span>` : "") +
      `<span class="practice-sub"><span class="badge${p.vendor ? "" : " badge-user"}">${esc(this.originLabel(p))}</span> ${esc(p.id)}` +
      (p.checkedOn ? ` · checked on ${esc(p.checkedOn)}` : "") +
      `</span>` +
      `<span class="practice-path" title="${esc(p.path)}">${esc(p.path)}</span>` +
      (p.hiddenBy ? `<span class="practice-sub">Not used: ${esc(p.hiddenBy)} has the same id and comes first.</span>` : "") +
      `</span><span class="practice-commands">` +
      (p.hiddenBy ? "" : `<button class="subtle" data-create="${i}" title="Make a new installer.ts from this practice">New installer…</button>`) +
      `<button class="subtle" data-reveal="${i}" title="Show in Explorer" data-page-text>Show</button></span></li>`;
    const index = p => list.indexOf(p);
    let html =
      `<p class="question">A practice says how a kind of product is installed — the folders, the files and what to check — ` +
      `with the documents it comes from. Kompou's own come with it; yours are read first and take the place of one with the same id.</p>`;
    html += used.length
      ? `<ul class="practice-list">${used.map(p => row(p, index(p))).join("")}</ul>`
      : `<p class="hint">No practices were found.</p>`;
    if (hidden.length) html += `<h3>Not used</h3><ul class="practice-list">${hidden.map(p => row(p, index(p))).join("")}</ul>`;
    if (problems.length)
      html +=
        `<h3>Not read</h3><ul class="practice-problems">` +
        problems.map(p => `<li><span class="icon" aria-hidden="true">&#xE7BA;</span><span><code>${esc(p.path)}</code>: ${esc(p.message)}</span></li>`).join("") +
        `</ul>`;
    html += `<h3>Your practices</h3>`;
    html += userFolder
      ? `<p class="hint">Put practice files (<code>&lt;id&gt;.json</code>) in <code>${esc(userFolder)}</code>, or add files and folders from anywhere.</p>`
      : `<p class="hint">Add practice files (<code>&lt;id&gt;.json</code>) or folders of them.</p>`;
    if (added.length)
      html +=
        `<ul class="practice-paths">` +
        added.map((p, i) => `<li><code title="${esc(p)}">${esc(p)}</code><button class="subtle" data-remove="${i}" title="Stop using this path (the files stay)">Remove</button></li>`).join("") +
        `</ul>`;
    html +=
      `<div class="dialog-commands">` +
      (userFolder ? `<button data-command="folder" title="${esc(userFolder)}">Open my folder</button>` : "") +
      `<button data-command="add-folder">Add a folder…</button><button class="primary" data-command="add-file">Add a practice…</button></div>`;
    return html;
  },

  bind() {
    const body = $("#modal-body");
    for (const b of $$("button[data-reveal]", body)) b.onclick = () => host.call("reveal", this.info.practices[+b.dataset.reveal].path);
    for (const b of $$("button[data-create]", body)) b.onclick = () => practiceForm.show(this.info.practices[+b.dataset.create]);
    for (const b of $$("button[data-remove]", body)) b.onclick = () => this.change("remove", this.info.added[+b.dataset.remove]);
    for (const b of $$("button[data-command]", body))
      b.onclick = async () => {
        const c = b.dataset.command;
        if (c === "folder") {
          const r = await host.call("openPracticesFolder");
          if (r.error) toast(r.error, 8000);
          return this.refresh();
        }
        const kind = c === "add-folder" ? "folder" : "practice";
        const r = await host.job("pickFile", kind, settings.get("folder.practice", "") || this.info.userFolder || "", []);
        if (!r.path) return;
        settings.set("folder.practice", kind === "folder" ? r.path : r.path.replace(/[\\/][^\\/]*$/, ""));
        await this.change("add", r.path);
      };
  },

  async change(action, path) {
    const r = await host.call("practicePath", action, path);
    if (r.error) toast(r.error, 8000);
    await this.refresh();
  },

  async refresh() {
    if ($("#modal").hidden) return;
    const scroll = $("#modal-body").scrollTop;
    await this.load();
    $("#modal-body").innerHTML = this.html();
    $("#modal-body").scrollTop = scroll;
    this.bind();
  },
};

// ---------------------------------------------------------- new installer
// What the two forms of a new project share: its name and location, what is wrong with the answers, and what follows once the
// host has written it. The project gets a folder of its own, with its name, in the location. The paths are the host's.
const newProject = {
  nameHtml: () =>
    `<div class="form-row"><label class="form-label" for="pq-project">Project name</label>` +
    `<div class="form-control"><input type="text" id="pq-project" placeholder="e.g. my-installer" spellcheck="false" required></div></div>`,
  locationHtml: () =>
    `<div class="form-row"><label class="form-label" for="pq-location">Location</label><div class="form-control">` +
    `<div class="form-folder"><input type="text" id="pq-location" placeholder="Choose a folder" spellcheck="false" required value="${esc(settings.get("folder.projects", ""))}">` +
    `<button data-command="choose">Choose…</button></div><span class="hint" id="pq-path"></span></div></div>`,
  errorsHtml: `<ul class="practice-problems" id="pq-errors" hidden></ul>`,

  showErrors(errors) {
    const list = $("#pq-errors");
    list.innerHTML = errors.map(e => `<li><span class="icon" aria-hidden="true">&#xE7BA;</span><span>${esc(e)}</span></li>`).join("");
    list.hidden = !errors.length;
    if (errors.length) list.scrollIntoView({ block: "nearest" });
  },

  /// The folder that Create makes, as far as the form says it.
  path() {
    const name = $("#pq-project").value.trim(), location = $("#pq-location").value.trim();
    return name && location ? location.replace(/[\\/]+$/, "") + (App.info.os === "Windows" ? "\\" : "/") + name : "";
  },
  showPath() {
    const path = this.path();
    $("#pq-path").textContent = path ? `Makes the folder ${path}` : "The project gets a folder of its own here, with its name.";
  },

  /// Connects the fields, Choose… and Create. `create(location, name)` asks the host for the project, which answers { path } or { errors };
  /// `created(answer)` gives the package to build first and what to tell the user: { target, message }.
  bind(create, created) {
    const body = $("#modal-body");
    const name = $("#pq-project"), location = $("#pq-location");
    name.oninput = location.oninput = () => this.showPath();
    this.showPath();
    $('button[data-command="choose"]', body).onclick = async () => {
      const r = await host.job("pickFile", "folder", location.value.trim(), []);
      if (!r.path) return;
      location.value = r.path;
      this.showPath();
    };
    $('button[data-command="create"]', body).onclick = async () => {
      const missing = [];
      if (!name.value.trim()) missing.push("Enter the project name.");
      if (!location.value.trim()) missing.push("Choose the location.");
      if (missing.length) {
        (name.value.trim() ? location : name).focus();
        return this.showErrors(missing);
      }
      const place = location.value.trim();
      const r = await create(place, name.value.trim());
      if (r.errors) return this.showErrors(r.errors);
      const { target, message } = created(r);
      settings.set("folder.projects", place);
      closeModal();
      targets.set(r.path, target);
      await App.openPath(r.path);
      toast(message, 8000);
    };
  },
};

// New installer… of the top bar and of the Editor's start page: the example definition of `kompou init` (project/NewProject.h)
// for every package that this kompou-gui builds, or for one of them (kompou_createProject).
const newInstaller = {
  html() {
    const one = App.info.targets.map(id => [id, targets.label(id)]);
    const systems = [...new Set(App.info.targets.map(id => targets.systems[id]))];
    const all = one.length > 1 ? [["", `${systems.join(", ").replace(/, (\w+)$/, " and $1")} (${App.info.targets.map(id => "." + id).join(", ")})`]] : [];
    return (
      `<p class="question">Kompou writes an <code>installer.ts</code> that installs one file, <code>README.txt</code>, for you to ` +
      `change into the installer of your product.</p>` +
      `<div class="practice-form">${newProject.nameHtml()}${newProject.locationHtml()}<div class="form-row"><label class="form-label" for="new-package">Package</label><div class="form-control">` +
      `<select id="new-package">${[...all, ...one].map(([id, text]) => `<option value="${id}">${text}</option>`).join("")}</select>` +
      (all.length ? `<span class="hint">One installer.ts can build them all; you choose which one next to Build.</span>` : "") +
      `</div></div></div>` +
      `<p class="hint">For a kind of product with folders of its own, such as an audio plug-in, <button class="link" data-command="practices">start from a practice</button> instead.</p>` +
      newProject.errorsHtml +
      `<div class="dialog-commands"><button data-command="cancel">Cancel</button><button class="primary" data-command="create">Create</button></div>`
    );
  },

  /// What else of the example the user has to replace, for the package chosen ("" for all of them).
  placeholders(chosen) {
    const systems = (chosen ? [chosen] : App.info.targets).map(id => targets.systems[id]);
    const own = [];
    if (systems.includes("macOS")) own.push("your own identifier in place of com.example.my-app");
    if (systems.includes("Linux")) own.push("your own package name, address and license in the linux section");
    return own.map(what => ", and " + what).join("");
  },

  show() {
    menus.close();
    showModal("New installer", this.html());
    const body = $("#modal-body");
    $('button[data-command="practices"]', body).onclick = () => practices.show();
    $('button[data-command="cancel"]', body).onclick = closeModal;
    let chosen;
    newProject.bind(
      (location, name) => host.call("createProject", (chosen = $("#new-package").value), location, name),
      r => ({
        target: r.target,
        message: `Put your own names in place of My App and My Company${this.placeholders(chosen)}, then your files in place of README.txt.`,
      }),
    );
    $("#pq-project").focus();
  },
};

// ------------------------------------------------------- new installer from a practice
// The practice's questions as a form (kompou_practiceForm), and a new project made from the answers
// (kompou_createFromPractice: installer.ts, msi.d.ts, tsconfig.json), which then opens in the Editor. A question for one
// target (the AAX folder) is shown only while that target is chosen. The paths are the host's, as the Practices
// dialog's are.
const practiceForm = {
  form: null,
  practice: null,

  async show(p) {
    const form = await host.call("practiceForm", p.path);
    if (form.error) return toast(form.error, 8000);
    this.form = form;
    this.practice = p;
    showModal(`New installer: ${p.title.en || p.id}`, this.html());
    this.bind();
    this.update();
  },

  html() {
    const f = this.form;
    // How a folder is written on the system that the practice is for.
    const folder = { macos: "/Library/…", linux: "/usr/lib/…" }[f.platform] ?? "%CommonProgramFiles%\\…";
    const lang = settings.get("practice.lang", navigator.language?.startsWith("ja") ? "ja" : "en");
    let h =
      `<p class="question">Kompou writes an <code>installer.ts</code> that installs your product as this practice says, with ` +
      `the facts it follows and their sources as comments. At its top you say where your build puts its files.</p>` +
      `<div class="practice-form">`;
    for (const q of f.questions) {
      const id = `pq-${q.id}`;
      h += `<div class="form-row" data-q="${esc(q.id)}"${q.target ? ` data-target="${esc(q.target)}"` : ""}>`;
      h +=
        `<label class="form-label" for="${esc(id)}">${esc(q.title.en || q.id)}` +
        (q.title.ja ? `<span class="practice-sub" lang="ja">${esc(q.title.ja)}</span>` : "") +
        `</label><div class="form-control">`;
      if (q.type === "name") {
        h += `<input type="text" id="${esc(id)}" placeholder="${esc(q.example ? "e.g. " + q.example : "")}" spellcheck="false">`;
      } else if (q.type === "folder") {
        h +=
          `<input type="text" id="${esc(id)}" placeholder="${folder}" spellcheck="false">` +
          `<span class="hint">Kompou does not know this folder: look it up in ` +
          (q.sourceUrl ? `<button class="link" data-url="${esc(q.sourceUrl)}">${esc(q.sourceUrl)}</button>` : "the SDK") +
          ` and enter it as a ${esc(f.platformName || "Windows")} path.</span>`;
      } else if (q.type === "choice") {
        h +=
          `<select id="${esc(id)}">` +
          q.values.map(v => `<option value="${esc(v.value)}"${q.defaults.includes(v.value) ? " selected" : ""}>${esc(v.title)}</option>`).join("") +
          `</select>`;
      } else if (q.type === "choices") {
        h +=
          `<div class="form-choices" id="${esc(id)}">` +
          q.values
            .map(v => `<label><input type="checkbox" value="${esc(v.value)}"${q.defaults.includes(v.value) ? " checked" : ""}>${esc(v.title)}</label>`)
            .join("") +
          `</div>`;
      }
      // The targets the practice describes but its package cannot install (Audio Unit in a practice for Windows).
      if (q.role === "targets")
        for (const u of f.unsupported || [])
          h += `<span class="hint">${esc(u.title)} is not offered: it is for ${esc(u.platformName ? u.platformName + " only" : "another platform")}, and this package is for ${esc(f.platformName || "Windows")}.</span>`;
      if (q.note?.en)
        h += `<span class="hint">${esc(q.note.en)}</span>` + (q.note.ja ? `<span class="hint" lang="ja">${esc(q.note.ja)}</span>` : "");
      h += `</div></div>`;
    }
    h +=
      newProject.nameHtml() + newProject.locationHtml() +
      `<div class="form-row"><label class="form-label" for="pq-lang">Comments in</label><div class="form-control">` +
      `<select id="pq-lang"><option value="en"${lang === "en" ? " selected" : ""}>English</option><option value="ja"${lang === "ja" ? " selected" : ""}>日本語</option></select>` +
      `</div></div></div>` +
      newProject.errorsHtml +
      `<div class="dialog-commands"><button data-command="back">Back</button><button class="primary" data-command="create">Create</button></div>`;
    return h;
  },

  /// The element of a question's control.
  control(q) {
    return document.getElementById(`pq-${q.id}`);
  },

  /// The targets chosen now (from the question that chooses them), or null if the practice has none.
  chosenTargets() {
    const q = this.form.questions.find(x => x.role === "targets");
    if (!q) return null;
    const el = this.control(q);
    if (q.type === "choice") return [el.value];
    return $$("input:checked", el).map(i => i.value);
  },

  update() {
    const targets = this.chosenTargets();
    for (const row of $$("#modal-body .form-row[data-target]")) row.hidden = !!targets && !targets.includes(row.dataset.target);
  },

  answers() {
    const out = {};
    for (const q of this.form.questions) {
      const el = this.control(q);
      if (el.closest(".form-row").hidden) continue;
      if (q.type === "choices") out[q.id] = $$("input:checked", el).map(i => i.value).join(",");
      else if (el.value.trim()) out[q.id] = el.value.trim();
    }
    return out;
  },

  bind() {
    const body = $("#modal-body");
    body.onchange = () => this.update();
    for (const b of $$("button[data-url]", body)) b.onclick = () => host.call("openExternal", b.dataset.url);
    $('button[data-command="back"]', body).onclick = () => practices.show();
    // A practice is for one system: the first package of it, and what else can be chosen next to Build.
    const { target, more } = {
      macos: { target: "pkg", more: " This definition is for macOS: it builds a .pkg, or a .dmg if you choose that next to Build." },
      linux: { target: "deb", more: " This definition is for Linux: it builds a .deb, or an .rpm if you choose that next to Build." },
    }[this.form.platform] ?? { target: "msi", more: "" };
    const system = targets.systems[target];
    const how = App.info.targets.includes(target)
      ? more
      : ` This definition is for ${system}, and this kompou-gui is built without the ${system} targets: build it with a kompou that has them.`;
    newProject.bind(
      (location, name) => {
        settings.set("practice.lang", $("#pq-lang").value);
        return host.call("createFromPractice", this.practice.path, this.answers(), location, $("#pq-lang").value, name);
      },
      () => ({ target, message: "Put the files your build makes where the paths at the top of installer.ts say, then build." + how }),
    );
  },
};

// -------------------------------------------------------------------- help
// The Help menu of the top bar: pages of the repository (opened in the browser), the check for updates and the About
// dialog. On macOS the menu bar has the same commands; the host sends them as the event "command".
const REPOSITORY = "https://github.com/cocotone/kompou";
const help = {
  commands: {
    documentation: () => help.browse("/blob/main/docs/README.md"),
    repository: () => help.browse(""),
    releases: () => help.browse("/releases"),
    issues: () => help.browse("/issues"),
    updates: () => updates.show(),
    about: () => help.about(),
    settings: () => settingsMenu.toggle(),
  },

  init() {
    const item = (command, glyph, text) =>
      `<button class="menu-item" role="menuitem" data-help="${command}"><span class="icon" aria-hidden="true">${glyph}</span>${text}</button>`;
    menus.attach(
      $("#help-button"),
      $("#help-menu"),
      () =>
        item("documentation", "&#xE8A5;", "Documentation") +
        item("repository", "&#xE8A7;", "Official repository (GitHub)") +
        item("releases", "&#xE8A7;", "Release notes") +
        item("issues", "&#xE8A7;", "Report a problem") +
        `<hr>` +
        item("updates", "&#xE72C;", "Check for updates…") +
        item("about", "&#xE946;", "About Kompou"),
      menu => this.bind(menu),
    );
    host.on("command", name => {
      menus.close();
      this.commands[name]?.();
    });
  },

  bind(root) {
    for (const b of $$("button[data-help]", root))
      b.onclick = () => {
        menus.close();
        this.commands[b.dataset.help]();
      };
  },

  /// Opens a page of the repository in the browser.
  browse(path) {
    host.call("openExternal", REPOSITORY + path);
  },

  about() {
    const { version, os, arch } = App.info;
    showModal(
      "About Kompou",
      `<div class="about"><div class="about-brand">${$(".brand").innerHTML}</div>` +
        `<p class="about-version">Version ${esc(version)} (${esc(os)} ${esc(arch)})</p>` +
        `<p>Build installers for Windows, macOS and Linux from TypeScript.</p>` +
        `<p class="hint">Copyright (c) 2026 COCOTONE, Inc. MIT License.<br>` +
        `The licenses of the third-party code are in the <code>licenses</code> folder of the release.</p></div>` +
        `<div class="dialog-commands"><button data-help="repository">Official repository</button>` +
        `<button data-help="updates">Check for updates…</button></div>`,
    );
    this.bind($("#modal-body"));
  },
};

// The check for updates: asks GitHub's API for the latest release and compares its version with this one. Only when the
// user chooses it: kompou-gui makes no request on its own. Nothing is downloaded or installed; the release page opens in
// the browser.
const updates = {
  /// The files of a release that hold kompou-gui for this system (docs/platforms.md). One of them is enough.
  packages(version) {
    const { os, arch } = App.info;
    if (os === "Windows") return [`kompou-${version}-win-${arch}.zip`];
    if (os === "macOS") return [`kompou-${version}-macos-universal.dmg`];
    return [
      `kompou_${version}_${arch === "x64" ? "amd64" : arch}.deb`,
      `kompou-${version}-1.${arch === "x64" ? "x86_64" : "aarch64"}.rpm`,
      `kompou-${version}-linux-${arch}-gui.tar.gz`,
    ];
  },

  /// Below 0 when version a ("1.2.3") is older than b, 0 when they are the same.
  compare(a, b) {
    const [x, y] = [a, b].map(v => v.split(".").map(Number));
    return x[0] - y[0] || x[1] - y[1] || x[2] - y[2];
  },

  /// The latest release: { version, date, files }. Throws an Error whose message is for the user.
  async latest() {
    const abort = new AbortController();
    const timer = setTimeout(() => abort.abort(), 15000);
    let response, release;
    try {
      response = await fetch(REPOSITORY.replace("//github.com/", "//api.github.com/repos/") + "/releases/latest", {
        signal: abort.signal,
        cache: "no-store",
        credentials: "omit",
      });
      if (response.ok) release = await response.json();
    } catch {
      throw new Error("Kompou could not reach api.github.com. Check the network connection, or look at the releases in your browser.");
    } finally {
      clearTimeout(timer);
    }
    if (response.status === 403 || response.status === 429)
      throw new Error("GitHub is not answering more requests from your network for now (it limits them per address). Try again in an hour, or look at the releases in your browser.");
    const version = /^v(\d+\.\d+\.\d+)$/.exec(release?.tag_name || "")?.[1];
    if (!version) throw new Error(`GitHub did not give the latest release (HTTP ${response.status}). Look at the releases in your browser.`);
    return { version, date: String(release.published_at || "").slice(0, 10), files: (release.assets || []).map(a => a.name) };
  },

  async show() {
    showModal(
      "Check for updates",
      `<div id="update-status" class="update-status" role="status"><div class="update-busy"><div class="spinner"></div><span>Asking GitHub for the latest release…</span></div></div>`,
    );
    const el = $("#update-status");
    let html;
    try {
      html = this.html(await this.latest());
    } catch (e) {
      html = `<p class="question">${esc(e.message)}</p>` + this.commandsHtml("", "Open the releases");
    }
    // The dialog was closed, or another one took its place, while GitHub answered.
    if (!el.isConnected) return;
    el.innerHTML = html;
    for (const b of $$("button[data-page]", el)) b.onclick = () => help.browse(b.dataset.page);
    $('button[data-command="close"]', el).onclick = closeModal;
  },

  commandsHtml(tag, label) {
    return (
      `<div class="dialog-commands"><button data-command="close">Close</button>` +
      `<button class="primary" data-page="/releases${tag ? "/tag/" + esc(tag) : ""}">${label}</button></div>`
    );
  },

  html(latest) {
    const current = App.info.version;
    const order = this.compare(current, latest.version);
    if (order >= 0)
      return (
        `<p class="question"><strong>${order ? "This version is newer than the latest release" : "Kompou is up to date"}</strong></p>` +
        `<p class="question">This is version ${esc(current)}. The latest release is ${esc(latest.version)} (${esc(latest.date)}).</p>` +
        this.commandsHtml("v" + latest.version, "Release notes")
      );
    const packages = this.packages(latest.version);
    const names = packages.map(p => `<code>${esc(p)}</code>`).join(" or ");
    // A release is the latest one as soon as it is made; its packages are uploaded one after another (docs/releasing.md).
    const there = packages.some(p => latest.files.includes(p));
    // The install scripts (docs/install.md) do not install kompou-gui on Linux.
    const script = { Windows: "install.ps1", macOS: "install.sh" }[App.info.os];
    return (
      `<p class="question"><strong>Kompou ${esc(latest.version)} is available</strong></p>` +
      `<p class="question">This is version ${esc(current)}. Version ${esc(latest.version)} was released on ${esc(latest.date)}.</p>` +
      (there
        ? `<p class="question">Download ${names} from the release page.` +
          (script
            ? ` If you installed Kompou with <code>${script}</code>, close kompou-gui and ` +
              `<button class="link" data-page="/blob/main/docs/install.md#updating-and-uninstalling">run the script again</button> instead.`
            : "") +
          `</p>`
        : `<p class="question">The package for this system (${names}) is not on the release page yet. Try again later.</p>`) +
      this.commandsHtml("v" + latest.version, "Open the release page")
    );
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
    panes.update();
    this.updateTitle();
  },

  updateTitle() {
    const view = this.views[this.mode];
    const t = view?.title?.() || "";
    // The host asks before the window is closed with unsaved changes, whichever mode is shown.
    host.call("setUnsaved", !!this.views.editor?.unsaved?.());
    host.call("setTitle", t ? `${t} — Kompou` : "Kompou");
  },

  /// Closes the project or the package shown, back to the start page of its mode. The other mode keeps what it has open.
  async close() {
    if (!$("#modal").hidden || !(await this.views[this.mode]?.close?.())) return;
    menus.close();
    this.setMode(this.mode); // the start page, with its recent files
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
    if (/\.(pkg|dmg|deb|rpm)$/i.test(name)) return toast("Kompou builds .pkg, .dmg, .deb and .rpm files but does not open them. The Previewer shows .msi packages.", 6000);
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
    theme.init();
    settingsMenu.init();
    codeText.init();
    for (const b of $$(".mode")) b.onclick = () => this.setMode(b.dataset.mode);
    $("#new-installer").onclick = () => newInstaller.show();
    $("#open-definition").onclick = () => this.pick("definition");
    $("#open-msi").onclick = () => this.pick("msi");
    $("#close-project").onclick = () => this.close();
    document.addEventListener("click", e => {
      const a = e.target.closest("[data-action]");
      if (a?.dataset.action === "new-installer") newInstaller.show();
      if (a?.dataset.action === "open-definition") this.pick("definition");
      if (a?.dataset.action === "open-msi") this.pick("msi");
    });
    $("#modal-close").onclick = closeModal;
    $("#modal").onclick = e => {
      if (e.target.id === "modal") closeModal();
    };
    document.addEventListener("keydown", e => {
      if (e.key === "Escape" && !$("#modal").hidden) closeModal();
      if (e.key === "Escape") menus.close();
      if (e.ctrlKey && e.key === "1") (e.preventDefault(), this.setMode("editor"));
      if (e.ctrlKey && e.key === "2") (e.preventDefault(), this.setMode("previewer"));
      if (e.ctrlKey && e.key === "3") (e.preventDefault(), panes.toggle("left"));
      if (e.ctrlKey && e.key === "4") (e.preventDefault(), panes.toggle("right"));
      if (e.ctrlKey && !e.shiftKey && e.key.toLowerCase() === "o") (e.preventDefault(), this.pick("definition"));
      if (e.ctrlKey && e.shiftKey && e.key.toLowerCase() === "o") (e.preventDefault(), this.pick("msi"));
      if (e.ctrlKey && !e.shiftKey && e.key.toLowerCase() === "w") (e.preventDefault(), this.close());
      if (e.ctrlKey && e.key === ",") (e.preventDefault(), settingsMenu.toggle());
    });
    // Dropping a file on the window: the host turns the navigation into this event.
    host.on("fileDropped", path => this.openPath(path));

    for (const v of Object.values(this.views)) await v.init?.();
    panes.init();
    menus.init();
    await examples.init();
    practices.init();
    help.init();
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
