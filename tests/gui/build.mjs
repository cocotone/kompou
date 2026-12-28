// The Build pane of kompou-gui and the panes that can be hidden and resized (docs/gui.md), without the app: src/gui/web/app.js and editor.js as the page loads them, with
// stand-ins for the document, CodeMirror and the host (window.kompou_*). It checks what a build asks the host for, what
// the pane shows, where the package goes, which package the Previewer opens, and how wide the panes are. Needs Node.js only.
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
    View.last = this;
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
  style: { setProperty(name, value) { this[name] = value; } }, classList: { toggle() {}, add() {}, remove() {} },
  querySelector: find, querySelectorAll: () => [], setAttribute(name, value) { this[name] = String(value); },
  addEventListener() {}, appendChild() {}, scrollIntoView() {}, setPointerCapture() {}, focus() {}, closest: () => null, contains: () => false,
});

/// A kompou-gui page with its Editor, and what it did. `storage` is the localStorage, which outlives a page.
function start({ storage = new Map(), targets = ["msi", "pkg", "dmg", "deb", "rpm"], os = "Windows", innerWidth = 1360 } = {}) {
  const elements = new Map();
  const $ = (selector) => elements.get(selector) ?? elements.set(selector, element($)).get(selector);
  const page = { $, sources: ["installer.ts"], disk: { "": ["installer.ts"] }, esbuild: "C:\\tools\\esbuild.exe", questions: [], agree: true, created: [], made: null, read: null, builds: [], previews: [], revealed: [], asked: [], picked: null, themes: [], system: { matches: false, addEventListener: (_, f) => (page.system.changed = f) }, data: new Map(), storage };
  $("#editor-layout").hidden = $("#previewer-layout").hidden = true; // as in index.html
  const context = vm.createContext({
    console, CM, innerWidth,
    document: { querySelector: $, querySelectorAll: () => [], getElementById: (id) => $("#" + id), createElement: element,
                addEventListener() {}, documentElement: element() },
    localStorage: { getItem: (k) => storage.get(k) ?? null, setItem: (k, v) => storage.set(k, v), removeItem: (k) => storage.delete(k) },
    matchMedia: () => page.system,
    addEventListener() {}, setTimeout: () => 0, clearTimeout() {}, navigator: { language: "en" },
    fetch: async (url) => ({ json: async () => page.data.get(url) }),
    // The host. A build waits for page.finish().
    kompou_build: (id, request) => page.builds.push({ id, ...request }),
    kompou_reveal: async (path) => page.revealed.push(path),
    // The folder dialog: page.picked is the answer, null when it is cancelled.
    kompou_pickFile: (id, kind, folder) => {
      page.asked.push([kind, folder]);
      page.data.set(`/data/${id}`, { path: page.picked });
      setImmediate(() => context.kompouHost.complete(id, true));
    },
    // The question about unsaved changes: page.agree is the answer. There is no confirm(): choc shows none on macOS.
    kompou_confirmDiscard: (id, question) => {
      page.questions.push(question);
      page.data.set(`/data/${id}`, { discard: page.agree });
      setImmediate(() => context.kompouHost.complete(id, true));
    },
    // A file is read at once, or when the promise page.read is fulfilled.
    kompou_readText: async () => (await page.read, { text: "export default 1;", mtime: 1 }),
    kompou_listSources: async () => [...page.sources],
    kompou_listFolder: async (_, folder) => page.disk[folder] ?? [],
    kompou_stat: async () => ({}),
    kompou_findEsbuild: async (_, chosen) => chosen || page.esbuild,
    kompou_setTitle: async (title) => (page.title = title),
    kompou_setUnsaved: async (unsaved) => (page.unsaved = unsaved),
    kompou_setTheme: async (...args) => page.themes.push(args),
    kompou_probe: async () => ({ exists: true }),
    kompou_createFromPractice: async (_, answers, location, lang, name) => ({ path: `${location}\\${name}\\installer.ts` }),
    // The example project: page.made is the answer when it is not made.
    kompou_createProject: async (target, location, name) => {
      page.created.push([target, location, name]);
      return page.made ?? { path: `${location}\\${name}\\installer.ts`, target: target || "pkg" };
    },
  });
  vm.runInContext("globalThis.window = globalThis;", context);
  vm.runInContext(web("app.js"), context, { filename: "app.js" });
  vm.runInContext("const completion = { enabled: () => false, source: () => null, prepare() {} };", context);
  vm.runInContext(web("editor.js"), context, { filename: "editor.js" });
  const { App, practiceForm, newInstaller, panes, recent, ownPath, theme, codeText, esbuild } = vm.runInContext("({ App, practiceForm, newInstaller, panes, recent, ownPath, theme, codeText, esbuild })", context);
  App.info = { targets, os, cwd: "C:\\" };
  App.mode = "editor";
  App.views.previewer = { open: (path, opts) => page.previews.push([path, opts.fromBuild]) };
  App.views.editor.init();
  panes.init();
  Object.assign(page, {
    App, practiceForm, newInstaller, recent, ownPath, theme, codeText, compiler: esbuild,
    look: () => [context.document.documentElement.dataset.theme, page.themes.at(-1)],
    resize: (width) => ((context.innerWidth = width), panes.update()),
    /// The width of a pane of the Editor, null when it is hidden.
    width: (id) => ($(`#${id}-pane`).hidden ? null : parseInt($("#editor-layout").style["--" + id])),
    drag: (id, by) => {
      const splitter = $(`#${id}-splitter`);
      splitter.onpointerdown({ button: 0, clientX: 500, pointerId: 1, preventDefault() {} });
      splitter.onpointermove({ clientX: 500 + by });
      splitter.onpointerup();
    },
    key: (id, key) => $(`#${id}-splitter`).onkeydown({ key, preventDefault() {} }),
    open: async (path) => (App.views.editor.open(path), settle()),
    /// Types into the file shown.
    edit: ((view) => (doc) => ((view.state = { ...view.state, doc: text(doc) }), App.updateTitle()))(View.last),
    /// Closes what is shown, and tells whether the start page of the Editor is there.
    close: async () => (await App.close(), !$("#editor-welcome").hidden && $("#editor-layout").hidden),
    choose: (target) => (($("#opt-target").value = target), $("#opt-target").onchange()),
    build: async () => ($("#build").onclick(), settle()),
    /// The host's answer to the last build.
    finish: async (answer = {}) => {
      const { id, output } = page.builds.at(-1);
      page.data.set(`/data/${id}`, { ok: true, built: true, output, components: 1, files: 1, diagnostics: [], log: [], ...answer });
      await context.kompouHost.complete(id, true);
      await settle();
    },
    output: () => $("#build-output-path").textContent,
    /// Chooses the folder of the package in the dialog.
    chooseOutput: async (folder) => ((page.picked = folder), $("#choose-output").onclick(), settle()),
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
  check("a definition is built into a .msi at first", [p.$("#opt-target").value, p.output()], ["msi", "C:\\a\\kompou-out\\msi\\installer.msi"]);
  await p.build();
  check("the .msi is built with the ICE validation chosen", last(p), { target: "msi", validate: true });
  check("the package cannot be changed while it is built", p.$("#opt-target").disabled, true);
  await p.finish();
  check("the .msi goes to the Previewer", [p.previews, p.$("#show-in-previewer").hidden, p.$("#opt-target").disabled],
        [[["C:\\a\\kompou-out\\msi\\installer.msi", A]], false, false]);

  p.choose("pkg");
  check("another package: its output, no ICE validation, no result of the last one",
        [p.output(), p.validate(), p.$("#build-actions").hidden], ["C:\\a\\kompou-out\\pkg\\installer.pkg", { checked: false, disabled: true }, true]);
  await p.build();
  check("the .pkg is built without ICE validation", last(p), { target: "pkg", validate: false });
  await p.finish();
  check("the .pkg does not go to the Previewer", [p.previews.length, p.$("#show-in-previewer").hidden, p.$("#build-actions").hidden], [1, true, false]);
  for (const linux of ["deb", "rpm"]) {
    p.choose(linux);
    check(`a .${linux} goes to a folder of its own`, [p.output(), p.validate()],
          [`C:\\a\\kompou-out\\${linux}\\installer.${linux}`, { checked: false, disabled: true }]);
    await p.build();
    check(`the .${linux} is built without ICE validation`, last(p), { target: linux, validate: false });
    await p.finish();
    check(`the .${linux} does not go to the Previewer`, [p.previews.length, p.$("#show-in-previewer").hidden, p.$("#build-actions").hidden], [1, true, false]);
  }
  p.choose("msi");
  check("the ICE validation chosen comes back with .msi", p.validate(), { checked: true, disabled: false });
  p.choose("dmg");

  await p.open(B);
  check("the choice is that of the definition", p.$("#opt-target").value, "msi");
  const again = start({ storage });
  await again.open("c:\\A\\installer.ts");
  check("the choice is kept for the next start, whatever the case of the path", again.$("#opt-target").value, "dmg");
  const options = (page) => [...page.$("#opt-target").innerHTML.matchAll(/<option value="(\w+)">(.*?)<\/option>/g)].map((m) => m[2]);
  check("the list has every target with its system", options(p), [".msi (Windows)", ".pkg (macOS)", ".dmg (macOS)", ".deb (Linux, experimental)", ".rpm (Linux, experimental)"]);
  const linuxOnly = start({ storage, targets: ["msi", "deb", "rpm"] });
  await linuxOnly.open(A);
  check("without the macOS targets, the list has the others and a .msi is chosen",
        [options(linuxOnly), linuxOnly.$("#opt-target").hidden, linuxOnly.$("#opt-target").value], [[".msi (Windows)", ".deb (Linux, experimental)", ".rpm (Linux, experimental)"], false, "msi"]);
  const without = start({ storage, targets: ["msi"] });
  await without.open(A);
  await without.build();
  check("with one target, the list is not shown and a .msi is built", [without.$("#opt-target").hidden, last(without).target], [true, "msi"]);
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
  check("its package goes to the Previewer", p.previews, [["C:\\b\\kompou-out\\msi\\installer.msi", B]]);
}

{
  const storage = new Map();
  const p = start({ storage });
  await p.open(A);
  await p.chooseOutput("D:\\out");
  check("the folder dialog starts at the folder of the package", p.asked, [["folder", "C:\\a\\kompou-out\\msi"]]);
  check("the package goes to the folder chosen", [p.output(), p.$("#default-output").disabled], ["D:\\out\\installer.msi", false]);
  await p.build();
  check("the build gets it", p.builds.at(-1).output, "D:\\out\\installer.msi");
  check("it cannot be changed during the build", [p.$("#choose-output").disabled, p.$("#default-output").disabled], [true, true]);
  await p.finish();
  p.$("#reveal-output").onclick();
  await settle();
  check("Show in Explorer selects the package there", p.revealed, ["D:\\out\\installer.msi"]);
  p.choose("pkg");
  check("the folder chosen is for every package of the definition", p.output(), "D:\\out\\installer.pkg");
  await p.chooseOutput(null);
  check("a cancelled dialog changes nothing", p.output(), "D:\\out\\installer.pkg");
  await p.chooseOutput("E:\\");
  check("the root of a drive", p.output(), "E:\\installer.pkg");
  await p.open(B);
  check("another definition has its own folder", [p.output(), p.$("#default-output").disabled], ["C:\\b\\kompou-out\\msi\\installer.msi", true]);
  const again = start({ storage });
  await again.open(A);
  check("the folder is kept for the next start", again.output(), "E:\\installer.pkg");
  again.$("#default-output").onclick();
  check("reset gives the folder next to the definition back", [again.output(), again.$("#default-output").disabled], ["C:\\a\\kompou-out\\pkg\\installer.pkg", true]);
  const mac = start({ os: "macOS" });
  await mac.open("\\Users\\me\\installer.ts");
  await mac.chooseOutput("/Users/me/out");
  check("a folder of macOS or Linux, as the page writes paths", mac.output(), "\\Users\\me\\out\\installer.msi");
}

{
  const storage = new Map();
  const p = start({ storage });
  p.$("#modal").hidden = true;
  p.$("#editor-welcome").hidden = false;
  p.App.updateTitle();
  check("nothing to close on the start page", [p.title, await p.App.close(), p.questions], ["Kompou", undefined, []]);
  await p.open(A);
  check("an open project has its name", [p.title, p.$("#project-name").textContent], ["installer.ts  —  C:\\a — Kompou", "a"]);
  p.$("#modal").hidden = false;
  check("not under a dialog of the page", await p.close(), false);
  p.$("#modal").hidden = true;
  p.choose("pkg");
  p.edit("changed");
  p.agree = false;
  check("the host is told of unsaved changes", p.unsaved, true);
  p.App.mode = "previewer";
  p.App.updateTitle();
  check("while the Previewer is shown too", p.unsaved, true);
  p.App.mode = "editor";
  p.App.updateTitle();
  check("unsaved changes: the project stays open unless the user agrees", [await p.close(), p.questions.length, p.title], [false, 1, "installer.ts ●  —  C:\\a — Kompou"]);
  await p.open(B);
  check("nor is another definition opened", [p.questions.length, p.title], [2, "installer.ts ●  —  C:\\a — Kompou"]);
  p.agree = true;
  check("and is closed when the user does", [await p.close(), p.questions.length, p.title, p.unsaved], [true, 3, "Kompou", false]);
  check("the start page has no panes to hide", [p.$("#toggle-left").disabled, p.$("#toggle-right").disabled], [true, true]);
  await p.build();
  check("nothing to build there", p.builds, []);
  await p.open(A);
  check("the project opens again without its changes, with its settings", [p.title, p.$("#opt-target").value, p.recent.list("definitions")],
        ["installer.ts  —  C:\\a — Kompou", "pkg", [A]]);
  p.choose("msi");
  await p.build();
  await p.build(); // asked for again during the build
  check("a project without changes is closed without a question, during a build too", [await p.close(), p.questions.length], [true, 3]);
  await p.finish();
  check("the build ends, and its result is not shown", [p.previews, p.$("#build-actions").hidden, p.builds.length, p.$("#build").disabled], [[], true, 1, false]);
  let read;
  p.read = new Promise((resolve) => (read = resolve));
  await p.open(B);
  check("a project is closed while it is read", await p.close(), true);
  read();
  await settle();
  check("and stays closed", [p.title, p.$("#editor-layout").hidden, p.$("#file-name").textContent], ["Kompou", true, "installer.ts"]);
  await p.open(A);
  p.App.mode = "previewer";
  p.App.views.previewer.close = () => true;
  await p.App.close();
  check("closing the package keeps the project", p.$("#editor-layout").hidden, false);
}

{
  const p = start();
  p.recent.add("definitions", A);
  p.recent.add("definitions", B);
  p.recent.add("packages", "C:\\a\\x.msi");
  p.recent.remove("definitions", "c:\\A\\installer.ts");
  check("a file is removed from Recent", p.recent.list("definitions"), [B]);
  p.recent.clear("definitions");
  check("one list of Recent is cleared, not the other", [p.recent.list("definitions"), p.recent.list("packages")], [[], ["C:\\a\\x.msi"]]);
  check("a path is copied as the OS writes it", [p.ownPath(A), start({ os: "macOS" }).ownPath("\\Users\\me\\installer.ts")], [A, "/Users/me/installer.ts"]);
}

{
  const storage = new Map();
  const p = start({ storage });
  p.theme.init();
  check("the system's theme at first", p.look(), ["light", [false, false]]);
  p.system.matches = true;
  p.system.changed();
  check("a change of the system's theme is followed", p.look(), ["dark", [true, false]]);
  p.theme.choose("light");
  p.system.changed();
  check("a theme chosen stays, whatever the system's", p.look(), ["light", [false, true]]);
  const again = start({ storage });
  again.theme.init();
  check("it is kept for the next start", again.look(), ["light", [false, true]]);
  again.system.matches = true;
  again.theme.choose("system");
  check("the system's theme again", again.look(), ["dark", [true, false]]);
}

{
  const storage = new Map([["setting.validate", "true"]]); // of a version that had one choice for every definition
  const p = start({ storage });
  const options = (page) => ["#opt-validate", "#opt-autobuild"].map((id) => page.$(id).checked);
  const tick = (id, on) => ((p.$(id).checked = on), p.$(id).onchange());
  await p.open(A);
  check("the choices for the build at first, with the one from before", options(p), [true, true]);
  tick("#opt-validate", false);
  tick("#opt-autobuild", false);
  await p.open(B);
  check("another definition has its own", options(p), [true, true]);
  const again = start({ storage });
  await again.open(A);
  check("they are kept for the next start", options(again), [false, false]);
  await again.build();
  check("the build gets them", last(again).validate, false);
}

{
  const storage = new Map([["setting.showWhitespace", "false"]]);
  const p = start({ storage });
  const look = ({ codeText }) => ["size", "spacing", "line", "wrap", "whitespace"].map((name) => codeText.get(name));
  let applied = 0;
  p.codeText.changed.push(() => ++applied);
  check("the code's text at first, with the whitespace setting from before", look(p), [13, 0, 15, false, false]);
  p.codeText.move("size", 1);
  p.codeText.move("spacing", -1);
  p.codeText.set("wrap", true);
  check("a change is applied", [look(p), applied], [[14, -1, 15, true, false], 3]);
  check("and kept for the next start", look(start({ storage })), [14, -1, 15, true, false]);
  for (let i = 0; i < 50; ++i) (p.codeText.move("size", 1), p.codeText.move("line", -1));
  check("within limits", look(p), [40, -1, 11, true, false]);
  p.codeText.reset();
  check("reset gives the sizes at first back, not the options", look(p), [13, 0, 15, true, false]);
}

{
  // The page finds its elements by id: one that the Editor and the Previewer both have is found in the first only.
  const ids = ["index.html", "app.js", "editor.js", "previewer.js"].flatMap((f) => [...new Set([...web(f).matchAll(/\sid="([\w-]+)"/g)].map((m) => m[1]))]);
  check("no id in two parts of the page", ids.filter((id, i) => ids.indexOf(id) !== i), []);
}

{
  const p = start();
  for (const name of ["installer.pkg", "Installer.DMG", "installer.deb", "installer.rpm"]) {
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

{
  const storage = new Map();
  const p = start({ storage });
  const widths = () => [p.width("project"), p.width("build")];
  const toggles = () => ["left", "right"].map((side) => [p.$(`#toggle-${side}`).disabled, p.$(`#toggle-${side}`)["aria-pressed"]]);
  check("no pane to hide before a definition is open", toggles(), [[true, "false"], [true, "false"]]);
  await p.open(A);
  check("the panes at first", [widths(), toggles()], [[240, 380], [[false, "true"], [false, "true"]]]);
  p.drag("project", 60);
  p.drag("build", -100);
  check("a pane becomes wider as its edge is dragged to the content", widths(), [300, 480]);
  p.drag("project", 900);
  p.drag("build", 150);
  check("a pane has a widest and a narrowest width", widths(), [480, 330]);
  p.drag("build", 80);
  check("a pane dragged below its narrowest width stays there", widths(), [480, 320]);
  p.key("project", "ArrowLeft");
  p.key("build", "ArrowLeft");
  check("the arrow keys move the edge", widths(), [464, 336]);
  p.drag("build", 250);
  check("a pane dragged to the edge of the window is hidden", [widths(), toggles()[1]], [[464, null], [false, "false"]]);
  p.$("#toggle-right").onclick();
  check("it comes back as wide as it was", widths(), [464, 336]);
  p.$("#project-splitter").ondblclick();
  check("a double click gives the width at first", widths(), [240, 336]);

  p.$("#toggle-left").onclick();
  p.drag("build", -100);
  const again = start({ storage });
  await again.open(B);
  check("the panes are kept for the next start", [again.width("project"), again.width("build")], [null, 436]);
  again.$("#toggle-left").onclick();
  again.resize(960);
  check("a narrow window makes the Build pane narrower", [again.width("project"), again.width("build")], [240, 380]);
  again.drag("project", 200);
  check("a pane does not take the room of the other one", [again.width("project"), again.width("build")], [240, 380]);
  again.resize(1360);
  check("a wide window gives its width back", [again.width("project"), again.width("build")], [240, 436]);
  again.App.mode = "previewer";
  again.resize(1360);
  check("no pane to hide before a package is open", again.$("#toggle-left").disabled, true);
}

{
  const storage = new Map();
  const p = start({ storage });
  const now = () => [p.compiler.path, p.compiler.chosen()];
  const missing = () => !p.$("#esbuild-missing").hidden;
  await p.open(A);
  check("the esbuild found for the definition", [now(), missing()], [["C:\\tools\\esbuild.exe", ""], false]);
  p.picked = "D:\\esbuild.exe";
  await p.compiler.choose();
  check("another one is chosen", [p.asked, now()], [[["exe", "C:\\tools"]], ["D:\\esbuild.exe", "D:\\esbuild.exe"]]);
  await p.build();
  check("the build gets it", p.builds.at(-1).esbuild, "D:\\esbuild.exe");
  await p.compiler.reset();
  check("reset gives the one found back", now(), ["C:\\tools\\esbuild.exe", ""]);
  p.esbuild = "";
  await p.open(B);
  check("the Build pane tells that none was found", missing(), true);
  await p.open("C:\\a\\installer.json");
  check("but not for a definition that needs none", missing(), false);
  await p.open(B);
  p.$("#choose-missing-esbuild").onclick();
  await settle();
  p.$("#modal").hidden = true;
  await p.close();
  await settle();
  check("a closed project has no esbuild of its own", p.compiler.entry, "");
  await p.open(B);
  check("until one is chosen there", [now(), missing()], [["D:\\esbuild.exe", "D:\\esbuild.exe"], false]);
}

{
  // The page of macOS and Linux (porting/common/gui/posix.js) shows the paths of a project with "/", also in a text.
  const shown = (text) => {
    const node = { nodeType: 3, nodeValue: text, parentElement: { closest: () => null } };
    const body = { ...element(), nodeType: 1, childNodes: [node], hasAttribute: () => false, children: [] };
    const context = vm.createContext({
      console, Node: { TEXT_NODE: 3, ELEMENT_NODE: 1 }, addEventListener() {}, App: { views: {} }, kompouHost: { event() {} },
      MutationObserver: class { observe() {} }, document: { body, documentElement: element(), styleSheets: [], addEventListener() {} },
    });
    vm.runInContext("globalThis.window = globalThis;", context);
    vm.runInContext(readFileSync(join(root, "porting", "macos", "common", "gui", "macos.js"), "utf8"), context);
    vm.runInContext(readFileSync(join(root, "porting", "common", "gui", "posix.js"), "utf8"), context);
    return node.nodeValue;
  };
  for (const [text, expected] of [
    ["\\Users\\me\\app\\installer.ts", "/Users/me/app/installer.ts"],
    ["\\Users\\me\\Kompou Examples\\app (it's 3)\\kompou-out\\msi\\installer.msi", "/Users/me/Kompou Examples/app (it's 3)/kompou-out/msi/installer.msi"],
    ["installer.ts ●  —  \\Users\\me\\My App", "installer.ts ●  —  /Users/me/My App"],
    ["Ln 1, Col 1   ·   \\Volumes\\My Disk\\a.ts", "Ln 1, Col 1   ·   /Volumes/My Disk/a.ts"],
    ["\\Users\\me\\a.ts to C:\\Program Files\\App", "/Users/me/a.ts to C:\\Program Files\\App"],
    ["\\Users", "/Users"],
    ["\\UsersData\\x", "\\UsersData\\x"],
  ])
    check(`on macOS, ${text}`, shown(text), expected);
}

{
  const p = start();
  // The rows of the tree: "+" a folder that is closed, "-" one that is open, "*" a file that opens, " " another one.
  const tree = () => [...p.$("#source-list").innerHTML.matchAll(/<(button|div) class="nav-item([^"]*)"(.*?)--depth: (\d).*?class="name">(.*?)</gs)].map(([, tag, kind, attributes, depth, name]) =>
    "  ".repeat(+depth) + (/folder/.test(kind) ? (/expanded="true"/.test(attributes) ? "-" : "+") : tag === "button" ? "*" : " ") + name);
  const click = async (dataset) => (p.$("#source-list").onclick({ target: { closest: () => (dataset ? { dataset } : null) } }), settle());
  p.sources = ["installer.ts", "lib\\deep\\b.ts"];
  p.disk = { "": [".git/", ".env", "app10.exe", "app2.exe", "<b>.txt", "installer.ts", "lib/", "node_modules/"], lib: ["deep/", "notes.md"], "lib/deep": ["b.ts"], node_modules: ["x/"] };
  await p.open(A);
  check("the files of the project as a tree, open where there is something to edit", tree(),
        ["-lib", "  -deep", "    *b.ts", "   notes.md", "+node_modules", " &lt;b&gt;.txt", " app2.exe", " app10.exe", "*installer.ts"]);
  await click({ folder: "node_modules" });
  await click({ folder: "lib" });
  check("a click opens and closes a folder", tree().slice(0, 4), ["+lib", "-node_modules", "  +x", " &lt;b&gt;.txt"]);
  await click(null);
  check("a click on a file that Kompou does not edit does nothing", p.$("#file-name").textContent, "installer.ts");
  await click({ rel: "lib/deep/b.ts" });
  check("a click on a definition file shows it", p.$("#file-name").textContent, "b.ts");
  p.$("#modal").hidden = true;
  await p.close();
  check("a closed project has no tree", tree(), []);
}

{
  const p = start();
  await p.open(A);
  const summary = () => [p.$("#build-summary").hidden, p.$("#build-summary").innerHTML.replace(/<[^>]*>|&#x\w+;/g, "")];
  check("nothing about a build in the status bar before the first", summary(), [true, ""]);
  p.$("#toggle-right").onclick();
  await p.build();
  check("a build runs with its pane hidden", [last(p).target, summary()], ["msi", [false, "Building…"]]);
  await p.finish();
  check("the status bar tells the result", summary(), [false, "Built .msi"]);
  await p.build();
  await p.finish({ ok: false, built: false, diagnostics: [{ severity: "error", code: "KOMPOU1", where: "", message: "m", fix: "" }] });
  check("and the errors", summary(), [false, "Build failed: 1 error(s)"]);
  p.$("#build-summary").onclick();
  check("a click on it shows the Build pane", p.width("build"), 380);
}

for (const [platform, target] of [["macos", "pkg"], ["linux", "deb"], ["windows", "msi"]]) {
  const p = start();
  p.practiceForm.form = { platform, questions: [] };
  p.practiceForm.practice = { path: "practice.json" };
  p.practiceForm.bind();
  p.$("#pq-project").value = "new";
  p.$("#pq-location").value = "C:\\work";
  await p.$('button[data-command="create"]').onclick();
  await settle();
  check(`a definition from a practice for ${platform} is built into a .${target}`, p.$("#opt-target").value, target);
}

// The released kompou-gui does not have the experimental Linux targets.
for (const [targets, words] of [[["msi", "pkg", "dmg"], "built without the Linux targets"], [["msi", "deb", "rpm"], "it builds a .deb"]]) {
  const p = start({ targets });
  p.practiceForm.form = { platform: "linux", questions: [] };
  p.practiceForm.practice = { path: "practice.json" };
  p.practiceForm.bind();
  p.$("#pq-project").value = "new";
  p.$("#pq-location").value = "C:\\work";
  await p.$('button[data-command="create"]').onclick();
  await settle();
  check(`a practice for Linux with the targets ${targets.join(", ")} says: ${words}`, p.$("#toast").textContent.includes(words), true);
}

// New installer…: the example project, for every package or for one.
{
  const options = (p) => [...p.newInstaller.html().matchAll(/<option value="(\w*)"/g)].map((m) => m[1]);
  check("a new installer is for every package, or for one", options(start()), ["", "msi", "pkg", "dmg", "deb", "rpm"]);
  check("and says which systems every package is for", /<option value="">(.*?)<\/option>/.exec(start().newInstaller.html())[1], "Windows, macOS and Linux (.msi, .pkg, .dmg, .deb, .rpm)");
  check("without the macOS targets it is for the other systems", /<option value="">(.*?)<\/option>/.exec(start({ targets: ["msi", "deb", "rpm"] }).newInstaller.html())[1], "Windows and Linux (.msi, .deb, .rpm)");
  check("without the Linux targets, as in the releases, it is for Windows and macOS", /<option value="">(.*?)<\/option>/.exec(start({ targets: ["msi", "pkg", "dmg"] }).newInstaller.html())[1], "Windows and macOS (.msi, .pkg, .dmg)");
  check("with one target it is for a .msi", options(start({ targets: ["msi"] })), ["msi"]);
  check("what to replace in the example depends on the package", ["msi", "pkg", "rpm", ""].map((t) => (start().newInstaller.placeholders(t).match(/identifier|license/g) ?? []).join(" ")),
        ["", "identifier", "license", "identifier license"]);

  const p = start();
  const create = async (target, location, name) => {
    p.newInstaller.show();
    p.$("#new-package").value = target;
    p.$("#pq-location").value = location;
    p.$("#pq-project").value = name;
    await p.$('button[data-command="create"]').onclick();
    await settle();
  };
  const errors = () => [...p.$("#pq-errors").innerHTML.matchAll(/<span>([^<]*)<\/span><\/li>/g)].map((m) => m[1]);
  await create("", "C:\\work", "  ");
  check("without a project name nothing is made", [p.created, errors(), p.$("#modal").hidden], [[], ["Enter the project name."], false]);
  await create("", " ", "");
  check("nor without a location", [p.created, errors()], [[], ["Enter the project name.", "Choose the location."]]);
  p.made = { errors: ["C:\\work\\old is there already"] };
  await create("", "C:\\work", "old");
  check("what the host refuses is shown in the form", [errors(), p.$("#modal").hidden, p.App.views.editor.title()], [["C:\\work\\old is there already"], false, ""]);
  p.made = null;
  await create("", "C:\\work", " all ");
  check("the new installer opens, with the host's package chosen", [p.created.at(-1), p.$("#modal").hidden, p.$("#opt-target").value], [["", "C:\\work", "all"], true, "pkg"]);
  await p.build();
  check("and is built into it", [p.builds.at(-1).entry, last(p).target], ["C:\\work\\all\\installer.ts", "pkg"]);
  await p.finish();
  await create("dmg", "C:\\work", "one");
  check("one for a .dmg is built into a .dmg", [p.created.at(-1), p.$("#opt-target").value], [["dmg", "C:\\work", "one"], "dmg"]);
  await create("rpm", "C:\\work", "two");
  check("one for an .rpm is built into an .rpm", [p.created.at(-1), p.$("#opt-target").value], [["rpm", "C:\\work", "two"], "rpm"]);
  check("the next form has the location of the last project", /id="pq-location"[^>]*value="C:\\work"/.test(p.newInstaller.html()), true);

  p.newInstaller.show();
  p.$("#pq-project").value = "";
  p.$("#pq-location").value = "C:\\work\\";
  p.$("#pq-location").oninput();
  check("without a name the form says that the project gets a folder", /folder of its own/.test(p.$("#pq-path").textContent), true);
  p.$("#pq-project").value = "app";
  p.$("#pq-project").oninput();
  check("with one it shows the folder", p.$("#pq-path").textContent, "Makes the folder C:\\work\\app");
  p.picked = "D:\\";
  await p.$('button[data-command="choose"]').onclick();
  check("Choose… changes the location only", [p.asked.at(-1), p.$("#pq-project").value, p.$("#pq-path").textContent], [["folder", "C:\\work\\"], "app", "Makes the folder D:\\app"]);
}

console.log(failures ? `${failures} failed` : "all passed");
process.exit(failures ? 1 : 0);
