// Regenerates src/res/kompou.ico, the icon of kompou.exe and kompou-gui.exe, from the logo SVGs.
//
//   node tools/make-icon.mjs
//
// docs/images/logo/kompou-icon-small.svg is used up to 32 px and kompou-icon.svg above that
// (see docs/images/logo/gen-logo.mjs). Microsoft Edge in headless mode draws each size on a
// canvas and the page packs the PNGs into the .ico; the result comes back over the DevTools
// protocol, so nothing beyond Node (22 or later, for WebSocket) and Edge is needed.
// Set MSEDGE to the path of msedge.exe if it is not in the usual place.
import { spawn } from "node:child_process";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { setTimeout as sleep } from "node:timers/promises";
import { tmpdir } from "node:os";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const logo = join(root, "docs", "images", "logo");
const out = join(root, "src", "res", "kompou.ico");

const SIZES = [16, 20, 24, 32, 40, 48, 64, 256];
const SMALL_MAX = 32;

const edge = [
  process.env.MSEDGE,
  "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe",
  "C:/Program Files/Microsoft/Edge/Application/msedge.exe",
].find((p) => p && existsSync(p));
if (!edge) throw new Error("make-icon: msedge.exe not found; set MSEDGE");

const dataUrl = (file) => "data:image/svg+xml;base64," + readFileSync(join(logo, file)).toString("base64");

// The page draws every size and builds the .ico (PNG-compressed entries, Windows Vista and
// later); window.ico resolves to it in base64.
const page = `<!DOCTYPE html><html><body><script>
window.ico = (async () => {
  const sizes = ${JSON.stringify(SIZES)};
  const load = async (src) => { const i = new Image(); i.src = src; await i.decode(); return i; };
  const small = await load(${JSON.stringify(dataUrl("kompou-icon-small.svg"))});
  const large = await load(${JSON.stringify(dataUrl("kompou-icon.svg"))});
  const pngs = [];
  for (const s of sizes) {
    const c = document.createElement("canvas");
    c.width = c.height = s;
    const g = c.getContext("2d");
    g.imageSmoothingQuality = "high";
    g.drawImage(s <= ${SMALL_MAX} ? small : large, 0, 0, s, s);
    const blob = await new Promise((r) => c.toBlob(r, "image/png"));
    pngs.push(new Uint8Array(await blob.arrayBuffer()));
  }
  const head = 6 + 16 * sizes.length;
  const total = head + pngs.reduce((n, p) => n + p.length, 0);
  const ico = new Uint8Array(total);
  const v = new DataView(ico.buffer);
  v.setUint16(2, 1, true);              // type: icon
  v.setUint16(4, sizes.length, true);
  let offset = head;
  sizes.forEach((s, i) => {
    const e = 6 + 16 * i;
    v.setUint8(e, s >= 256 ? 0 : s);    // 0 means 256
    v.setUint8(e + 1, s >= 256 ? 0 : s);
    v.setUint16(e + 4, 1, true);        // planes
    v.setUint16(e + 6, 32, true);       // bits per pixel
    v.setUint32(e + 8, pngs[i].length, true);
    v.setUint32(e + 12, offset, true);
    ico.set(pngs[i], offset);
    offset += pngs[i].length;
  });
  let bin = "";
  for (const b of ico) bin += String.fromCharCode(b);
  return btoa(bin);
})();
</script></body></html>`;

// Sends one DevTools protocol command and returns its reply.
async function cdp(wsUrl, method, params = {}) {
  const ws = new WebSocket(wsUrl);
  await new Promise((ok, fail) => ((ws.onopen = ok), (ws.onerror = fail)));
  const reply = new Promise((ok) => (ws.onmessage = (e) => ok(JSON.parse(e.data))));
  ws.send(JSON.stringify({ id: 1, method, params }));
  const msg = await reply;
  ws.close();
  return msg;
}

// Waits for Edge to write its DevTools port into the profile.
async function devtoolsPort(profile) {
  const portFile = join(profile, "DevToolsActivePort");
  for (let i = 0; !existsSync(portFile); i++) {
    if (i > 300) throw new Error("make-icon: Edge did not start");
    await sleep(100);
  }
  await sleep(100); // the file is written in two lines; let it finish
  return readFileSync(portFile, "utf8").split("\n")[0].trim();
}

async function renderIco(port) {
  const targets = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
  const target = targets.find((t) => t.type === "page");
  if (!target) throw new Error("make-icon: no page in Edge");
  const msg = await cdp(target.webSocketDebuggerUrl, "Runtime.evaluate", {
    expression: "window.ico",
    awaitPromise: true,
    returnByValue: true,
  });
  const value = msg.result?.result?.value;
  if (typeof value !== "string") throw new Error("make-icon: " + JSON.stringify(msg.result ?? msg.error));
  return Buffer.from(value, "base64");
}

// Browser.close lets Edge end all its processes, so the profile folder can be deleted.
async function closeEdge(port) {
  const { webSocketDebuggerUrl } = await (await fetch(`http://127.0.0.1:${port}/json/version`)).json();
  await cdp(webSocketDebuggerUrl, "Browser.close");
}

const tmp = mkdtempSync(join(tmpdir(), "kompou-icon-"));
const html = join(tmp, "icon.html");
const profile = join(tmp, "profile");
writeFileSync(html, page);
const browser = spawn(
  edge,
  // No crash reporter: its process outlives the browser and keeps the profile folder locked.
  ["--headless", "--disable-gpu", "--no-first-run", "--disable-crash-reporter", "--disable-breakpad",
   `--user-data-dir=${profile}`, "--remote-debugging-port=0", pathToFileURL(html).href],
  { stdio: "ignore" },
);
const exited = new Promise((ok) => browser.once("exit", ok));
let port;
try {
  port = await devtoolsPort(profile);
  const ico = await renderIco(port);
  mkdirSync(dirname(out), { recursive: true });
  writeFileSync(out, ico);
  console.log(`wrote ${out} (${SIZES.join(", ")} px)`);
} finally {
  try {
    if (port) await closeEdge(port);
  } catch {
    // fall through to kill()
  }
  await Promise.race([exited, sleep(5000)]);
  browser.kill();
  // Edge's processes release the profile a few seconds after the browser exits.
  for (let i = 0; ; i++) {
    try {
      rmSync(tmp, { recursive: true, force: true });
      break;
    } catch (e) {
      if (i >= 40) {
        console.warn(`make-icon: could not remove ${tmp}: ${e.message}`);
        break;
      }
      await sleep(500);
    }
  }
}
