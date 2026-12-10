// Draws the logo SVGs as PNG files, for places that take no SVG (the GitHub social preview,
// slides, chat avatars):
//
//   node tools/make-logo-png.mjs                       docs/images/logo/png/*.png
//   node tools/make-logo-png.mjs --page sheet.html --out sheet.png --width 1200 --height 800
//
// Microsoft Edge in headless mode draws each SVG at its own size times the scale (2 and 4) with
// anti-aliasing, on a transparent background (the banner has its own), and the PNG comes back
// over the DevTools protocol. Edge draws the strokes of the wordmark as smooth curves at any
// scale, so take the PNG of the size you need instead of scaling a small one up.
// Needs Node 22 or later (WebSocket) and Edge; set MSEDGE to msedge.exe if it is not in the
// usual place. --page draws any HTML page (a review sheet) at --width x --height CSS px.
import { spawn } from "node:child_process";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { setTimeout as sleep } from "node:timers/promises";
import { tmpdir } from "node:os";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const logo = join(root, "docs", "images", "logo");

// The PNG files: SVG, scales.
const EXPORTS = [
  ["kompou-logo.svg", [2, 4]],
  ["kompou-logo-dark.svg", [2, 4]],
  ["kompou-banner.svg", [1, 2]],
  ["kompou-badge.svg", [2, 4]],
  ["kompou-emblem.svg", [2, 4]],
  ["kompou-icon.svg", [1]],
];

const edge = [
  process.env.MSEDGE,
  "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe",
  "C:/Program Files/Microsoft/Edge/Application/msedge.exe",
].find((p) => p && existsSync(p));
if (!edge) throw new Error("make-logo-png: msedge.exe not found; set MSEDGE");

function args() {
  const a = process.argv.slice(2);
  const o = {};
  for (let i = 0; i < a.length; i++) {
    const k = a[i];
    if (!k.startsWith("--")) throw new Error(`make-logo-png: unexpected argument '${k}'`);
    o[k.slice(2)] = a[++i];
  }
  return o;
}

// One DevTools session on the page target; send() returns each command's result.
async function session(port) {
  const targets = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
  const target = targets.find((t) => t.type === "page");
  if (!target) throw new Error("make-logo-png: no page in Edge");
  const ws = new WebSocket(target.webSocketDebuggerUrl);
  await new Promise((ok, fail) => ((ws.onopen = ok), (ws.onerror = fail)));
  let next = 1;
  const waiting = new Map();
  ws.onmessage = (e) => {
    const msg = JSON.parse(e.data);
    if (msg.id && waiting.has(msg.id)) {
      waiting.get(msg.id)(msg);
      waiting.delete(msg.id);
    }
  };
  const send = (method, params = {}) =>
    new Promise((ok, fail) => {
      const id = next++;
      waiting.set(id, (msg) => (msg.error ? fail(new Error(`${method}: ${msg.error.message}`)) : ok(msg.result)));
      ws.send(JSON.stringify({ id, method, params }));
    });
  return { send, close: () => ws.close() };
}

// Loads `url` at width x height CSS px and returns a PNG drawn at `scale` device px per CSS px.
async function capture(s, url, width, height, scale) {
  await s.send("Emulation.setDeviceMetricsOverride", { width, height, deviceScaleFactor: scale, mobile: false });
  await s.send("Emulation.setDefaultBackgroundColorOverride", { color: { r: 0, g: 0, b: 0, a: 0 } });
  await s.send("Page.navigate", { url });
  // Wait until the page and its images are loaded and decoded.
  for (let i = 0; ; i++) {
    const { result } = await s.send("Runtime.evaluate", {
      expression: "document.readyState === 'complete' && [...document.images].every((i) => i.complete)",
      returnByValue: true,
    });
    if (result.value) break;
    if (i > 100) throw new Error(`make-logo-png: ${url} did not load`);
    await sleep(50);
  }
  await sleep(100);
  const { data } = await s.send("Page.captureScreenshot", {
    format: "png",
    clip: { x: 0, y: 0, width, height, scale: 1 },
    captureBeyondViewport: true,
  });
  return Buffer.from(data, "base64");
}

// The size an SVG declares (its width and height attributes).
function svgSize(file) {
  const head = readFileSync(file, "utf8").slice(0, 400);
  const w = /\swidth="([\d.]+)"/.exec(head), h = /\sheight="([\d.]+)"/.exec(head);
  if (!w || !h) throw new Error(`make-logo-png: ${file} has no width and height`);
  return [Math.ceil(+w[1]), Math.ceil(+h[1])];
}

const opts = args();
const tmp = mkdtempSync(join(tmpdir(), "kompou-png-"));
const profile = join(tmp, "profile");
const browser = spawn(
  edge,
  // No crash reporter: its process outlives the browser and keeps the profile folder locked.
  ["--headless", "--disable-gpu", "--no-first-run", "--disable-crash-reporter", "--disable-breakpad",
   "--hide-scrollbars", `--user-data-dir=${profile}`, "--remote-debugging-port=0", "about:blank"],
  { stdio: "ignore" },
);
const exited = new Promise((ok) => browser.once("exit", ok));
let s;
try {
  const portFile = join(profile, "DevToolsActivePort");
  for (let i = 0; !existsSync(portFile); i++) {
    if (i > 300) throw new Error("make-logo-png: Edge did not start");
    await sleep(100);
  }
  await sleep(100); // the file is written in two lines; let it finish
  const port = readFileSync(portFile, "utf8").split("\n")[0].trim();
  s = await session(port);
  if (opts.page) {
    const png = await capture(s, pathToFileURL(resolve(opts.page)).href, +(opts.width ?? 1200), +(opts.height ?? 800), +(opts.scale ?? 1));
    writeFileSync(opts.out ?? "page.png", png);
    console.log(`wrote ${opts.out ?? "page.png"}`);
  } else {
    const outDir = join(logo, "png");
    mkdirSync(outDir, { recursive: true });
    for (const [svg, scales] of EXPORTS) {
      const [w, h] = svgSize(join(logo, svg));
      // A page with only the image, at its own size: the SVG is drawn by the page, not scaled as a bitmap.
      const page = join(tmp, "page.html");
      writeFileSync(page, `<!DOCTYPE html><html><body style="margin:0"><img src="${pathToFileURL(join(logo, svg)).href}" width="${w}" height="${h}" style="display:block"></body></html>`);
      for (const k of scales) {
        const name = svg.replace(/\.svg$/, k === 1 ? ".png" : `@${k}x.png`);
        writeFileSync(join(outDir, name), await capture(s, pathToFileURL(page).href, w, h, k));
        console.log(`wrote docs/images/logo/png/${name} (${w * k} x ${h * k})`);
      }
    }
  }
} finally {
  try {
    s?.close();
  } catch {}
  browser.kill();
  await Promise.race([exited, sleep(5000)]);
  // Edge's processes release the profile a few seconds after the browser exits.
  for (let i = 0; ; i++) {
    try {
      rmSync(tmp, { recursive: true, force: true });
      break;
    } catch (e) {
      if (i >= 40) {
        console.warn(`make-logo-png: could not remove ${tmp}: ${e.message}`);
        break;
      }
      await sleep(500);
    }
  }
}
