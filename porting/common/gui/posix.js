// ---- porting/common/gui/posix.js ------------------------------------------------------------------------------------
// Appended to the root's src/gui/web/app.js by the macOS / Linux builds (porting/<os>/common/Gui.cmake), after the
// OS's own file (porting/macos/common/gui/macos.js, porting/linux/common/gui/linux.js), which sets window.kompouPorting.
// The builds embed the root's page otherwise unchanged. This runs after
// app.js and before editor.js and previewer.js, and adapts what the page assumes of Windows:
//
// 1. Paths. The page joins the paths of a project with "\" and tests for a drive letter. Its own copies of the
//    project's paths are therefore the POSIX paths with "/" written as "\" ("\home\me\app\installer.ts"): paths
//    coming in (the start-up file, the file dialog, a dropped file, a build's output) are turned into that form, and
//    every path going to the host is turned back. The paths of an inspected package (C:\Program Files\...) are
//    Windows paths and stay as they are. Where the page shows a project path, it is shown with "/" again.
// 2. Words: the OS's for the words of Windows (kompouPorting.words: Explorer, the program names without .exe).
// 3. Icons: the page's glyphs of Segoe Fluent Icons, which macOS and Linux do not have, drawn as SVG.
// 4. Fonts: the OS's for the page's Windows fonts (Segoe UI, Cascadia Mono, ...; kompouPorting.fonts).
//
// window.kompouPorting:
//   os            "macOS" or "Linux" (in messages)
//   fonts         { "--sans": ..., "--display": ..., "--mono": ... } over style.css's :root
//   words         [[Windows words, the OS's], ...], replaced in this order in the page's own texts and titles
//   projectRoots  the first folders of the absolute paths of a project ("Users", "home", ...): a path the page shows
//                 that starts with one of them is shown with "/"
(() => {
  "use strict";

  const P = window.kompouPorting;
  const toHost = s => (typeof s === "string" ? s.replace(/\\/g, "/") : s);
  const toPage = s => (typeof s === "string" && s.startsWith("/") ? s.replace(/\//g, "\\") : s);
  const isUrl = s => typeof s === "string" && /^[a-z][a-z0-9+.-]+:/i.test(s);

  // --- 4. Fonts -------------------------------------------------------------------------------------------------
  // style.css names Windows fonts only. On the root element, over the style sheet's :root.
  for (const [name, value] of Object.entries(P.fonts)) document.documentElement.style.setProperty(name, value);

  // --- 1. Paths at the bridge (window.kompou_*: choc's bindings, defined before the page's scripts) ---------------
  const wrap = (name, f) => {
    const original = window["kompou_" + name];
    if (typeof original === "function") window["kompou_" + name] = (...args) => f(original, ...args);
  };
  wrap("init", async original => {
    const info = await original();
    return Object.assign({}, info, { initialPath: toPage(info.initialPath), cwd: toPage(info.cwd) });
  });
  wrap("setTitle", (original, title) => original(toHost(title)));
  wrap("readText", (original, path) => original(toHost(path)));
  wrap("writeText", (original, path, text) => original(toHost(path), text));
  wrap("stat", async (original, list) => {
    const times = await original((list || []).map(toHost));
    const out = {};
    for (const p of list || []) out[p] = times[toHost(p)];
    return out;
  });
  wrap("listSources", (original, entry) => original(toHost(entry)));
  wrap("listFolder", (original, entry, folder) => original(toHost(entry), folder));
  wrap("findEsbuild", (original, entry, explicitPath) => original(toHost(entry), toHost(explicitPath)));
  wrap("openExternal", (original, target) => original(isUrl(target) ? target : toHost(target)));
  wrap("reveal", (original, path) => original(toHost(path)));
  wrap("openInEditor", (original, path, line) => original(toHost(path), line));
  wrap("pickFile", (original, id, kind, initialDir, places) => original(id, kind, toHost(initialDir), (places || []).map(toHost)));
  wrap("probe", async (original, path) => {
    const r = await original(toHost(path));
    return Object.assign({}, r, { definition: toPage(r.definition) });
  });
  wrap("examples", async original => {
    const r = await original();
    return Object.assign({}, r, { root: toPage(r.root), workspace: toPage(r.workspace) });
  });
  wrap("copyExample", async (original, folder, mode) => {
    const r = await original(folder, mode);
    return r && r.path ? Object.assign({}, r, { path: toPage(r.path) }) : r;
  });
  wrap("build", (original, id, request) => {
    const r = Object.assign({}, request);
    for (const k of ["entry", "output", "esbuild", "baseline"]) if (r[k]) r[k] = toHost(r[k]);
    return original(id, r);
  });
  for (const name of ["inspect", "dialogs", "tables"]) wrap(name, (original, id, path, ...rest) => original(id, toHost(path), ...rest));

  // A dropped file: the host writes file:///home/me/a.ts as \\home\me\a.ts (a UNC path on Windows).
  const event = window.kompouHost.event;
  window.kompouHost.event = (name, payload) =>
    event.call(window.kompouHost, name, name === "fileDropped" && typeof payload === "string" ? payload.replace(/^\\{2,}/, "\\") : payload);

  // Paths that come in through App and the views (the file dialog's result, the start-up file, a build's output).
  const openPath = App.openPath;
  App.openPath = function (path) {
    return openPath.call(this, toPage(path));
  };
  App.views = new Proxy(App.views, {
    set(views, name, view) {
      if (view && typeof view.open === "function") {
        const open = view.open;
        view.open = function (path, ...rest) {
          return open.call(this, toPage(path), ...rest);
        };
      }
      views[name] = view;
      return true;
    },
  });

  // --- 2. Words, and project paths shown with "/" -------------------------------------------------------------------
  // The names of folders have spaces, quotes and parentheses in them ("Kompou Examples"): a path goes on to its last "\".
  const projectPath = new RegExp(`(^|[\\s"'(:])(\\\\(?:${P.projectRoots.join("|")})(?![^\\\\\\s"')])(?:[^\\\\":\\n]*\\\\)*)`, "g");
  const rewrite = s => {
    let out = s;
    for (const [from, to] of P.words) out = out.split(from).join(to);
    return out.replace(projectPath, (_, before, path) => before + path.replace(/\\/g, "/"));
  };
  // The page's own words only: not the code, the package's report or the build's output. A dialog of the page's own
  // in the modal (the examples' question, the Practices dialog's buttons) marks its words with data-page-text, at any
  // depth.
  const skip = el => {
    const other = el.closest?.("#code, #report-body, #diagnostics, #build-log, #modal-body");
    const own = el.closest?.("[data-page-text]");
    return !!other && !(own && other.contains(own));
  };
  const fix = node => {
    if (node.nodeType === Node.TEXT_NODE) {
      if (node.parentElement && !skip(node.parentElement)) {
        const t = rewrite(node.nodeValue);
        if (t !== node.nodeValue) node.nodeValue = t;
      }
      return;
    }
    if (node.nodeType !== Node.ELEMENT_NODE) return;
    if (skip(node)) {
      for (const own of node.querySelectorAll("[data-page-text]")) if (!skip(own)) fix(own);
      return;
    }
    if (node.hasAttribute("title")) {
      const t = rewrite(node.getAttribute("title"));
      if (t !== node.getAttribute("title")) node.setAttribute("title", t);
    }
    for (const child of node.childNodes) fix(child);
  };

  // --- 3. Icons ---------------------------------------------------------------------------------------------------
  // The page draws its icons with Segoe Fluent Icons (Segoe MDL2 Assets on Windows 10, the same code points), which
  // macOS and Linux do not have: they would show as empty boxes. Each glyph the page uses is drawn here as a 16 px
  // outline in the colour of the text: inline in the page's .icon elements, and as a mask in the style sheet's ::before
  // rules. A glyph missing here keeps its box and is reported once on the console; porting.gui-icons
  // (porting/common/gui/CheckIcons.cmake) lists the ones the page uses without a drawing.
  const ICONS = {
    E706: '<circle cx="8" cy="8" r="3"/><path d="M8 1.5v1.5M8 13v1.5M1.5 8H3M13 8h1.5M3.4 3.4l1.1 1.1M11.5 11.5l1.1 1.1M3.4 12.6l1.1-1.1M11.5 4.5l1.1-1.1"/>', // Brightness (the sun)
    E708: '<path d="M13.5 9.75A6 6 0 1 1 6.25 2.5a4.75 4.75 0 0 0 7.25 7.25z"/>', // QuietHours (the moon)
    E710: '<path d="M8 2.5v11M2.5 8h11"/>', // Add
    E711: '<path d="M4 4l8 8M12 4l-8 8"/>', // Cancel
    E713: // Setting
      '<path d="M12.81 6.62L14.67 6.94L14.67 9.06L12.81 9.38L12.37 10.42L13.46 11.97L11.97 13.46L10.42 12.37L9.38 12.81' +
      'L9.06 14.67L6.94 14.67L6.62 12.81L5.58 12.37L4.03 13.46L2.54 11.97L3.63 10.42L3.19 9.38L1.33 9.06L1.33 6.94' +
      'L3.19 6.62L3.63 5.58L2.54 4.03L4.03 2.54L5.58 3.63L6.62 3.19L6.94 1.33L9.06 1.33L9.38 3.19L10.42 3.63L11.97 2.54' +
      'L13.46 4.03L12.37 5.58Z"/><circle cx="8" cy="8" r="2"/>',
    E72B: '<path d="M13.5 8h-11M7 3.5L2.5 8L7 12.5"/>', // Back
    E72C: '<path d="M12.9 9A5 5 0 1 1 12.33 5.5"/><path d="M12.33 2v3.5H8.83"/>', // Refresh
    E73E: '<path d="M2.5 8.5l3.5 3.5l7.5-8"/>', // CheckMark
    E74E: '<path d="M2.5 2.5h8.5l2.5 2.5v8.5h-11z"/><path d="M5 2.5v3h5.5v-3M5 13.5V9h6v4.5"/>', // Save
    E76C: '<path d="M6 3.5L10.5 8L6 12.5"/>', // ChevronRight
    E7B8: '<path d="M8 1.5l6 3v7l-6 3l-6-3v-7z"/><path d="M2 4.5l6 3l6-3M8 7.5v7"/>', // Package
    E7BA: '<path d="M8 2L1.5 13.5h13z"/><path d="M8 6.5V10M8 12v.01"/>', // Warning
    E7F4: '<path d="M1.5 2.5h13v8.5h-13zM8 11v2.5M5 13.5h6"/>', // TVMonitor
    E838: '<path d="M1.5 12.5v-9h4L7 5h5v2"/><path d="M1.5 12.5l2-5.5h11l-2 5.5z"/>', // FolderOpen
    E890: '<path d="M1.5 8S4 3.5 8 3.5S14.5 8 14.5 8S12 12.5 8 12.5S1.5 8 1.5 8z"/><circle cx="8" cy="8" r="2"/>', // View
    E897: '<path d="M5.25 5.5a2.75 2.75 0 1 1 4.6 2.05C8.7 8.5 8 9 8 10.25M8 13v.01"/>', // Help
    E8A5: '<path d="M3.5 1.5h6l3 3v10h-9z"/><path d="M9.5 1.5v3h3"/>', // Document
    E8A7: '<path d="M7 2.5H2.5v11h11V9"/><path d="M9.5 2.5h4v4M13.5 2.5l-6 6"/>', // OpenInNewWindow
    E8C8: '<path d="M5.5 5.5h8v8h-8z"/><path d="M10.5 5.5v-3h-8v8h3"/>', // Copy
    E8D2: '<path d="M3.5 13L8 3l4.5 10M5 9.75h6"/>', // Font (an A)
    E8D7: '<circle cx="5" cy="11" r="2.75"/><path d="M7 9l6.5-6.5M11 4.5l1.75 1.75"/>', // Permissions (a key)
    E8E5: '<path d="M1.5 3.5H6L7.5 5h7v8h-13z"/>', // OpenFile (a folder)
    E8F1: '<path d="M2.5 2.5h3v11h-3zM6.5 2.5h3v11h-3z"/><path d="M10.4 3.4l2.4-.7l2.7 10.1l-2.4.7z"/>', // Library (books)
    E8FD: '<path d="M6 4h8M6 8h8M6 12h8M2.5 4v.01M2.5 8v.01M2.5 12v.01"/>', // BulletedList
    E90C: '<path d="M1.5 2.5h13v11h-13zM6 2.5v11"/><path d="M3.25 5h1M3.25 7.25h1M3.25 9.5h1"/>', // DockLeft
    E90D: '<path d="M1.5 2.5h13v11h-13zM10 2.5v11"/><path d="M11.75 5h1M11.75 7.25h1M11.75 9.5h1"/>', // DockRight
    E930: '<circle cx="8" cy="8" r="6.5"/><path d="M5 8.25l2 2l4-4.25"/>', // Completed
    E946: '<circle cx="8" cy="8" r="6.5"/><path d="M8 7.25v4M8 4.75v.01"/>', // Info
    EA39: '<circle cx="8" cy="8" r="6.5"/><path d="M5.75 5.75l4.5 4.5M10.25 5.75l-4.5 4.5"/>', // ErrorBadge
  };
  const svg = (body, colour) =>
    `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" width="16" height="16" fill="none" stroke="${colour}" ` +
    `stroke-width="1.25" stroke-linecap="round" stroke-linejoin="round" style="display:inline-block;vertical-align:-0.125em;width:1em;height:1em">${body}</svg>`;
  const unknown = new Set();
  // The code ("E838") of a text that is one glyph of the icon font, if drawn here.
  const glyph = text => {
    const t = (text || "").trim();
    const c = t.length === 1 ? t.charCodeAt(0) : 0;
    if (c < 0xe000 || c > 0xf8ff) return null;
    const code = c.toString(16).toUpperCase();
    if (ICONS[code]) return code;
    if (!unknown.has(code)) {
      unknown.add(code);
      console.warn(`kompou-gui: no drawing of the icon U+${code} for ${P.os} (porting/common/gui/posix.js)`);
    }
    return null;
  };
  const drawIcon = el => {
    const code = el.children.length === 0 ? glyph(el.textContent) : null;
    if (code) el.innerHTML = svg(ICONS[code], "currentColor");
  };
  const drawIcons = node => {
    const el = node.nodeType === Node.ELEMENT_NODE ? node : node.parentElement;
    if (!el || el.closest("#code")) return; // the code editor's own lines
    const own = el.closest(".icon");
    if (own) drawIcon(own);
    for (const e of el.querySelectorAll(".icon")) drawIcon(e);
  };
  // The ::before rules with a glyph as their content: the mask of the glyph's drawing over the text's colour. The rule
  // that also sets the font (the glyph's size and place) gets the box; the others (a kind's glyph and colour) only
  // change the mask.
  const restyle = rules => {
    for (const rule of rules) {
      if (rule.cssRules) restyle(rule.cssRules);
      if (!rule.style || !/::before/.test(rule.selectorText || "")) continue;
      const m = /^"(?:\\([0-9a-f]{4}) ?|([^"]))"$/i.exec(rule.style.content);
      const code = m && (m[1] ? glyph(String.fromCharCode(parseInt(m[1], 16))) : glyph(m[2]));
      if (!code) continue;
      rule.style.setProperty("content", '""');
      rule.style.setProperty("-webkit-mask-image", `url("data:image/svg+xml,${encodeURIComponent(svg(ICONS[code], "#000"))}")`);
      if (rule.style.fontFamily) {
        rule.style.setProperty("background-color", "currentColor");
        rule.style.setProperty("-webkit-mask-repeat", "no-repeat");
        rule.style.setProperty("-webkit-mask-position", "center");
        rule.style.setProperty("-webkit-mask-size", "1em 1em");
        if (!rule.style.width) rule.style.setProperty("width", "1em");
        rule.style.setProperty("height", "1em");
      }
    }
  };
  const restyleAll = () => {
    for (const sheet of document.styleSheets) {
      try {
        restyle(sheet.cssRules);
      } catch {
        // not readable (not the page's own)
      }
    }
  };

  const start = () => {
    fix(document.body);
    restyleAll();
    drawIcons(document.body);
    new MutationObserver(changes => {
      for (const c of changes) {
        if (c.type === "characterData") fix(c.target);
        else if (c.type === "attributes") fix(c.target);
        else for (const n of c.addedNodes) fix(n);
        if (c.type === "characterData") drawIcons(c.target);
        else if (c.type === "childList") for (const n of c.addedNodes) drawIcons(n);
      }
    }).observe(document.body, { subtree: true, childList: true, characterData: true, attributes: true, attributeFilter: ["title"] });
  };
  if (document.body) start();
  else document.addEventListener("DOMContentLoaded", start);
  window.addEventListener("load", restyleAll); // a style sheet that came after app.js
})();
