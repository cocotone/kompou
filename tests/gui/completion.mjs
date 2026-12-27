// The code completion of kompou-gui (docs/gui.md): src/gui/web/completion-worker.js with the committed typescript.js, as
// the page starts it, asked for completions in definitions written here. `|` marks the cursor. Needs Node.js only.
//
//   node tests/gui/completion.mjs
import { readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import vm from "node:vm";

const root = join(dirname(fileURLToPath(import.meta.url)), "..", "..");
const web = (name) => readFileSync(join(root, "src", "gui", "web", name), "utf8");

// The globals of a worker that the scripts use, and nothing of Node.js.
const answers = [];
const self = { postMessage: (m) => answers.push(structuredClone(m)) };
const context = vm.createContext({ self, console, crypto });
vm.runInContext(`${web("typescript.js")}\n${web("completion-worker.js")}`, context, { filename: "worker.js" });
const send = (message) => {
  self.onmessage({ data: { id: 1, ...message } });
  const a = answers.pop();
  if (a?.error) throw new Error(a.error);
  return a?.result;
};
send({ type: "init", types: readFileSync(join(root, "types", "msi.d.ts"), "utf8") });

let failures = 0;
const check = (name, ok, got) => {
  console.log(`${ok ? "ok  " : "FAIL"} ${name}${ok ? "" : `: ${JSON.stringify(got)}`}`);
  if (!ok) ++failures;
};

/// Completes `source` at its "|" in `file`; `others` are the project's other files, sent only when asked for.
function complete(source, { others = {}, trigger, value, skip, project = "a", file = "installer.ts" } = {}) {
  const pos = source.indexOf("|");
  const text = source.slice(0, pos) + source.slice(pos + 1);
  const ask = (files) =>
    send({ type: "complete", project, sources: [file, ...Object.keys(others)], file, files, pos, trigger, value, skip });
  let r = ask({ [file]: text });
  const asked = r.missing;
  for (let i = 0; i < 5 && r.missing.length; ++i) r = ask(Object.fromEntries(r.missing.map((f) => [f, others[f]])));
  // As CodeMirror lists them before anything is typed: by boost, then by name.
  const options = [...r.options].sort((a, b) => b.boost - a.boost || a.label.localeCompare(b.label));
  return { ...r, asked, labels: options.map((o) => o.displayLabel ?? o.label), replaced: text.slice(r.from, r.to), before: text.slice(0, r.from) };
}

const definition = (component, directories = `INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "My App" }`) => `
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "My App", manufacturer: "Me", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { ${directories} },
  features: { Main: { title: "My App" }, Docs: { title: "Docs" } },
  components: { App: { ${component} } },
});
`;

let r = complete(definition(`directory: "INSTALLFOLDER", feature: "Main", |`));
check("the keys of a component", ["file", "files", "registry", "services", "shortcuts"].every((k) => r.labels.includes(k)), r.labels);
check("not the keys it has", !r.labels.includes("directory"), r.labels);
let d = send({ type: "details", name: "classes" });
check("details: the type and the comment", /classes\?/.test(d.signature) && d.documentation.length > 0, d);

r = complete(definition(`|`));
check("required keys first", r.labels[0] === "directory", r.labels.slice(0, 4));

r = complete(definition(`directory: "|"`), { trigger: '"' });
check("directory: the project's own, then the standard ones", r.labels.indexOf("INSTALLFOLDER") < 2 && r.labels.includes("CommonAppDataFolder"), r.labels.slice(0, 4));
r = complete(definition(`directory: "Prog|xyz", feature: "Main"`));
check("a string is replaced whole", r.string && r.replaced === "Progxyz" && r.before.endsWith('"'), r.replaced);
r = complete(definition(`feature: "|"`), { trigger: '"' });
check("feature: the project's features only", r.labels.join() === "Docs,Main", r.labels);
r = complete(definition(`directory: "INSTALLFOLDER", feature: "Main"|`), { trigger: '"' });
check("nothing after a closing quote", r.labels.length === 0, r.labels);
r = complete(definition(`directory: "INSTALLFOLDER", // reg|`));
check("nothing in a comment", r.labels.length === 0, r.labels);
r = complete(definition(`directory: "INSTALLFOLDER", feature: "Main", ser|`).replace(/ser\|[\s\S]*/, "ser|"));
check("in code that is not finished", r.labels.includes("services") && r.replaced === "ser", r.labels);

// Values: what the type of the key allows, before the names in scope; `value` (after a colon) asks for them alone.
const values = (component, more) => complete(definition(component), { value: true, ...more }).labels.join(" ");
let v;
check("value: the features, or a list of them", (v = values(`feature: |`)).startsWith('"Docs" "Main"'), v);
check("value: true and false", (v = values(`permanent: |`)) === "false true", v);
check("value: a list", (v = values(`registry: |`)) === "[ ]", v);
check("value: an object in a list", (v = values(`registry: [|]`)) === "{ }", v);
check("value: nothing for a free text", (v = values(`condition: |`)) === "", v);
check("value: nothing in a comment", (v = values(`// note: |`)) === "", v);
check("value: nothing in a string", (v = values(`condition: "note: |"`)) === "", v);
check("value: nothing for a key", (v = values(`|`)) === "", v);
r = complete(definition(`feature: |`));
check("with the other names, the values first", r.labels[0] === '"Docs"' && r.labels.includes("defineProduct"), r.labels.slice(0, 4));
r = complete(definition(`feature: M|`));
check("a string is found without its quote", r.options.some((o) => o.label === "Main" && o.insert === '"Main"') && r.replaced === "M", r.options.slice(0, 3));
r = complete(`const a: | = 1;`, { value: true });
check("value: nothing for a type", r.labels.length === 0, r.labels);
r = complete(definition(`feature: "Main", |`));
check("the text is as it was after a question for a value", r.labels[0] === "directory", r.labels.slice(0, 4));

// GUIDs: a new one where none is.
const GUID = /^\{[0-9A-F]{8}-[0-9A-F]{4}-4[0-9A-F]{3}-[89AB][0-9A-F]{3}-[0-9A-F]{12}\}$/;
const product = (keys) => `import { defineProduct } from "kompou";\nexport default defineProduct({ product: { ${keys} } });`;
r = complete(product(`upgradeCode: |`), { value: true });
check("GUID: after the colon, in quotes", r.options.length === 1 && GUID.test(r.options[0].label) && r.options[0].insert === `"${r.options[0].label}"`, r.options);
{
  const other = complete(product(`upgradeCode: |`), { value: true }).options[0].label;
  check("GUID: another one each time", other !== r.options[0].label, other);
}
r = complete(product(`upgradeCode: "|"`), { trigger: '"' });
check("GUID: in empty quotes", r.options.length === 1 && GUID.test(r.options[0].label) && r.replaced === "", r);
r = complete(product(`upgradeCode: "{|}"`));
check("GUID: braces that are there are replaced", r.options.length === 1 && r.replaced === "{}", r);
for (const at of ["|{2FA96AF0-60F3-47A9-9B86-62996CE2215B}", "{2FA9|6AF0-60F3-47A9-9B86-62996CE2215B}", "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}|"])
  check(`GUID: "${at}" is kept`, (r = complete(product(`upgradeCode: "${at}"`))).options.length === 0, r.options);
r = complete(product(`upgradeCode: "|`).split("|")[0] + "|");
check("GUID: quotes that are not closed", r.options.length === 1 && r.replaced === "", r);
r = complete(definition(`guid: |`), { value: true });
check("GUID: of a component, or null", r.options.length === 2 && r.labels.includes("null") && r.options.some((o) => GUID.test(o.label)), r.labels);
r = complete(product(`name: "|"`), { trigger: '"' });
check("GUID: not for a name", r.options.length === 0, r.options);

// Paths of files: which folder to list, for the strings that are paths and no others.
const path = (source, more) => complete(source, more).path;
let p = path(definition(`file: "payload/bin/my|old.exe"`));
check("path: file", p?.folder === "payload/bin/" && p.quote === '"' && p.extensions.length === 0, p);
{
  const source = definition(`file: "payload/bin/my|old.exe"`);
  const at = source.indexOf("|");
  check("path: the part after the last / is replaced, to the end of the string", p?.from === at - 2 && p.to === at + 7, [p, at]);
}
const isPath = (name, source, extension, more) => {
  p = path(source, more);
  check(`path: ${name}`, p && p.folder === "" && (extension === undefined || p.extensions.includes(extension)), p);
};
const notPath = (name, source, more) => check(`not a path: ${name}`, !(p = path(source, more)), p);
const top = (more) => `import { defineProduct, importDirectory, importRegFile } from "kompou";\nexport default defineProduct({ ${more} });`;
isPath("files", definition(`files: ["|"]`));
isPath("files, the second", definition(`files: ["a.txt", "|"]`));
isPath("files, an object", definition(`files: [{ source: "|" }]`));
isPath("file, an object", definition(`file: { source: '|' }`));
isPath("a string that is not closed", definition(`file: "|`).split("\n").slice(0, 7).join("\n"));
isPath("icons", top(`icons: { "app.ico": "|" }`), ".ico");
isPath("binaries", top(`binaries: { Data: "|" }`));
isPath("the script of an action", top(`customActions: { Go: { script: "|" } }`), ".ts");
isPath("ui", top(`ui: { dialogs: "folder", bannerBitmap: "|" }`), ".bmp");
isPath("macos.pkg", top(`macos: { pkg: { welcome: "|" } }`), ".html");
isPath("macos.pkg.uninstaller", top(`macos: { pkg: { uninstaller: { script: "|" } } }`));
isPath("macos.dmg", top(`macos: { dmg: { background: "|" } }`));
for (const script of ["preinstall", "postinstall", "preremove", "postremove"]) isPath(`linux.${script}`, top(`linux: { ${script}: "|" }`));
isPath("a cell of a raw table", top(`tables: { Binary: [{ Name: "x", Data: { file: "|" } }] }`));
isPath("importRegFile()", top(`components: { A: { directory: "TARGETDIR", ...importRegFile("|") } }`), ".reg");
p = path(top(`components: importDirectory("|", { directory: "D", feature: "F" }).components`));
check("path: importDirectory() takes a folder", p?.extensions === null, p);
notPath("the file id of a shortcut", definition(`shortcuts: [{ target: { file: "|" } }]`));
notPath("the file of an .ini entry", definition(`iniFiles: [{ file: "|" }]`));
isPath("a cell of a custom table", top(`tables: { Mine: { columns: { Id: "s72*", Data: "v0" }, rows: [{ Id: "a", Data: { file: "|" } }] } }`));
notPath("a name", definition(`file: { source: "a", name: "|" }`));
notPath("a directory", definition(`directory: "|"`));
notPath("a condition", definition(`condition: "|"`));
notPath("the id of an icon", top(`icons: { "|": "a.ico" }`));
notPath("the file of a search", top(`searches: { X: { file: { name: "|", path: "" } } }`));
notPath("a glob", top(`signing: { exclude: ["|"] }`));
notPath("after the string", definition(`file: "a.txt"|`));
notPath("a path with \\\\", definition(`file: "payload\\\\|"`));
check("value: quotes for a path, then an object", (v = values(`file: |`)) === '" " { }', v);
check("value: quotes in a list of files", (v = values(`files: [|]`)) === '" " { }', v);

// What the user turned off (the gear button of the Code pane), and nothing else with it.
r = complete(product(`upgradeCode: |`), { value: true, skip: ["guids"] });
check("GUIDs off: after the colon", r.options.length === 0, r.options);
r = complete(product(`upgradeCode: "|"`), { trigger: '"', skip: ["guids"] });
check("GUIDs off: in empty quotes", r.options.length === 0, r.options);
check("GUIDs off: null is still offered", (v = values(`guid: |`, { skip: ["guids"] })) === "null", v);
r = complete(`{ "product": { "upgradeCode": | } }`, { file: "installer.json", project: "json", value: true, skip: ["guids"] });
check("GUIDs off: .json", r.options.length === 0, r.options);
isPath("with GUIDs off", definition(`file: "|"`), undefined, { skip: ["guids"] });
r = complete(definition(`file: "|"`), { trigger: '"', skip: ["paths"] });
check("paths off: nothing in a path", !r.path && r.options.length === 0, r);
r = complete(definition(`directory: "|"`), { trigger: '"', skip: ["paths", "guids"] });
check("paths and GUIDs off: directory", r.labels.includes("INSTALLFOLDER"), r.labels.slice(0, 4));
r = complete(product(`upgradeCode: |`), { value: true });
check("on again at the next request", r.options.length === 1 && GUID.test(r.options[0].label), r.options);

// Another file of the project: asked for when it is imported, and only then.
const others = { "shared/folders.ts": `export const folders = { dataFolder: 1, logFolder: 2 };`, "unused.ts": `export const x = 1;` };
r = complete(`import { folders } from "./shared/folders";\nfolders.|`, { others, trigger: "." });
check("the names of an imported file", r.labels.join() === "dataFolder,logFolder", r.labels);
check("only imported files are asked for", r.asked.join() === "shared/folders.ts", r.asked);
r = complete(`import { folders } from "./shared/folders";\nfolders.|`, { others: { "shared/folders.ts": `export const folders = { other: 1 };` }, project: "b" });
check("another project starts afresh", r.labels.join() === "other", r.labels);

r = complete(`import { defineCustomAction } from "kompou";\nexport default defineCustomAction((session) => {\n  session.|\n});`, { trigger: "." });
check("the session of a custom action", r.labels.length > 3, r.labels);
r = complete(`doc|`);
check("no names of the browser", !r.labels.includes("document") && r.labels.includes("Math"), r.labels.length);

// JavaScript, as docs/samples/08-plain.js.
const js = { file: "installer.js", project: "js" };
const commonJs = (component) => `const { defineProduct } = require("kompou");
module.exports = defineProduct({
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "My App" } },
  features: { Main: {} },
  components: { App: { ${component} } },
});
`;
r = complete(commonJs(`|`), js);
check(".js: the keys, required first", r.labels[0] === "directory" && r.labels.includes("services"), r.labels.slice(0, 4));
r = complete(commonJs(`feature: "|"`), { ...js, trigger: '"' });
check(".js: the project's features", r.labels.join() === "Main", r.labels);
r = complete(`export const words = [1];\nunknownThing.|`, { ...js, trigger: "." });
check(".js: no guesses where the type is not known", r.labels.length === 0, r.labels);
r = complete(`import { folders } from "./folders.js";\nfolders.|`, { ...js, project: "js2", trigger: ".", others: { "folders.js": `export const folders = { dataFolder: 1 };` } });
check(".js: the names of an imported file", r.labels.join() === "dataFolder", r.labels);

// JSON: the object defineProduct() takes. What is inserted must be JSON.
const json = { file: "installer.json", project: "json" };
const jsonDefinition = (component, more = "") => `{
  "directories": { "INSTALLFOLDER": { "parent": "ProgramFiles64Folder", "name": "My App" } },
  "features": { "Main": { "title": "My App" } },
  "components": { "App": { ${component} } }${more}
}
`;
r = complete(jsonDefinition(`"feature": "Main", "|"`), { ...json, trigger: '"' });
check(".json: the keys in quotes, required first, without those there", r.labels[0] === "directory" && r.labels.includes("files") && !r.labels.includes("feature"), r.labels.slice(0, 4));
check(".json: only the name is replaced", r.replaced === "" && r.before.endsWith('"') && !r.options.some((o) => o.insert), r);
d = send({ type: "details", name: "classes" });
check(".json: details", /classes\?/.test(d?.signature) && d.documentation.length > 0, d);
r = complete(jsonDefinition(`"fi|les": []`), json);
check(".json: a name that has a value", r.replaced === "files" && r.labels.includes("files"), [r.replaced, r.labels]);
r = complete(jsonDefinition(`"fi|`), json);
check(".json: quotes that are not closed", r.labels.includes("files") && r.replaced === "fi", [r.replaced, r.labels]);
r = complete(jsonDefinition(`fi|`), json);
check(".json: a name without quotes gets them", r.options.find((o) => o.label === "files")?.insert === '"files"' && r.replaced === "fi", r);
r = complete(jsonDefinition(`"directory": "|"`), { ...json, trigger: '"' });
check(".json: directory", r.labels.indexOf("INSTALLFOLDER") < 2 && r.labels.includes("CommonAppDataFolder"), r.labels.slice(0, 4));
r = complete(jsonDefinition(`"feature": "Ma|xx"`), json);
check(".json: a string is replaced whole", r.labels.join() === "Main" && r.replaced === "Maxx", r);
r = complete(jsonDefinition(`"feature": |`), json);
check(".json: a value without quotes", r.labels.join() === '"Main",[ ]', r.labels);
r = complete(jsonDefinition(`"permanent": |`), json);
check(".json: true and false", r.labels.join() === "false,true", r.labels);
r = complete(jsonDefinition(`"permanent": t|`), json);
check(".json: true and false while typing", r.labels.join() === "false,true" && r.replaced === "t", r.labels);
r = complete(jsonDefinition(`"condition": |`), json);
check(".json: no names of JavaScript", r.labels.length === 0, r.labels);
r = complete(jsonDefinition(``, `, "customActions": { "Go": { "|" } }`), json);
check(".json: code, which only JSON has", r.labels.includes("code") && r.labels.includes("script"), r.labels);
r = complete(jsonDefinition(``, `, "directories": { "|" }`), json);
check(".json: no empty names", r.labels.every((l) => l), r.labels);
r = complete(`{ "|" }`, json);
check(".json: the keys of a definition", r.labels[0] === "product" && r.labels.includes("components"), r.labels.slice(0, 3));
r = complete(`{|`, json);
check(".json: a file just begun", r.labels[0] === "product", r.labels.slice(0, 3));
r = complete(`import { defineCustomAction } from "kompou";\nexport default defineProduct({ customActions: { Go: { | } } });`.replace("defineCustomAction", "defineProduct"), { project: "ts2" });
check(".ts has no code", r.labels.includes("script") && !r.labels.includes("code"), r.labels);

isPath(".json: file", jsonDefinition(`"file": "|"`), undefined, json);
isPath(".json: icons", `{ "icons": { "app.ico": "|" } }`, ".ico", json);
r = complete(`{ "product": { "upgradeCode": | } }`, { ...json, value: true });
check(".json: a new GUID", r.options.length === 1 && r.options[0].insert === JSON.stringify(r.options[0].label) && GUID.test(r.options[0].label), r.options);
r = complete(`{ "product": { "upgradeCode": "|" } }`, { ...json, trigger: '"' });
check(".json: a new GUID in quotes", r.options.length === 1 && GUID.test(r.options[0].label) && r.before.endsWith('"') && r.replaced === "", r);
p = path(jsonDefinition(`"file": "payload/|x"`), json);
check(".json: the place in the file", p?.folder === "payload/" && jsonDefinition(`"file": "payload/x"`).slice(p.from, p.to) === "x", p);
notPath(".json: a name", jsonDefinition(`"|": 1`), json);
isPath(".js: file", commonJs(`file: "|"`), undefined, js);

if (failures) {
  console.error(`completion: ${failures} check(s) failed`);
  process.exit(1);
}
console.log("completion: all checks passed");
