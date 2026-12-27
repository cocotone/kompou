// The Build pane of kompou-gui (docs/gui.md), without the app: src/gui/web/app.js and editor.js as the page loads them, with
// stand-ins for the document, CodeMirror and the host (window.kompou_*). It checks what a build asks the host for, what
// the pane shows, and which package the Previewer opens. Needs Node.js only.
//
//   node tests/gui/build.mjs
import { readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import vm from "node:vm";

const root = join(dirname(fileURLToPath(import.meta.url)), "..", "..");
const web = (name) => readFileSync(join(root, "src", "gui", "web", name), "utf8");

let failures = 0;
const check = (name, got, expected) => {
  const ok = JSON.stringify(got) === JSON.stringify(expected);
  console.log(`${ok ? "ok  " : "FAIL"} ${name}${ok ? "" : `: ${JSON.stringify(got)}, not ${JSON.stringify(expected)}`}`);
  if (!ok) ++failures;
};
/// Lets the page's promises that wait for nothing else finish.
const settle = async () => {
  for (let i = 0; i < 5; ++i) await new Promise((r) => setImmediate(r));
};

/// Anything of CodeMirror that these tests do not look at: it can be called, constructed, spread and read.
const any = new Proxy(function () {}, {
  get: (_, key) => (key === Symbol.iterator ? function* () {} : key === Symbol.toPrimitive ? () => "" : any),
  apply: () => any,
  construct: () => any,
});
const partly = (known) => new Proxy(known, { get: (t, key) => (key in t ? t[key] : any) });

const text = (s) => {
  const line = { number: 1, from: 0, to: s.length };
  return { toString: () => s, eq: (o) => String(o) === s, length: s.length, lines: 1, line: () => line, lineAt: () => line };
};
class View {
  constructor({ state }) {
    this.state = state;
  }
  setState(state) {
    this.state = state;
  }
  dispatch() {}
  focus() {}
}
const CM = partly({
  EditorState: partly({ create: ({ doc }) => ({ doc: text(doc), selection: { main: { head: 0 } } }) }),
  EditorView: partly(View),
});

/// An element of the page; `find` answers its querySelector.
const element = (find = () => element()) => ({
  hidden: false, disabled: false, checked: false, value: "", textContent: "", innerHTML: "", className: "", dataset: {},
  style: { setProperty() {} }, classList: { toggle() {} }, querySelector: find, querySelectorAll: () => [],
  addEventListener() {}, appendChild() {}, scrollIntoView() {}, closest: () => null,
});

/// A kompou-gui page with its Editor, and what it did. `storage` is the localStorage, which outlives a page.
function start({ storage = new Map(), macosTargets = true, os = "Windows" } = {}) {
  const elements = new Map();
  const $ = (selector) => elements.get(selector) ?? elements.set(selector, element($)).get(selector);
  const page = { $, builds: [], previews: [], data: new Map(), storage };
  const context = vm.createContext({
    console, CM,
    document: { querySelector: $, querySelectorAll: () => [], getElementById: (id) => $("#" + id), createElement: element,
                addEventListener() {}, documentElement: element() },
    localStorage: { getItem: (k) => storage.get(k) ?? null, setItem: (k, v) => storage.set(k, v) },
    matchMedia: () => ({ matches: false, addEventListener() {} }),
    addEventListener() {}, setTimeout: () => 0, clearTimeout() {}, confirm: () => true, navigator: { language: "en" },
    fetch: async (url) => ({ json: async () => page.data.get(url) }),
    // The host. A build waits for page.finish().
    kompou_build: (id, request) => page.builds.push({ id, ...request }),
    kompou_readText: async () => ({ text: "export default 1;", mtime: 1 }),
    kompou_listSources: async () => ["installer.ts"],
    kompou_stat: async () => ({}),
    kompou_findEsbuild: async () => "esbuild",
    kompou_setTitle: async () => {},
    kompou_probe: async () => ({ exists: true }),
    kompou_createFromPractice: async (_, answers, folder) => ({ path: `${folder}\\installer.ts` }),
  });
  vm.runInContext("globalThis.window = globalThis;", context);
  vm.runInContext(web("app.js"), context, { filename: "app.js" });
  vm.runInContext("const completion = { enabled: () => false, source: () => null, prepare() {} };", context);
  vm.runInContext(web("editor.js"), context, { filename: "editor.js" });
  const { App, practiceForm } = vm.runInContext("({ App, practiceForm })", context);
  App.info = { macosTargets, os, cwd: "C:\\" };
  App.mode = "editor";
  App.views.previewer = { open: (path, opts) => page.previews.push([path, opts.fromBuild]) };
  App.views.editor.init();
  Object.assign(page, {
    App, practiceForm,
    open: async (path) => (App.views.editor.open(path), settle()),
    choose: (target) => (($("#opt-target").value = target), $("#opt-target").onchange()),
    build: async () => ($("#build").onclick(), settle()),
    /// The host's answer to the last build.
    finish: async (answer = {}) => {
      const { id, entry, target } = page.builds.at(-1);
      const output = entry.replace(/[^.]+$/, target);
      page.data.set(`/data/${id}`, { ok: true, built: true, output, components: 1, files: 1, diagnostics: [], log: [], ...answer });
      await context.kompouHost.complete(id, true);
      await settle();
    },
    output: () => $("#build-output-path").textContent,
    validate: () => ({ checked: $("#opt-validate").checked, disabled: $("#opt-validate").disabled }),
  });
  return page;
}

const A = "C:\\a\\installer.ts", B = "C:\\b\\installer.ts";
const last = (page) => page.builds.at(-1) && { target: page.builds.at(-1).target, validate: page.builds.at(-1).validate };

{
  const storage = new Map([["setting.validate", "true"]]);
  const p = start({ storage });
  await p.open(A);
  check("a definition is built into a .msi at first", [p.$("#opt-target").value, p.output()], ["msi", "Output: C:\\a\\installer.msi"]);
  await p.build();
  check("the .msi is built with the ICE validation chosen", last(p), { target: "msi", validate: true });
  check("the package cannot be changed while it is built", p.$("#opt-target").disabled, true);
  await p.finish();
  check("the .msi goes to the Previewer", [p.previews, p.$("#show-in-previewer").hidden, p.$("#opt-target").disabled],
        [[["C:\\a\\installer.msi", A]], false, false]);

  p.choose("pkg");
  check("another package: its output, no ICE validation, no result of the last one",
        [p.output(), p.validate(), p.$("#build-actions").hidden], ["Output: C:\\a\\installer.pkg", { checked: false, disabled: true }, true]);
  await p.build();
  check("the .pkg is built without ICE validation", last(p), { target: "pkg", validate: false });
  await p.finish();
  check("the .pkg does not go to the Previewer", [p.previews.length, p.$("#show-in-previewer").hidden, p.$("#build-actions").hidden], [1, true, false]);
  p.choose("msi");
  check("the ICE validation chosen comes back with .msi", p.validate(), { checked: true, disabled: false });
  p.choose("dmg");

  await p.open(B);
  check("the choice is that of the definition", p.$("#opt-target").value, "msi");
  const again = start({ storage });
  await again.open("c:\\A\\installer.ts");
  check("the choice is kept for the next start, whatever the case of the path", again.$("#opt-target").value, "dmg");
  const without = start({ storage, macosTargets: false });
  await without.open(A);
  await without.build();
  check("without the macOS targets, the list is not shown and a .msi is built", [without.$("#opt-target").hidden, last(without).target], [true, "msi"]);
}

{
  const p = start();
  await p.open(A);
  await p.build();
  await p.open(B);
  await p.build(); // waits for the build of A
  check("one build at a time", p.builds.map((b) => b.entry), [A]);
  await p.finish({ ok: false, built: true, diagnostics: [{ severity: "error", code: "KOMPOU1", where: "", message: "of A", fix: "" }] });
  check("the result of a definition that is no longer open is not shown", [p.previews, p.$("#build-actions").hidden, p.$("#build-log").textContent], [[], true, ""]);
  check("the build asked for meanwhile follows, of the open definition", p.builds.map((b) => b.entry), [A, B]);
  await p.finish();
  check("its package goes to the Previewer", p.previews, [["C:\\b\\installer.msi", B]]);
}

{
  const p = start();
  for (const name of ["installer.pkg", "Installer.DMG"]) {
    p.$("#toast").textContent = "";
    await p.App.openPath("C:\\a\\" + name);
    check(`${name} is refused, with what the Previewer shows`, /does not open them/.test(p.$("#toast").textContent), true);
  }
}

for (const os of ["macOS", "Linux"]) {
  const p = start({ os, storage: new Map([["setting.validate", "true"]]) });
  await p.open(A);
  await p.build();
  check(`no ICE validation on ${os}, which has no Windows Installer`, [p.validate(), last(p)],
        [{ checked: false, disabled: true }, { target: "msi", validate: false }]);
}

for (const [platform, target] of [["macos", "pkg"], ["windows", "msi"]]) {
  const p = start();
  p.practiceForm.form = { platform, questions: [] };
  p.practiceForm.practice = { path: "practice.json" };
  p.practiceForm.bind();
  p.$("#pq-folder").value = "C:\\new";
  await p.$('button[data-command="create"]').onclick();
  await settle();
  check(`a definition from a practice for ${platform} is built into a .${target}`, p.$("#opt-target").value, target);
}

console.log(failures ? `${failures} failed` : "all passed");
process.exit(failures ? 1 : 0);
