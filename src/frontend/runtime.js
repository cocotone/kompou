// kompou runtime: the implementation behind `import ... from "kompou"`.
// Embedded into kompou.exe and evaluated by QuickJS before the user's bundle.
// Types live in types/msi.d.ts; keep both in sync.
"use strict";
(function () {
  const products = [];

  function fail(message) {
    throw new Error(message);
  }

  function isPlainObject(v) {
    return v !== null && typeof v === "object" && !Array.isArray(v);
  }

  // ---- table(name).add(row): escape hatch to append rows to any table -------
  function tableHandle(def, name, options) {
    if (typeof name !== "string" || name.length === 0)
      fail('table(name) expects a table name, e.g. p.table("Property")');
    def.tables = def.tables || {};
    let t = def.tables[name];
    if (t === undefined) {
      t = { rows: [] };
      def.tables[name] = t;
    } else if (Array.isArray(t)) {
      t = { rows: t };
      def.tables[name] = t;
    }
    t.rows = t.rows || [];
    if (options && options.columns) {
      if (t.columns && JSON.stringify(t.columns) !== JSON.stringify(options.columns))
        fail(`table("${name}") was declared twice with different columns`);
      t.columns = options.columns;
    }
    const handle = {
      add(row) {
        if (!isPlainObject(row)) fail(`table("${name}").add() expects an object of column: value`);
        t.rows.push(row);
        return handle;
      },
      addMany(rows) {
        for (const r of rows) handle.add(r);
        return handle;
      },
    };
    return handle;
  }

  const ProductPrototype = {
    table(name, options) {
      return tableHandle(this.definition, name, options);
    },
    toJSON() {
      return this.definition;
    },
  };

  function defineProduct(definition) {
    if (!isPlainObject(definition))
      fail("defineProduct() expects an object: defineProduct({ product: { name, manufacturer, version, upgradeCode }, ... })");
    const p = Object.create(ProductPrototype);
    Object.defineProperty(p, "definition", { value: definition, enumerable: false });
    products.push(p);
    return p;
  }

  // ---- helpers ---------------------------------------------------------------
  function fnv1a(s) {
    let h = 0x811c9dc5;
    for (let i = 0; i < s.length; i++) {
      h ^= s.charCodeAt(i);
      h = Math.imul(h, 0x01000193) >>> 0;
    }
    return h.toString(16).padStart(8, "0");
  }

  function toId(s) {
    let id = s.replace(/[^A-Za-z0-9_.]/g, "_");
    if (!/^[A-Za-z_]/.test(id)) id = "_" + id;
    if (id.length > 72) id = id.slice(0, 63) + "_" + fnv1a(s);
    return id;
  }

  // The folder where the Editor of kompou-gui writes packages (`outputs` in src/gui/web/app.js). importDirectory leaves it
  // out: the package would have the packages of the builds before in it, and grow with every build.
  const inOutputFolder = (path) => /(^|[\\/])kompou-out[\\/]/i.test(path);

  /**
   * One component per file for everything below `source` (relative to installer.ts).
   * Sub-folders become directories under `directory`.
   */
  function importDirectory(source, options) {
    if (typeof source !== "string") fail("importDirectory(source, { directory, feature }) expects a folder path");
    const o = options || {};
    if (!o.directory) fail("importDirectory(): `directory` (the target directory id) is required");
    if (!o.feature) fail("importDirectory(): `feature` is required");
    const prefix = o.prefix || toId(source.replace(/[\\/]+$/, "").split(/[\\/]/).pop() || "files");
    const exclude = globs(o.exclude, "exclude");
    const include = o.include === undefined ? null : globs(o.include, "include");
    const listing = __kompou_host_listFiles(source);
    const directories = {};
    const components = {};
    const dirIds = { "": o.directory };
    const excludedDirs = new Set();
    const inExcludedDir = (rel) => {
      for (let i = rel.indexOf("/"); i >= 0; i = rel.indexOf("/", i + 1)) if (excludedDirs.has(rel.slice(0, i))) return true;
      return false;
    };
    for (const rel of listing.directories) {
      // An excluded folder takes everything below it along.
      if (inExcludedDir(rel) || exclude.some((g) => g(rel))) {
        excludedDirs.add(rel);
        continue;
      }
      if (inOutputFolder(rel + "/")) continue;
      const parts = rel.split("/");
      const name = parts.pop();
      const parentRel = parts.join("/");
      const id = toId(prefix + "_dir_" + rel);
      dirIds[rel] = id;
      directories[id] = { parent: dirIds[parentRel], name };
    }
    let leftOut = 0;
    // Symbolic links (only listed for the macOS targets) are packaged as links, one to a folder too.
    for (const rel of listing.files.concat(listing.links)) {
      if (inExcludedDir(rel) || exclude.some((g) => g(rel))) continue;
      if (include && !include.some((g) => g(rel))) continue;
      if (inOutputFolder(rel)) {
        leftOut++;
        continue;
      }
      const parts = rel.split("/");
      parts.pop();
      const dirRel = parts.join("/");
      const id = toId(prefix + "_" + rel);
      const file = Object.assign({}, o.file || {}, { source: source.replace(/[\\/]+$/, "") + "/" + rel });
      const comp = Object.assign({}, o.component || {}, {
        directory: dirIds[dirRel],
        feature: o.feature,
        files: [file],
      });
      if (o.win64 !== undefined) comp.win64 = o.win64;
      components[id] = comp;
    }
    if (leftOut)
      __kompou_host_warn(
        "KOMPOU0207",
        `importDirectory("${source}")`,
        `${leftOut} file(s) in the folder kompou-out, where kompou-gui writes packages, are not imported`,
        'Add "kompou-out" to `exclude` to leave the folder out without this warning. Files to install need a folder of another name.'
      );
    else if (inOutputFolder(source + "/"))
      __kompou_host_warn(
        "KOMPOU0207",
        `importDirectory("${source}")`,
        "the folder is in kompou-out, where kompou-gui writes packages: the package can get the packages of earlier builds in it",
        "Keep the files to install in another folder."
      );
    // Folders left without files (everything in them excluded or not included) are dropped.
    const used = new Set(Object.values(components).map((c) => c.directory));
    const subfolders = new Map();
    for (const d of Object.values(directories)) subfolders.set(d.parent, (subfolders.get(d.parent) || 0) + 1);
    const unneeded = Object.keys(directories).filter((id) => !used.has(id) && !subfolders.get(id));
    while (unneeded.length) {
      const id = unneeded.pop();
      const parent = directories[id].parent;
      delete directories[id];
      // The folder above may have nothing left now.
      subfolders.set(parent, subfolders.get(parent) - 1);
      if (Object.hasOwn(directories, parent) && !used.has(parent) && !subfolders.get(parent)) unneeded.push(parent);
    }
    return { directories, components };
  }

  // The name before v0.4.1. It still works, with a warning (once per build).
  let warnedHarvest = false;
  function harvestDirectory(source, options) {
    if (!warnedHarvest) {
      warnedHarvest = true;
      __kompou_host_warn(
        "KOMPOU0206",
        "harvestDirectory",
        "harvestDirectory() is now called importDirectory()",
        "Import and call importDirectory instead (the old name will be removed)."
      );
    }
    return importDirectory(source, options);
  }

  // Glob patterns for importDirectory, matched case-insensitively against the path below the
  // imported folder ("bin/app.pdb"): `*` and `?` stay within a folder name, `**` crosses folders.
  // A pattern without "/" matches the name at any depth (like .gitignore).
  function globs(patterns, what) {
    if (patterns === undefined) return [];
    const list = Array.isArray(patterns) ? patterns : [patterns];
    return list.map((p) => {
      if (typeof p !== "string" || p === "") fail(`importDirectory(): \`${what}\` expects glob patterns such as "*.pdb"`);
      const anyDepth = !p.includes("/");
      let re = "";
      for (let i = 0; i < p.length; i++) {
        const c = p[i];
        if (c === "*" && p[i + 1] === "*") {
          i++;
          if (p[i + 1] === "/") {
            i++;
            re += "(?:.*/)?";
          } else re += ".*";
        } else if (c === "*") re += "[^/]*";
        else if (c === "?") re += "[^/]";
        else re += c.replace(/[.+^${}()|[\]\\]/g, "\\$&");
      }
      const rx = new RegExp("^" + (anyDepth ? "(?:.*/)?" : "") + re.replace(/^\//, "") + "$", "i");
      return (rel) => rx.test(rel);
    });
  }

  // ---- .reg files --------------------------------------------------------------
  const REG_ROOTS = {
    HKEY_LOCAL_MACHINE: "HKLM",
    HKEY_CURRENT_USER: "HKCU",
    HKEY_CLASSES_ROOT: "HKCR",
    HKEY_USERS: "HKU",
    HKLM: "HKLM",
    HKCU: "HKCU",
    HKCR: "HKCR",
    HKU: "HKU",
  };

  /**
   * Registry rows from a .reg file (regedit export, "Windows Registry Editor Version 5.00" or
   * REGEDIT4): `{ registry, removeRegistry }`, to spread into a component.
   */
  function importRegFile(path, options) {
    if (typeof path !== "string") fail("importRegFile(path) expects the path of a .reg file");
    const o = options || {};
    const text = __kompou_host_readText(path);
    const lines = text.replace(/^﻿/, "").split(/\r?\n/);
    const where = (n) => `importRegFile("${path}") line ${n}`;
    // Values are literal: brackets would be property references in the Registry table.
    const literal = (s) => (o.formatted ? s : s.replace(/[[\]]/g, (c) => (c === "[" ? "[\\[]" : "[\\]]")));
    const registry = [];
    const removeRegistry = [];
    let root = null, key = null, first = true;
    for (let i = 0; i < lines.length; i++) {
      const n = i + 1;
      let line = lines[i];
      // Long hex values continue on the next line after a backslash (string values end with '"').
      while (/\\\s*$/.test(line) && i + 1 < lines.length) line = line.replace(/\\\s*$/, "") + lines[++i].trim();
      const t = line.trim();
      if (t === "" || t.startsWith(";")) continue;
      if (first) {
        first = false;
        if (t === "Windows Registry Editor Version 5.00" || t === "REGEDIT4") continue;
        fail(`${where(n)}: not a .reg file (expected "Windows Registry Editor Version 5.00")`);
      }
      const section = /^\[(-?)([^\\\]]+)(?:\\(.*))?\]$/.exec(t);
      if (section) {
        const r = REG_ROOTS[section[2].toUpperCase()];
        if (!r) fail(`${where(n)}: unsupported root key "${section[2]}" (use HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER, HKEY_CLASSES_ROOT or HKEY_USERS)`);
        root = o.root || r;
        key = section[3] || "";
        if (!key) fail(`${where(n)}: a root key without a subkey cannot be written`);
        if (section[1] === "-") {
          removeRegistry.push({ root, key });
          key = null; // values of a deleted key are not expected
        }
        continue;
      }
      if (key === null) fail(`${where(n)}: a value outside a [key] section`);
      const value = /^(@|"((?:[^"\\]|\\.)*)")\s*=\s*(.*)$/.exec(t);
      if (!value) fail(`${where(n)}: cannot read "${t}"`);
      const name = value[1] === "@" ? undefined : value[2].replace(/\\(.)/g, "$1");
      const data = value[3];
      const entry = { root, key };
      if (name !== undefined) entry.name = name;
      if (data === "-") {
        removeRegistry.push({ root, key, name: name === undefined ? "" : name });
        continue;
      }
      let m;
      if ((m = /^"((?:[^"\\]|\\.)*)"$/.exec(data))) {
        registry.push(Object.assign(entry, { value: literal(m[1].replace(/\\(.)/g, "$1")) }));
      } else if ((m = /^dword:([0-9a-fA-F]{1,8})$/.exec(data))) {
        registry.push(Object.assign(entry, { type: "integer", value: parseInt(m[1], 16) | 0 }));
      } else if ((m = /^hex(?:\(([0-9a-fA-F]+)\))?:([0-9a-fA-F,\s]*)$/.exec(data))) {
        const kind = m[1] === undefined ? 3 : parseInt(m[1], 16);
        const bytes = m[2].split(",").map((x) => x.trim()).filter((x) => x !== "").map((x) => parseInt(x, 16));
        const utf16 = () => {
          let s = "";
          for (let k = 0; k + 1 < bytes.length; k += 2) s += String.fromCharCode(bytes[k] | (bytes[k + 1] << 8));
          return s;
        };
        if (kind === 3) {
          registry.push(Object.assign(entry, { type: "binary", value: bytes.map((b) => b.toString(16).padStart(2, "0").toUpperCase()).join("") }));
        } else if (kind === 1 || kind === 2) {
          const s = literal(utf16().replace(/\0.*$/s, ""));
          registry.push(Object.assign(entry, kind === 2 ? { type: "expandString", value: s } : { value: s }));
        } else if (kind === 7) {
          const parts = utf16().replace(/\0\0[\s\S]*$/, "").split("\0").filter((x, k, a) => !(x === "" && k === a.length - 1));
          registry.push(Object.assign(entry, { type: "multiString", value: parts.map(literal) }));
        } else if (kind === 4 && bytes.length === 4) {
          registry.push(Object.assign(entry, { type: "integer", value: (bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | (bytes[3] << 24)) | 0 }));
        } else {
          fail(`${where(n)}: registry type hex(${m[1]}) is not supported by Windows Installer's Registry table (only strings, DWORD, binary, expandable and multi-strings)`);
        }
      } else {
        fail(`${where(n)}: cannot read the value "${data}"`);
      }
    }
    if (o.keyPath) {
      if (!registry.length) fail(`importRegFile("${path}"): keyPath needs at least one value`);
      registry[0].keyPath = true;
    }
    return { registry, removeRegistry };
  }

  /**
   * A component that holds shortcuts placed in a per-user folder (Start menu, desktop).
   * Uses a HKCU registry value as key path, as Windows Installer requires (ICE38/ICE43).
   */
  function shortcutComponent(options) {
    const o = options || {};
    if (!o.directory) fail("shortcutComponent(): `directory` (where the shortcuts go) is required");
    if (!o.feature) fail("shortcutComponent(): `feature` is required");
    if (!o.registryKey) fail('shortcutComponent(): `registryKey` is required, e.g. "Software\\\\Example\\\\Hello"');
    if (!Array.isArray(o.shortcuts) || o.shortcuts.length === 0) fail("shortcutComponent(): `shortcuts` must be a non-empty array");
    return {
      directory: o.directory,
      feature: o.feature,
      shortcuts: o.shortcuts.map((s) => Object.assign({ directory: o.directory }, s)),
      registry: [
        { root: "HKCU", key: o.registryKey, name: o.registryName || "Shortcuts_" + o.directory, type: "integer", value: 1, keyPath: true },
      ],
    };
  }

  // What this build writes: "msi" (kompou build, the default), "pkg", "dmg", "deb" or "rpm" (--target). One
  // definition says per target what to install: parent: target() === "msi" ? "ProgramFiles64Folder" : ...
  function target() {
    return __kompou_host_target();
  }

  function env(name, fallback) {
    const v = __kompou_host_env(String(name));
    return v === null || v === undefined ? fallback : v;
  }

  // A text of the strings file of the build's culture (strings/<culture>.json, "strings").
  // The token is replaced after the definition is evaluated, so it can be part of a longer
  // string: `${loc("ProductName")} Setup`.
  function loc(id) {
    if (typeof id !== "string" || !/^[A-Za-z0-9_.-]+$/.test(id))
      fail(`loc(${JSON.stringify(id)}): an id is letters, digits, "_", "." and "-"`);
    return "!(loc." + id + ")";
  }

  // Lets a custom action script be evaluated by mistake (`kompou build ca/x.ts`) and
  // produce the "not a definition" error instead of "not a function".
  function defineCustomAction(fn) {
    return fn;
  }

  const api = Object.freeze({
    defineProduct,
    defineCustomAction,
    importDirectory,
    harvestDirectory,
    importRegFile,
    loc,
    shortcutComponent,
    env,
    target,
    version: __kompou_host_version(),
  });

  globalThis.__kompou_require = function (name) {
    if (name === "kompou") return api;
    fail(
      `Cannot import "${name}" while evaluating the installer definition. Only "kompou" is provided; ` +
        "other modules must be bundled (esbuild bundles relative imports and node_modules automatically). " +
        "Node.js built-ins such as fs/path are not available."
    );
  };

  globalThis.__kompou_finish = function (exported) {
    let p = exported;
    if (p && typeof p === "object" && "default" in p) p = p.default;
    if (p === undefined || p === null || (isPlainObject(p) && Object.keys(p).length === 0 && !p.definition))
      p = products[products.length - 1];
    if (typeof p === "function")
      fail(
        "this file exports a function, which looks like a custom action script. Build the installer " +
          "definition (installer.ts) instead; it references the script via customActions.<id>.script"
      );
    if (!p) fail("installer.ts must `export default defineProduct({ ... })`");
    const def = p.definition || p;
    return JSON.stringify(def);
  };
})();
