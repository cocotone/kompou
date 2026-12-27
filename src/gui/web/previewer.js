// kompou-gui Previewer: what a package does to this PC, read from its tables (kompou inspect),
// without installing it.
"use strict";

(() => {
  const P = {
    path: null,
    report: null,
    fromBuild: null,
    scope: "",            // "", "machine" or "user"
    overrides: {},
    selected: new Set(),  // feature ids chosen by the user
    section: "overview",
    dialogs: {},          // state -> result
    dialogState: "install",
    tables: null,
    tableName: null,
    tableFilter: "",
    hideHelpers: true,
    sequenceFilter: "all",
    pending: null,
    loadSeq: 0,
  };

  const SECTIONS = [
    ["overview", "Overview"],
    ["files", "Files & folders"],
    ["registry", "Registry"],
    ["shortcuts", "Shortcuts"],
    ["environment", "Environment variables"],
    ["services", "Services"],
    ["associations", "File types & COM"],
    ["ini", "INI files"],
    ["customActions", "Custom actions"],
    ["sequence", "Sequences"],
    ["conditions", "Conditions & searches"],
    ["upgrade", "Upgrades"],
    ["uninstall", "After uninstall"],
    ["dialogs", "Dialogs"],
    ["tables", "Tables"],
  ];

  // ------------------------------------------------------ install selection
  let featureById = new Map();
  let componentById = new Map();

  function featureOn(id) {
    for (let f = featureById.get(id); f; f = featureById.get(f.parent)) if (!P.selected.has(f.id)) return false;
    return featureById.has(id);
  }
  function componentOn(id) {
    const c = componentById.get(id);
    return !!c && c.conditionResult && c.features.some(featureOn);
  }
  const on = item => !item.component || componentOn(item.component);

  // ------------------------------------------------------------ path trees
  /// Builds a folder tree from items with a Windows path, compressing chains of folders that
  /// contain nothing but one subfolder ("C:\Users\me\AppData\Local\Programs\App").
  function buildTree(items, keyOf, isFolderItem = () => false) {
    const root = { name: "", children: new Map(), items: [], folderItems: [] };
    for (const it of items) {
      const p = keyOf(it).replace(/\\+$/, "");
      const parts = p.split("\\").filter(Boolean);
      const folder = isFolderItem(it);
      let node = root;
      const upto = folder ? parts.length : parts.length - 1;
      for (let i = 0; i < upto; ++i) {
        if (!node.children.has(parts[i].toLowerCase()))
          node.children.set(parts[i].toLowerCase(), { name: parts[i], children: new Map(), items: [], folderItems: [] });
        node = node.children.get(parts[i].toLowerCase());
      }
      (folder ? node.folderItems : node.items).push({ leaf: parts[parts.length - 1] || p, it, on: it.on, size: it.size });
    }
    const compress = node => {
      for (const [k, c] of node.children) compress(c);
      for (const [k, c] of [...node.children]) {
        while (c.children.size === 1 && !c.items.length && !c.folderItems.length) {
          const [only] = c.children.values();
          c.name += "\\" + only.name;
          c.children = only.children;
          c.items = only.items;
          c.folderItems = only.folderItems;
        }
      }
    };
    compress(root);
    return root;
  }

  function countTree(node) {
    let n = node.items.length, size = 0, live = 0;
    for (const x of node.items) {
      size += x.size || 0;
      if (x.on) live++;
    }
    for (const c of node.children.values()) {
      const r = countTree(c);
      n += r.n;
      size += r.size;
      live += r.live;
    }
    node.count = { n, size, live };
    return node.count;
  }

  function renderTree(node, leafHtml, folderHtml, depth = 0) {
    let html = "";
    const kids = [...node.children.values()].sort((a, b) => a.name.localeCompare(b.name));
    for (const c of kids) {
      const off = c.count && c.count.live === 0 && c.count.n > 0;
      html += `<details ${depth < 6 ? "open" : ""}><summary class="${off ? "off" : ""}"><span class="folder-name">${esc(c.name)}</span>` +
        `${folderHtml(c)}</summary><div class="children">${renderTree(c, leafHtml, folderHtml, depth + 1)}</div></details>`;
    }
    for (const x of node.items.sort((a, b) => a.leaf.localeCompare(b.leaf))) html += leafHtml(x);
    return html;
  }

  // --------------------------------------------------------------- loading
  async function load(path, opts = {}) {
    const seq = ++P.loadSeq;
    const samePackage = P.path && P.path.toLowerCase() === path.toLowerCase();
    if (!samePackage) {
      P.scope = "";
      P.overrides = {};
      P.section = P.section || "overview";
    }
    P.path = path;
    if (opts.fromBuild !== undefined) P.fromBuild = opts.fromBuild;
    P.dialogs = {};
    P.tables = null;
    $("#previewer-welcome").hidden = true;
    $("#previewer-busy").hidden = false;
    let report;
    try {
      report = await host.job("inspect", path, { scope: P.scope, properties: P.overrides });
    } catch (e) {
      if (seq !== P.loadSeq) return;
      $("#previewer-busy").hidden = true;
      if (!P.report) $("#previewer-welcome").hidden = false;
      toast(`${basename(path)}: ${e.message}`, 6000);
      return;
    }
    if (seq !== P.loadSeq) return;
    $("#previewer-busy").hidden = true;
    const keepSelection = samePackage && P.report;
    P.report = report;
    featureById = new Map(report.features.map(f => [f.id, f]));
    componentById = new Map(report.components.map(c => [c.id, c]));
    if (!keepSelection) P.selected = new Set(report.features.filter(f => f.selectedByDefault).map(f => f.id));
    else for (const id of [...P.selected]) if (!featureById.has(id)) P.selected.delete(id);
    recent.add("packages", path);
    $("#previewer-layout").hidden = false;
    panes.update();
    render();
    App.updateTitle();
  }

  /// Closes the package, or stops waiting for the one being read: back to the start page.
  function close() {
    if (!P.path) return false;
    ++P.loadSeq;
    Object.assign(P, { path: null, report: null, fromBuild: null, scope: "", overrides: {}, selected: new Set(), dialogs: {}, tables: null });
    $("#previewer-busy").hidden = true;
    $("#previewer-layout").hidden = true;
    $("#previewer-welcome").hidden = false;
    return true;
  }

  function reinspect() {
    if (P.path) load(P.path);
  }

  // ------------------------------------------------------------ rendering
  function render() {
    renderSidebar();
    renderContext();
    renderSection();
  }

  function counts() {
    const r = P.report;
    return {
      files: r.files.length + r.createFolders.length + r.removeFiles.length + r.duplicateFiles.length,
      registry: r.registry.length + r.removeRegistry.length,
      shortcuts: r.shortcuts.length,
      environment: r.environment.length,
      services: r.services.length,
      associations: r.fileAssociations.length + r.comClasses.length + (r.typeLibraries || []).length,
      ini: r.iniFiles.length,
      customActions: r.customActions.filter(c => !(P.hideHelpers && c.helperOf)).length,
      sequence: (r.sequences.InstallExecuteSequence || []).length,
      conditions: r.launchConditions.length + r.searches.length,
      upgrade: r.upgrade.rules.length,
      uninstall: r.uninstall.leftovers.length,
      dialogs: P.dialogs[P.dialogState]?.dialogs?.length ?? "",
      tables: r.tables.length,
    };
  }

  function renderSidebar() {
    const r = P.report, p = r.package;
    const scopeText = r.scope.effective === "machine" ? "per-machine" : "per-user";
    $("#package-card").innerHTML =
      `<button class="subtle close" id="close-package" title="Close package (Ctrl+W)" aria-label="Close package"><span class="icon" aria-hidden="true">&#xE711;</span></button>` +
      `<div class="name">${esc(p.productName || basename(P.path))}</div>` +
      `<div class="meta">${esc(p.productVersion)} · ${esc(p.manufacturer)}</div>` +
      `<div class="meta mono" title="${esc(P.path)}">${esc(basename(P.path))}</div>` +
      `<div class="badges">${badge(p.platform, "accent")}${badge(scopeText, "accent")}` +
      `${r.scope.effective === "machine" ? badge("admin (UAC)", "warn") : r.scope.elevationRequired ? badge("may ask for UAC", "warn", "Summary Word Count bit 3 (elevation not required) is not set") : badge("no admin", "ok")}` +
      `${P.fromBuild ? badge("built here", "ok", P.fromBuild) : ""}</div>`;

    $("#close-package").onclick = () => App.close();

    const c = counts();
    $("#section-nav").innerHTML = SECTIONS.map(([id, label]) => {
      const n = c[id];
      const showCount = id !== "overview";
      return `<button data-section="${id}" class="nav-item ${P.section === id ? "active" : ""}">${esc(label)}` +
        (showCount ? `<span class="count ${n === 0 ? "zero" : ""}">${n}</span>` : "") + `</button>`;
    }).join("");
    for (const b of $$("#section-nav button")) b.onclick = () => go(b.dataset.section);

    // Feature tree with check boxes (the user's selection filters every section).
    const kids = new Map();
    for (const f of r.features) {
      const k = f.parent && featureById.has(f.parent) ? f.parent : "";
      if (!kids.has(k)) kids.set(k, []);
      kids.get(k).push(f);
    }
    const tree = parent =>
      (kids.get(parent) || [])
        .map(f => {
          const badges = (f.required ? badge("required", "", "The user cannot remove it in the dialogs") : "") +
            (f.display === 0 ? badge("hidden", "", "Not shown in the feature tree of the dialogs") : "") +
            (!f.selectedByDefault ? badge("off by default", "warn", `Level ${f.effectiveLevel} > INSTALLLEVEL ${r.installLevel}`) : "");
          return `<li><label><input type="checkbox" data-feature="${esc(f.id)}" ${P.selected.has(f.id) ? "checked" : ""}>` +
            `<span>${esc(f.title || f.id)}</span><span class="fid">${esc(f.id)}</span></label>` +
            (badges ? `<div class="feature-badges">${badges}</div>` : "") +
            (kids.has(f.id) ? `<ul>${tree(f.id)}</ul>` : "") + `</li>`;
        })
        .join("");
    $("#feature-tree").innerHTML = tree("") || `<li class="note">No features.</li>`;
    for (const cb of $$("#feature-tree input")) {
      cb.onchange = () => {
        if (cb.checked) P.selected.add(cb.dataset.feature);
        else P.selected.delete(cb.dataset.feature);
        renderSection();
      };
    }
  }

  function renderContext() {
    const r = P.report;
    const canChoose = r.scope.canChoose;
    const eff = r.scope.effective;
    const overrides = Object.keys(P.overrides).length;
    $("#context-bar").innerHTML =
      `<span class="label">Install for</span>` +
      `<span class="seg" title="${canChoose ? "This package can be installed for all users or for the current user" : "This package always installs " + (r.scope.package === "machine" ? "per-machine" : "per-user")}">` +
      `<button data-scope="machine" class="${eff === "machine" ? "active" : ""}" ${canChoose || r.scope.package === "machine" ? "" : "disabled"}>All users</button>` +
      `<button data-scope="user" class="${eff === "user" ? "active" : ""}" ${canChoose || r.scope.package === "user" ? "" : "disabled"}>Current user</button></span>` +
      `<button class="subtle" id="edit-properties"><span class="icon" aria-hidden="true">&#xE713;</span>Folders & properties…${overrides ? ` (${overrides})` : ""}</button>` +
      `<span class="spacer"></span>` +
      `<span class="note" title="Known folders and properties are read from this PC">Paths as on this PC (${esc(r.properties.LogonUser || "")})</span>` +
      `<span class="divider" role="separator"></span>` +
      (P.fromBuild ? `<button class="subtle" id="back-to-editor"><span class="icon" aria-hidden="true">&#xE72B;</span>Back to Editor</button>` : "") +
      `<button class="subtle" id="reload-package" title="Read the package again"><span class="icon" aria-hidden="true">&#xE72C;</span>Reload</button>` +
      `<button class="subtle" id="reveal-package"><span class="icon" aria-hidden="true">&#xE838;</span>Show in Explorer</button>`;
    for (const b of $$("[data-scope]")) {
      b.onclick = () => {
        if (b.disabled) return;
        P.scope = b.dataset.scope;
        reinspect();
      };
    }
    $("#edit-properties").onclick = editProperties;
    $("#reload-package").onclick = reinspect;
    $("#reveal-package").onclick = () => host.call("reveal", P.path);
    if ($("#back-to-editor")) $("#back-to-editor").onclick = () => App.setMode("editor");
  }

  function go(section) {
    P.section = section;
    for (const b of $$("#section-nav button")) b.classList.toggle("active", b.dataset.section === section);
    renderSection();
    $("#report-body").scrollTop = 0;
  }

  function renderSection() {
    const body = $("#report-body");
    const f = renderers[P.section] || renderers.overview;
    body.innerHTML = f();
    afterRender[P.section]?.(body);
  }

  // ------------------------------------------------- folders & properties
  function editProperties() {
    const r = P.report;
    // Folders whose id is a public property: msiexec INSTALLFOLDER=... (or the dialogs) can move them.
    const folders = r.directories.filter(d => /^[A-Z0-9_.]+$/.test(d.id) && d.id !== "TARGETDIR" && d.origin !== "standard" && d.origin !== "root");
    const folderIds = new Set(folders.map(d => d.id));
    const others = Object.entries(P.overrides).filter(([k]) => !folderIds.has(k));
    showModal(
      "Folders & properties",
      `<p class="note">Change what the installation would get from the command line (<code>msiexec PROPERTY=value</code>)
       or from the dialogs, and see the result in every section.</p>` +
      (folders.length
        ? `<h3>Folders that can be changed</h3><div class="folder-edit">${folders
            .map(d => `<label class="mono" for="fold-${esc(d.id)}">${esc(d.id)}</label>` +
              `<input type="text" id="fold-${esc(d.id)}" data-folder="${esc(d.id)}" value="${esc(P.overrides[d.id] ?? d.path)}">` +
              `<button class="link" data-reset="${esc(d.id)}">default</button>`)
            .join("")}</div>`
        : `<p class="note">No folder of this package is a public property.</p>`) +
      `<h3>Other properties</h3><div class="overrides"><textarea class="plain" id="prop-overrides" placeholder="NAME=value (one per line)">${esc(
        others.map(([k, v]) => `${k}=${v}`).join("\n"))}</textarea></div>` +
      `<div class="dialog-commands"><button id="props-clear">Clear all</button><button class="primary" id="props-apply">Apply</button></div>`
    );
    for (const b of $$("[data-reset]")) {
      b.onclick = () => {
        const d = folders.find(x => x.id === b.dataset.reset);
        delete P.overrides[d.id];
        $(`#fold-${CSS.escape(d.id)}`).value = d.path;
        $(`#fold-${CSS.escape(d.id)}`).dataset.reset = "1";
      };
    }
    $("#props-clear").onclick = () => {
      P.overrides = {};
      closeModal();
      reinspect();
    };
    $("#props-apply").onclick = () => {
      const o = {};
      for (const input of $$("[data-folder]")) {
        const d = folders.find(x => x.id === input.dataset.folder);
        let v = input.value.trim();
        if (v && !v.endsWith("\\")) v += "\\";
        if (v && v.toLowerCase() !== d.path.toLowerCase()) o[d.id] = v;
      }
      for (const line of $("#prop-overrides").value.split("\n")) {
        const m = /^\s*([^=\s]+)\s*=(.*)$/.exec(line);
        if (m) o[m[1]] = m[2];
      }
      P.overrides = o;
      closeModal();
      reinspect();
    };
  }

  // ------------------------------------------------------------ renderers
  const compBadge = id => `<span class="badge" title="component">${esc(id)}</span>`;
  // MsiLockPermissionsEx: the security descriptor (SDDL) set on a file, folder, registry key or service.
  const permBadge = (table, object) => {
    const p = (P.report.permissions || []).find(x => x.table === table && x.object === object);
    return p ? badge("permissions", "accent", `${p.sddl}${p.condition ? " (when " + p.condition + ")" : ""}`) : "";
  };
  // Where the package keeps its files: in the .msi, in cabinet files next to it, or loose.
  const mediaText = m => {
    if (!m) return "";
    if (m.layout === "uncompressed") return "uncompressed: loose files in folders next to the package";
    const cabs = m.cabinets || [];
    if (m.layout === "embedded") return `in the package (${cabs.length} cabinet${cabs.length === 1 ? "" : "s"})`;
    const missing = cabs.filter(c => !c.embedded && !c.present);
    return `${cabs.length} cabinet file${cabs.length === 1 ? "" : "s"} next to the package: ` +
      cabs.map(c => `<span class="mono">${esc(c.name)}</span>`).join(", ") +
      (missing.length ? " " + badge(`${missing.length} missing`, "warn", "The package cannot install without them") : "");
  };
  const offTitle = item => (on(item) ? "" : ` title="Not installed with the current feature selection or condition"`);

  function table(head, rows, empty = "None.") {
    if (!rows.length) return `<p class="note">${empty}</p>`;
    return `<table class="grid"><thead><tr>${head.map(h => `<th>${h}</th>`).join("")}</tr></thead><tbody>${rows.join("")}</tbody></table>`;
  }

  const renderers = {
    overview() {
      const r = P.report;
      const files = r.files.filter(on);
      const size = files.reduce((a, f) => a + (f.size || 0), 0);
      const regs = r.registry.filter(on);
      const cas = r.customActions.filter(c => !c.helperOf);
      const elevated = cas.filter(c => c.elevated);
      const failing = r.launchConditions.filter(l => !l.passesHere);
      const stat = (n, l, section, extra = "") =>
        `<div class="stat" data-go="${section}"><div class="n">${n}</div><div class="l">${esc(l)}${extra}</div></div>`;

      // The top-level folders the package creates (first folder below a known/root folder).
      const tops = new Map();
      const dirById = new Map(r.directories.map(d => [d.id, d]));
      for (const d of r.directories) {
        if (d.origin !== "table") continue;
        const parent = dirById.get(d.parent);
        if (parent && parent.origin === "table") continue;
        tops.set(d.path, { path: d.path, files: 0, size: 0, shortcuts: 0 });
      }
      const shortcutsOn = r.shortcuts.filter(on);
      for (const [p, t] of tops) {
        const lp = p.toLowerCase();
        for (const f of files)
          if (f.path.toLowerCase().startsWith(lp)) {
            t.files++;
            t.size += f.size || 0;
          }
        for (const s of shortcutsOn) if (s.path.toLowerCase().startsWith(lp)) t.shortcuts++;
      }
      // Folders that receive nothing with the current selection are not worth listing.
      for (const [p, t] of [...tops]) if (!t.files && !t.shortcuts) tops.delete(p);

      let html = "";
      if (failing.length)
        html += `<div class="callout err"><b>The installation would stop on this PC:</b><ul class="plain">${failing
          .map(l => `<li>${esc(l.message)} <span class="note mono">(${esc(l.condition)})</span>${l.dependsOnSearch ? " " + badge("depends on a search", "warn") : ""}</li>`)
          .join("")}</ul></div>`;
      html += `<div class="stat-grid">` +
        stat(files.length, "files", "files", ` · ${formatSize(size)}`) +
        stat(regs.length, "registry entries", "registry") +
        stat(shortcutsOn.length, "shortcuts", "shortcuts") +
        stat(r.environment.filter(on).length, "environment variables", "environment") +
        stat(r.services.filter(s => s.installed && on(s)).length, "services", "services") +
        stat(r.fileAssociations.filter(on).length, "file types", "associations") +
        stat(cas.length, "custom actions", "customActions", elevated.length ? ` · ${elevated.length} as SYSTEM` : "") +
        stat(r.uninstall.leftovers.length, "things left after uninstall", "uninstall") +
        `</div>`;

      html += `<div class="cards">`;
      html += `<div class="card"><h3>Installs to</h3>${
        tops.size
          ? `<ul class="plain">${[...tops.values()]
              .map(t => `<li class="mono" style="font-size:12px;word-break:break-all">${esc(t.path)}<br><span class="note">` +
                [t.files ? `${t.files} file(s), ${formatSize(t.size)}` : "", t.shortcuts ? `${t.shortcuts} shortcut(s)` : ""].filter(Boolean).join(" · ") +
                `</span></li>`)
              .join("")}</ul>`
          : `<p class="note">No folders of its own.</p>`
      }</div>`;
      html += `<div class="card"><h3>Programs and Features</h3><dl class="kv">` +
        `<dt>Name</dt><dd>${esc(r.arp.displayName)}</dd><dt>Version</dt><dd>${esc(r.arp.displayVersion)}</dd>` +
        `<dt>Publisher</dt><dd>${esc(r.arp.publisher)}</dd>` +
        `<dt>Listed</dt><dd>${r.arp.visible ? "yes" : "no (ARPSYSTEMCOMPONENT)"}</dd>` +
        `<dt>Buttons</dt><dd>${[r.arp.canModify ? "Modify" : "", r.arp.canRepair ? "Repair" : "", r.arp.canRemove ? "Uninstall" : ""].filter(Boolean).join(", ") || "none"}</dd>` +
        `<dt>Key</dt><dd class="mono" style="font-size:11px">${esc(r.arp.registryKey)}</dd></dl></div>`;
      const scope = r.scope;
      html += `<div class="card"><h3>Installation</h3><dl class="kv">` +
        `<dt>For</dt><dd>${scope.effective === "machine" ? "all users (per-machine)" : "the current user (per-user)"}` +
        `${scope.package === "dual" ? " · " + badge("can be either", "accent") : ""}</dd>` +
        `<dt>Admin rights</dt><dd>${scope.effective === "machine" ? "yes (UAC prompt)" : scope.elevationRequired ? "no, but Windows may still show a UAC prompt (the package does not declare that it needs no elevation)" : "no"}</dd>` +
        `<dt>Platform</dt><dd>${esc(r.package.platform)}</dd>` +
        `<dt>Files</dt><dd>${mediaText(r.package.media)}</dd>` +
        `<dt>ProductCode</dt><dd class="mono">${esc(r.package.productCode)}</dd>` +
        `<dt>UpgradeCode</dt><dd class="mono">${esc(r.package.upgradeCode)}</dd>` +
        `<dt>Language</dt><dd>${esc(r.package.productLanguage)} (code page ${esc(r.package.codepage)})</dd></dl></div>`;
      html += `<div class="card"><h3>Upgrades</h3><ul class="plain">` +
        `<li>${r.upgrade.removesOlderVersions ? "Removes older versions (major upgrade)" : "Does not remove other versions"}</li>` +
        `<li>${r.upgrade.blocksDowngrade ? "Stops when a newer version is installed" : "Does not block downgrades"}</li>` +
        (r.upgrade.removeTiming ? `<li>Old version removed ${esc(r.upgrade.removeTiming)}</li>` : "") + `</ul></div>`;
      if (cas.length)
        html += `<div class="card"><h3>Custom actions</h3><ul class="plain">${cas
          .slice(0, 8)
          .map(c => `<li><span class="mono">${esc(c.id)}</span> ${badge(c.execution, c.execution === "immediate" ? "" : "accent")}${c.elevated ? " " + badge("SYSTEM", "warn") : ""}<br><span class="note">${esc(c.kind)}</span></li>`)
          .join("")}</ul>${cas.length > 8 ? `<button class="link" data-go="customActions">all ${cas.length}…</button>` : ""}</div>`;
      html += `</div>`;
      return html;
    },

    files() {
      const r = P.report;
      const items = [];
      for (const f of r.files) items.push({ kind: "file", path: f.path, size: f.size, it: f });
      for (const s of r.shortcuts) items.push({ kind: "shortcut", path: s.path, it: s });
      for (const i of r.iniFiles) items.push({ kind: "ini", path: i.path, it: i });
      for (const d of r.duplicateFiles) items.push({ kind: "duplicate", path: d.path, it: d });
      for (const m of r.moveFiles || []) {
        const name = m.destination.endsWith("\\") ? m.source.split("\\").pop() : "";
        items.push({ kind: "move", path: m.destination + name, it: m });
      }
      for (const x of r.removeFiles) if (!x.folder) items.push({ kind: "remove", path: x.path, it: x });
      const folderItems = [];
      for (const c of r.createFolders) folderItems.push({ kind: "createFolder", path: c.path, it: c });
      for (const x of r.removeFiles) if (x.folder) folderItems.push({ kind: "removeFolder", path: x.path, it: x });
      const fontFiles = new Set(r.fonts.map(f => f.file));

      const all = items.concat(folderItems).map(x => Object.assign(x, { on: on(x.it) }));
      const tree = buildTree(all, x => x.path, x => x.kind === "createFolder" || x.kind === "removeFolder");
      countTree(tree);

      const leaf = x => {
        const i = x.it, it = i.it;
        let info = "", badges = "";
        if (i.kind === "file") {
          info = `${formatSize(it.size)}${it.version ? " · v" + esc(it.version) : ""}`;
          if (fontFiles.has(it.id)) badges += badge("font", "accent");
          badges += permBadge("File", it.id);
          if (it.companionOf) badges += badge("companion of " + it.companionOf);
        } else if (i.kind === "shortcut") {
          badges += badge("shortcut", "accent");
          info = `→ ${esc(it.target)}${it.arguments ? " " + esc(it.arguments) : ""}`;
        } else if (i.kind === "ini") {
          badges += badge("INI entry", "accent");
          info = `[${esc(it.section)}] ${esc(it.key)}=${esc(it.value)}`;
        } else if (i.kind === "duplicate") {
          badges += badge("copy", "accent");
          info = `of ${esc(it.source)}`;
        } else if (i.kind === "move") {
          badges += badge(it.move ? "moved here" : "copied here", "accent", "MoveFile table: a file already on the machine; not undone on uninstall");
          info = `from ${esc(it.sourceKnown ? it.source : it.sourceFolder + " (not set on this PC)")}`;
        } else if (i.kind === "remove") {
          badges += badge(`deleted on ${it.when === "both" ? "install & uninstall" : it.when}`, "warn");
        }
        return `<div class="leaf ${i.on ? "" : "off"}"${offTitle(it)}><span>${esc(x.leaf)}</span>${badges}<span class="info">${info}</span>` +
          `<span class="grow"></span>${it.component ? compBadge(it.component) : ""}</div>`;
      };
      const folder = n => {
        let b = "";
        for (const x of n.folderItems) {
          const it = x.it.it;
          if (x.it.kind === "createFolder") b += badge("created even if empty", "accent", "CreateFolder table") + permBadge("CreateFolder", it.directory);
          else b += badge(`removed on ${it.when === "both" ? "install & uninstall" : it.when} if empty`, "warn", "RemoveFile table");
        }
        return `${b}<span class="info">${n.count.n ? `${n.count.live}/${n.count.n} item(s) · ${formatSize(n.count.size)}` : ""}</span>`;
      };
      return `<h2>Files & folders</h2><p class="note">Every path as it would be on this PC. Grey entries are not installed with the current feature selection.</p>` +
        (all.length ? `<div class="tree">${renderTree(tree, leaf, folder)}</div>` : `<p class="note">The package installs no files.</p>`);
    },

    registry() {
      const r = P.report;
      const items = r.registry.map(x => ({ kind: "value", it: x, on: on(x), key: x.actualKey }));
      for (const x of r.removeRegistry) items.push({ kind: "remove", it: x, on: on(x), key: x.actualKey });
      if (!items.length) return `<h2>Registry</h2><p class="note">The package writes no registry values (the Programs and Features entry is written by Windows Installer: <span class="mono">${esc(r.arp.registryKey)}</span>).</p>`;
      // Group values by key and render a key tree.
      const keyItems = items.map(x => Object.assign(x, { path: x.key + "\\\u0000" }));
      const tree = buildTree(keyItems, x => x.path);
      countTree(tree);
      const typeLabel = { REG_SZ: "string", REG_EXPAND_SZ: "expandable string", REG_DWORD: "DWORD", REG_BINARY: "binary", REG_MULTI_SZ: "multi-string", key: "key" };
      const actionLabel = {
        createKey: badge("key created", "accent"),
        deleteKeyOnUninstall: badge("whole key deleted on uninstall", "warn"),
        createKeyDeleteOnUninstall: badge("key created, deleted with its subkeys on uninstall", "accent"),
      };
      const leaf = x => {
        const i = x.it, v = i.it;
        if (i.kind === "remove")
          return `<div class="leaf ${i.on ? "" : "off"}">${badge(v.wholeKey ? "key deleted on install" : "value deleted on install", "warn")}` +
            `<span>${esc(v.name || "")}</span><span class="grow"></span>${compBadge(v.component)}</div>`;
        if (v.type === "key")
          return `<div class="leaf ${i.on ? "" : "off"}"${offTitle(v)}>${actionLabel[v.action] || badge("key")}${permBadge("Registry", v.id)}<span class="grow"></span>${compBadge(v.component)}</div>`;
        const data = v.type === "REG_MULTI_SZ" ? (v.list || []).map(esc).join(" ␀ ") + (v.listMode !== "replace" ? ` <span class="note">(${v.listMode} to the existing value)</span>` : "") : esc(v.value);
        return `<div class="leaf ${i.on ? "" : "off"}"${offTitle(v)}><span>${esc(v.name || "(Default)")}</span>` +
          `<span class="info">${typeLabel[v.type] || v.type}</span><span>${data}</span>` +
          `${v.keyPath ? badge("key path", "", "The component's key path") : ""}${permBadge("Registry", v.id)}<span class="grow"></span>` +
          `${v.rootNote ? badge(v.root === "HKLM" || v.root === "HKCU" ? "HKMU→" + v.root : "HKCR", "", v.rootNote) : ""}` +
          `${badge(v.view)}${compBadge(v.component)}</div>`;
      };
      const folder = n => `<span class="info">${n.count.n ? `${n.count.live}/${n.count.n}` : ""}</span>`;
      return `<h2>Registry</h2><p class="note">Keys as they are written on this PC (32-bit components on 64-bit Windows go to WOW6432Node).
        Values are removed again on uninstall unless their component is permanent.</p><div class="tree">${renderTree(tree, leaf, folder)}</div>` +
        `<p class="note">Windows Installer also writes the Programs and Features entry: <span class="mono">${esc(r.arp.registryKey)}</span></p>`;
    },

    shortcuts() {
      const rows = P.report.shortcuts.map(s =>
        `<tr class="${on(s) ? "" : "off"}"><td class="mono">${esc(s.path)}</td><td class="mono">${esc(s.target)} ${esc(s.arguments)}` +
        `${s.advertised ? " " + badge("advertised", "accent", "Starts through Windows Installer, which repairs missing files first") : ""}</td>` +
        `<td class="mono">${esc(s.workingDirectory)}</td><td>${esc(s.description)}</td><td>${compBadge(s.component)}</td></tr>`);
      return `<h2>Shortcuts</h2>` + table(["Shortcut", "Target", "Start in", "Description", "Component"], rows, "The package creates no shortcuts.");
    },

    environment() {
      const opLabel = { set: "set", setIfAbsent: "set if not defined", remove: "removed on install" };
      const partLabel = { all: "replaces the value", first: "prepended", last: "appended" };
      const rows = P.report.environment.map(e =>
        `<tr class="${on(e) ? "" : "off"}"><td class="mono">${esc(e.name)}</td><td>${e.scope === "system" ? badge("system", "warn") : badge("user")}</td>` +
        `<td>${opLabel[e.operation] || e.operation}</td><td class="mono">${esc(e.value)}</td><td>${partLabel[e.part]}</td>` +
        `<td>${e.removeOnUninstall ? "removed" : badge("stays", "warn")}</td><td>${compBadge(e.component)}</td></tr>`);
      return `<h2>Environment variables</h2>` +
        table(["Name", "Scope", "Change", "Value", "How", "On uninstall", "Component"], rows, "The package changes no environment variables.");
    },

    services() {
      const r = P.report;
      if (!r.services.length) return `<h2>Services</h2><p class="note">The package installs or controls no services.</p>`;
      return `<h2>Services</h2><div class="cards">${r.services
        .map(s => `<div class="card" ${on(s) ? "" : 'style="opacity:.55"'}><h3>${esc(s.displayName || s.name)}</h3><dl class="kv">` +
          `<dt>Name</dt><dd class="mono">${esc(s.name)}</dd>` +
          (s.installed
            ? `<dt>Program</dt><dd class="mono">${esc(s.executable)} ${esc(s.arguments || "")}</dd>` +
              `<dt>Start</dt><dd>${esc(s.startType)}</dd><dt>Account</dt><dd>${esc(s.account)}</dd>` +
              (s.dependencies ? `<dt>Depends on</dt><dd>${esc(s.dependencies)}</dd>` : "") +
              (s.description ? `<dt>Description</dt><dd>${esc(s.description)}</dd>` : "")
            : `<dt>Installed</dt><dd>no (an existing service is controlled)</dd>`) +
          `<dt>On install</dt><dd>${s.onInstall.join(", ") || "–"}</dd><dt>On uninstall</dt><dd>${s.onUninstall.join(", ") || "–"}</dd>` +
          ((P.report.permissions || []).filter(p => p.table === "ServiceInstall" && p.target === s.name)
            .map(p => `<dt>Permissions</dt><dd class="mono">${esc(p.sddl)}</dd>`).join("")) +
          `<dt>Component</dt><dd>${compBadge(s.component)}</dd></dl></div>`)
        .join("")}</div>`;
    },

    associations() {
      const r = P.report;
      const rows = r.fileAssociations.map(a =>
        `<tr class="${on(a) ? "" : "off"}"><td class="mono">${esc(a.extension)}</td><td class="mono">${esc(a.progId)}</td><td>${esc(a.description)}</td>` +
        `<td>${esc(a.contentType)}</td><td>${a.verbs.map(v => `<div><b>${esc(v.verb)}</b>${v.label ? " (" + esc(v.label) + ")" : ""}: <span class="mono">${esc(v.command)}</span></div>`).join("")}</td>` +
        `<td>${compBadge(a.component)}</td></tr>`);
      const com = r.comClasses.map(c =>
        `<tr class="${on(c) ? "" : "off"}"><td class="mono">${esc(c.clsid)}</td><td>${esc(c.context)}</td><td class="mono">${esc(c.server)}</td>` +
        `<td class="mono">${esc(c.progId)}</td><td>${esc(c.description)}</td><td>${compBadge(c.component)}</td></tr>`);
      const tlb = (r.typeLibraries || []).map(t =>
        `<tr class="${on(t) ? "" : "off"}"><td class="mono">${esc(t.libId)}</td><td>${esc(t.version)}</td><td class="mono">${esc(t.file)}</td>` +
        `<td>${esc(t.description)}</td><td>${compBadge(t.component)}</td></tr>`);
      return `<h2>File types</h2>` + table(["Extension", "ProgId", "Description", "MIME", "Verbs", "Component"], rows, "The package registers no file types.") +
        `<h2>COM classes</h2>` + table(["CLSID", "Server type", "Server", "ProgId", "Description", "Component"], com, "The package registers no COM classes.") +
        `<h2>Type libraries</h2>` + table(["LIBID", "Version", "File", "Description", "Component"], tlb, "The package registers no type libraries.");
    },

    ini() {
      const label = { addLine: "set", createLine: "set if missing", addTag: "add to list" };
      const rows = P.report.iniFiles.map(i =>
        `<tr class="${on(i) ? "" : "off"}"><td class="mono">${esc(i.path)}</td><td class="mono">[${esc(i.section)}]</td><td class="mono">${esc(i.key)}</td>` +
        `<td class="mono">${esc(i.value)}</td><td>${label[i.action]}</td><td>${compBadge(i.component)}</td></tr>`);
      return `<h2>INI files</h2>` + table(["File", "Section", "Key", "Value", "Change", "Component"], rows, "The package writes no INI files.");
    },

    customActions() {
      const r = P.report;
      const list = r.customActions.filter(c => !(P.hideHelpers && c.helperOf));
      const helpers = r.customActions.filter(c => c.helperOf).length;
      let html = `<h2>Custom actions</h2><p class="note">Code the package runs besides the standard actions. Deferred actions run inside the
        installation script; with “SYSTEM” they run as LocalSystem in a per-machine installation.</p>`;
      if (helpers)
        html += `<p><label><input type="checkbox" id="hide-helpers" ${P.hideHelpers ? "checked" : ""}> Hide the ${helpers} Kompou helper action(s)</label></p>`;
      if (!list.length) return html + `<p class="note">None.</p>`;
      html += list
        .map(c => {
          const sched = c.scheduled.length
            ? `<table class="grid" style="margin-top:6px"><thead><tr><th>Where</th><th>#</th><th>Condition</th><th>Install</th><th>Uninstall</th></tr></thead><tbody>${c.scheduled
                .map(s => `<tr><td>${esc(s.table)}</td><td>${s.sequence || ""}</td><td class="mono">${esc(s.condition)}</td><td>${yesNo(s.onInstall)}</td><td>${yesNo(s.onUninstall)}</td></tr>`)
                .join("")}</tbody></table>`
            : `<p class="note">Not scheduled in a sequence or by a dialog.</p>`;
          return `<div class="card" style="margin-bottom:10px"><h3 class="mono" style="margin-bottom:4px">${esc(c.id)}</h3>` +
            `<div>${badge(c.execution, c.execution === "immediate" ? "" : "accent")} ${c.elevated ? badge("SYSTEM", "warn", "msidbCustomActionTypeNoImpersonate") : ""} ` +
            `${c.ignoreExitCode ? badge("ignores failures") : ""} ${c.async ? badge("asynchronous") : ""} ${badge("type " + c.type)}</div>` +
            `<p style="margin:6px 0">${esc(c.kind)}</p>` +
            (c.detail ? `<p class="mono" style="margin:6px 0;font-size:12px">${esc(c.detail)}</p>` : "") +
            (!c.kompou && c.source ? `<p class="note mono" style="font-size:12px">Source: ${esc(c.source)} · Target: ${esc(c.target)}</p>` : "") +
            (c.actionData
              ? `<p class="note" style="margin:6px 0">Data passed to the script: <span class="mono">${esc(c.actionData)}</span> → <span class="mono">${esc(c.actionDataResolved)}</span></p>`
              : "") +
            sched +
            (c.script ? `<details style="margin-top:8px"><summary>Script</summary><pre class="script">${esc(c.script)}</pre></details>` : "") +
            `</div>`;
        })
        .join("");
      return html;
    },

    sequence() {
      const r = P.report;
      let html = `<h2>Sequences</h2><div class="filter"><span class="label note">Show</span><select id="seq-filter">` +
        [["all", "every action"], ["install", "what runs on a first installation"], ["uninstall", "what runs on uninstall"]]
          .map(([v, l]) => `<option value="${v}" ${P.sequenceFilter === v ? "selected" : ""}>${l}</option>`)
          .join("") + `</select></div>`;
      for (const [name, rows] of Object.entries(r.sequences)) {
        const shown = rows.filter(a => P.sequenceFilter === "all" || (P.sequenceFilter === "install" ? a.onInstall : a.onUninstall));
        html += `<h3>${esc(name)}</h3>` + table(
          ["#", "Action", "Kind", "What it does", "Condition", "Install", "Uninstall"],
          shown.map(a => `<tr><td>${a.special ? esc(a.special) : a.sequence}</td><td class="mono">${esc(a.action)}</td>` +
            `<td>${a.kind === "custom" ? badge("custom", "accent") : a.kind === "dialog" ? badge("dialog") : ""}</td>` +
            `<td>${esc(a.description)}</td><td class="mono">${esc(a.condition)}</td><td>${yesNo(a.onInstall)}</td><td>${yesNo(a.onUninstall)}</td></tr>`));
      }
      return html + `<p class="note">Conditions are evaluated with this PC's properties; feature and component states assume a full
        installation (install) or a full removal (uninstall), and properties set by searches are unknown.</p>`;
    },

    conditions() {
      const r = P.report;
      return `<h2>Launch conditions</h2>` +
        table(["Condition", "Message when false", "On this PC"], r.launchConditions.map(l =>
          `<tr><td class="mono">${esc(l.condition)}</td><td>${esc(l.message)}</td><td>${l.passesHere ? badge("passes", "ok") : badge("stops", "err")}` +
          `${l.dependsOnSearch ? " " + badge("depends on a search", "warn") : ""}</td></tr>`), "No launch conditions.") +
        `<h2>Searches (AppSearch)</h2><p class="note">What the package looks for on the system before installing; the result is stored in the property.</p>` +
        table(["Property", "Kind", "Looks for"], r.searches.map(s =>
          `<tr><td class="mono">${esc(s.property)}</td><td>${esc(s.kind)}</td><td class="mono">${esc(s.detail)}</td></tr>`), "No searches.");
    },

    upgrade() {
      const u = P.report.upgrade;
      return `<h2>Upgrades</h2><div class="callout">${u.removesOlderVersions ? "Installing this package removes the older versions listed below." : "This package does not remove other products."}` +
        `${u.blocksDowngrade ? " It refuses to install over a newer version." : ""}` +
        `${u.removeTiming ? `<br>RemoveExistingProducts (#${u.removeExistingProducts}) runs ${esc(u.removeTiming)}.` : ""}</div>` +
        table(["UpgradeCode", "Versions", "Effect", "Property", "Options"], u.rules.map(x =>
          `<tr><td class="mono">${esc(x.upgradeCode)}${x.sameUpgradeCode ? " " + badge("this product") : ""}</td><td>${esc(x.range)}</td><td>${esc(x.meaning)}</td>` +
          `<td class="mono">${esc(x.actionProperty)}</td><td>${[x.migrateFeatures ? "keeps feature selection" : "", x.ignoreRemoveFailure ? "ignores removal failure" : ""].filter(Boolean).join(", ")}</td></tr>`),
          "No Upgrade table rows: installing a new version next to an old one leaves both installed.");
    },

    uninstall() {
      const r = P.report;
      const u = r.uninstall;
      return `<h2>After uninstall</h2><ul class="plain">${u.notes.map(n => `<li>${esc(n)}</li>`).join("")}</ul>` +
        `<h3>What stays on the PC</h3>` +
        (u.leftovers.length
          ? table(["Kind", "What", "Component"], u.leftovers.map(l => `<tr><td>${esc(l.kind)}</td><td>${esc(l.text)}</td><td>${l.component ? compBadge(l.component) : ""}</td></tr>`))
          : `<p class="note">Nothing found: everything the package installs is removed with it.</p>`) +
        `<h3>Windows Installer bookkeeping</h3><ul class="plain">${r.arp.bookkeeping.map(b => `<li>${esc(b)}</li>`).join("")}</ul>`;
    },

    dialogs() {
      const states = ["install", "change", "repair", "remove", "resume"];
      let html = `<h2>Dialogs</h2><div class="filter"><span class="seg" role="group" aria-label="State">${states
        .map(s => `<button data-state="${s}" class="${P.dialogState === s ? "active" : ""}">${s[0].toUpperCase() + s.slice(1)}</button>`)
        .join("")}</span><span class="note">An approximation of the real dialogs (fonts and wrapping are estimated).</span></div>`;
      const d = P.dialogs[P.dialogState];
      if (!d) return html + `<div class="note"><span class="spinner small" role="progressbar"></span> Rendering…</div>`;
      if (!d.dialogs.length) return html + `<p class="note">${esc(d.message || "No dialogs.")}</p>`;
      return html + `<div class="dialog-grid">${d.dialogs
        .map((x, i) => `<div class="dialog-card" data-dialog="${i}"><img alt="${esc(x.name)}" src="data:image/svg+xml;charset=utf-8,${encodeURIComponent(x.svg)}"><div class="cap">${esc(x.name)}</div></div>`)
        .join("")}</div>`;
    },

    tables() {
      if (!P.tables) return `<h2>Tables</h2><div class="note"><span class="spinner small" role="progressbar"></span> Reading the tables…</div>`;
      const names = Object.keys(P.tables.tables);
      if (!P.tableName || !P.tables.tables[P.tableName]) P.tableName = names[0];
      const covered = new Map(P.report.tables.map(t => [t.name, t.covered]));
      const t = P.tables.tables[P.tableName];
      const filter = P.tableFilter.toLowerCase();
      const cell = v => (v === null ? `<span class="no">null</span>` : typeof v === "object" ? `<span class="note">stream, ${v.bytes} bytes</span>` : esc(v));
      const rows = t.rows.filter(row => !filter || JSON.stringify(row).toLowerCase().includes(filter));
      return `<h2>Tables</h2><div class="table-browser"><div class="table-list">${names
        .map(n => `<button data-table="${esc(n)}" class="nav-item ${n === P.tableName ? "active" : ""}">${esc(n)}${covered.get(n) === false ? " " + badge("raw", "warn", "Not shown in the other sections") : ""}<span class="count">${P.tables.tables[n].rows.length}</span></button>`)
        .join("")}</div><div><div class="filter"><input type="text" id="table-filter" placeholder="Filter rows" value="${esc(P.tableFilter)}"><span class="note">${rows.length} of ${t.rows.length} row(s)</span></div>` +
        `<div class="table-view"><table class="grid"><thead><tr>${t.columns.map(c => `<th title="${esc(c.type)}">${esc(c.name)}${c.key ? ` <span class="icon key" title="primary key">&#xE8D7;</span>` : ""}</th>`).join("")}</tr></thead><tbody>` +
        rows.slice(0, 2000).map(row => `<tr>${t.columns.map(c => `<td class="mono">${cell(row[c.name])}</td>`).join("")}</tr>`).join("") +
        `</tbody></table>${rows.length > 2000 ? `<p class="note">Showing the first 2000 rows.</p>` : ""}</div></div></div>`;
    },
  };

  const afterRender = {
    overview(body) {
      for (const s of $$("[data-go]", body)) s.onclick = () => go(s.dataset.go);
    },
    customActions(body) {
      const cb = $("#hide-helpers", body);
      if (cb)
        cb.onchange = () => {
          P.hideHelpers = cb.checked;
          renderSidebar();
          renderSection();
        };
    },
    sequence(body) {
      $("#seq-filter", body).onchange = e => {
        P.sequenceFilter = e.target.value;
        renderSection();
      };
    },
    dialogs(body) {
      for (const b of $$("[data-state]", body))
        b.onclick = () => {
          P.dialogState = b.dataset.state;
          renderSection();
        };
      const d = P.dialogs[P.dialogState];
      if (!d) {
        const path = P.path, state = P.dialogState;
        host.job("dialogs", path, state, { properties: P.overrides })
          .then(res => {
            if (P.path !== path) return;
            P.dialogs[state] = res;
          })
          .catch(e => (P.dialogs[state] = { dialogs: [], message: e.message }))
          .finally(() => {
            if (P.path !== path || !P.report) return; // closed, or another package opened, meanwhile
            renderSidebar();
            if (P.section === "dialogs" && P.dialogState === state) renderSection();
          });
        return;
      }
      for (const c of $$("[data-dialog]", body))
        c.onclick = () => {
          const x = d.dialogs[+c.dataset.dialog];
          showModal(x.name, `<img alt="${esc(x.name)}" src="data:image/svg+xml;charset=utf-8,${encodeURIComponent(x.svg)}" style="width:${Math.min(900, window.innerWidth * 0.85)}px">`);
        };
    },
    tables(body) {
      if (!P.tables) {
        const path = P.path;
        host.job("tables", path)
          .then(res => {
            if (P.path === path) P.tables = res;
          })
          .catch(e => toast(e.message))
          .finally(() => P.path === path && P.report && P.section === "tables" && renderSection());
        return;
      }
      for (const b of $$("[data-table]", body))
        b.onclick = () => {
          P.tableName = b.dataset.table;
          renderSection();
        };
      const f = $("#table-filter", body);
      f.oninput = () => {
        P.tableFilter = f.value;
        const pos = f.selectionStart;
        renderSection();
        const g = $("#table-filter");
        g.focus();
        g.setSelectionRange(pos, pos);
      };
    },
  };

  // --------------------------------------------------------------- the view
  App.views.previewer = {
    init() {
      recent.render("packages", $("#recent-packages"), p => App.openPath(p));
    },
    shown() {
      if (P.pending) {
        const { path, opts } = P.pending;
        P.pending = null;
        load(path, opts);
      } else if (!P.report) {
        recent.render("packages", $("#recent-packages"), p => App.openPath(p));
      }
    },
    /// Opens a package. With opts.background (a build finished while the Editor is shown) it is
    /// read when the Previewer is shown next.
    open(path, opts = {}) {
      if (opts.background) {
        P.pending = { path, opts };
        return;
      }
      load(path, opts);
    },
    close,
    title() {
      if (!P.report) return "";
      const p = P.report.package;
      return `${p.productName} ${p.productVersion}  —  ${P.path}`;
    },
    lastDir() {
      return P.path ? dirname(P.path) : "";
    },
  };
})();
