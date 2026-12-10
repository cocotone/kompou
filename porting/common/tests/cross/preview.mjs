// `kompou preview` across OSes: the dialogs of the same packages
// drawn by Windows' kompou.exe (GDI, WIC) and by a porting kompou (the font width tables, the layer's PNG writer) must
// be the same SVG. Text positions and line breaks come from the measured advances, so a difference in a table shows
// as a moved or re-wrapped <text>.
//
//   node preview.mjs run --kompou <kompou> --packages <dir> --out <dir> [--dpi 96,144]
//       previews every <dir>/*.msi at each DPI into <out>/<stem>@<dpi>/ (packages without dialogs are skipped)
//   node preview.mjs compare <expected dir> <actual dir>
//       compares the SVGs of two such directories. An embedded PNG is compared by its pixels (the PNG bytes of WIC
//       and of the layer differ: another deflate); other images by their bytes.
import { spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import { existsSync, mkdirSync, readdirSync, readFileSync, statSync } from "node:fs";
import { basename, join } from "node:path";
import { inflateSync } from "node:zlib";

function usage() {
  console.error("usage: node preview.mjs run --kompou <kompou> --packages <dir> --out <dir> [--dpi 96,144]\n" +
                "       node preview.mjs compare <expected dir> <actual dir>");
  process.exit(2);
}

/// The pixels of an 8-bit RGB / RGBA PNG (no interlace) as "png:<width>x<height>:<sha256 of RGB rows>", or null.
function pngPixels(bytes) {
  if (bytes.length < 8 || bytes.readUInt32BE(0) !== 0x89504e47) return null;
  let at = 8, width = 0, height = 0, channels = 0;
  const idat = [];
  while (at + 12 <= bytes.length) {
    const length = bytes.readUInt32BE(at), type = bytes.toString("latin1", at + 4, at + 8);
    const data = bytes.subarray(at + 8, at + 8 + length);
    if (type === "IHDR") {
      width = data.readUInt32BE(0);
      height = data.readUInt32BE(4);
      const depth = data[8], color = data[9], interlace = data[12];
      if (depth !== 8 || interlace !== 0 || (color !== 2 && color !== 6)) return null;
      channels = color === 2 ? 3 : 4;
    } else if (type === "IDAT") {
      idat.push(data);
    }
    at += 12 + length;
  }
  if (!channels) return null;
  const raw = inflateSync(Buffer.concat(idat));
  const stride = width * channels;
  if (raw.length !== (stride + 1) * height) return null;
  const cur = Buffer.alloc(stride), prev = Buffer.alloc(stride), rgb = Buffer.alloc(width * 3 * height);
  for (let y = 0; y < height; y++) {
    const filter = raw[y * (stride + 1)];
    for (let i = 0; i < stride; i++) {
      const x = raw[y * (stride + 1) + 1 + i];
      const a = i >= channels ? cur[i - channels] : 0, b = prev[i], c = i >= channels ? prev[i - channels] : 0;
      let p;
      if (filter === 0) p = 0;
      else if (filter === 1) p = a;
      else if (filter === 2) p = b;
      else if (filter === 3) p = (a + b) >> 1;
      else if (filter === 4) {
        const q = a + b - c, pa = Math.abs(q - a), pb = Math.abs(q - b), pc = Math.abs(q - c);
        p = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
      } else return null;
      cur[i] = (x + p) & 0xff;
    }
    for (let px = 0; px < width; px++)
      cur.copy(rgb, (y * width + px) * 3, px * channels, px * channels + 3);  // alpha left out (opaque images)
    cur.copy(prev);
  }
  return `png:${width}x${height}:${createHash("sha256").update(rgb).digest("hex")}`;
}

/// The SVG with each data URI replaced by what it shows.
function normalize(svg) {
  return svg.replace(/data:image\/([a-z]+);base64,([A-Za-z0-9+/=]+)/g, (_, kind, b64) => {
    const bytes = Buffer.from(b64, "base64");
    return (kind === "png" && pngPixels(bytes)) || `${kind}:${createHash("sha256").update(bytes).digest("hex")}`;
  });
}

function run(args) {
  const opt = { dpi: "96,144" };
  for (let i = 0; i < args.length; i += 2) {
    const key = args[i].replace(/^--/, "");
    if (!["kompou", "packages", "out", "dpi"].includes(key) || i + 1 >= args.length) usage();
    opt[key] = args[i + 1];
  }
  if (!opt.kompou || !opt.packages || !opt.out) usage();
  let failed = 0, previewed = 0;
  for (const name of readdirSync(opt.packages).filter((f) => f.endsWith(".msi")).sort()) {
    for (const dpi of opt.dpi.split(",")) {
      const out = join(opt.out, `${basename(name, ".msi")}@${dpi}`);
      mkdirSync(out, { recursive: true });
      const r = spawnSync(opt.kompou, ["preview", join(opt.packages, name), "-o", out, "--dpi", dpi], { encoding: "utf8" });
      const text = `${r.stdout ?? ""}${r.stderr ?? ""}`;
      if (r.status === 0) previewed++;
      else if (/KOMPOU7001/.test(text)) break;  // no dialogs
      else {
        console.log(`FAILED  ${name} at ${dpi} DPI (exit ${r.status})\n${text}`);
        failed++;
      }
    }
  }
  console.log(`${previewed} previews, ${failed} failed`);
  process.exit(failed ? 1 : 0);
}

function compare(expected, actual) {
  let compared = 0, differing = 0;
  for (const dir of readdirSync(expected).sort()) {
    if (!statSync(join(expected, dir)).isDirectory()) continue;
    for (const file of readdirSync(join(expected, dir)).filter((f) => f.endsWith(".svg")).sort()) {
      const a = join(expected, dir, file), b = join(actual, dir, file);
      compared++;
      if (!existsSync(b)) {
        console.log(`MISSING  ${dir}/${file}`);
        differing++;
        continue;
      }
      const x = normalize(readFileSync(a, "utf8")).split("\n"), y = normalize(readFileSync(b, "utf8")).split("\n");
      const at = x.findIndex((line, i) => line !== y[i]);
      if (at < 0 && x.length === y.length) continue;
      differing++;
      const line = at < 0 ? Math.min(x.length, y.length) : at;
      console.log(`DIFFERS  ${dir}/${file} at line ${line + 1}\n  expected: ${(x[line] ?? "(end)").slice(0, 300)}\n` +
                  `  actual:   ${(y[line] ?? "(end)").slice(0, 300)}`);
    }
  }
  console.log(`${compared} SVGs compared, ${differing} differ`);
  process.exit(differing || !compared ? 1 : 0);
}

const [mode, ...rest] = process.argv.slice(2);
if (mode === "run") run(rest);
else if (mode === "compare" && rest.length === 2) compare(rest[0], rest[1]);
else usage();
