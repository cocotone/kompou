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
const context = vm.createContext({ self, console });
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

/// Completes `source` at its "|" in installer.ts; `others` are the project's other files, sent only when asked for.
function complete(source, { others = {}, trigger, project = "a" } = {}) {
  const pos = source.indexOf("|");
  const text = source.slice(0, pos) + source.slice(pos + 1);
  const ask = (files) =>
    send({ type: "complete", project, sources: ["installer.ts", ...Object.keys(others)], file: "installer.ts", files, pos, trigger });
  let r = ask({ "installer.ts": text });
  const asked = r.missing;
  for (let i = 0; i < 5 && r.missing.length; ++i) r = ask(Object.fromEntries(r.missing.map((f) => [f, others[f]])));
  // As CodeMirror lists them before anything is typed: by boost, then by name.
  const options = [...r.options].sort((a, b) => b.boost - a.boost || a.label.localeCompare(b.label));
  return { ...r, asked, labels: options.map((o) => o.label), replaced: text.slice(r.from, r.to), before: text.slice(0, r.from) };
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

if (failures) {
  console.error(`completion: ${failures} check(s) failed`);
  process.exit(1);
}
console.log("completion: all checks passed");
