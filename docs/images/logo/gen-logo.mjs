// Generates the Kompou logo SVGs in this directory.
//
//   node docs/images/logo/gen-logo.mjs [outdir]
//
// The logo follows Microsoft's Fluent design guidance for Windows 11
// (https://learn.microsoft.com/windows/apps/design/):
//
// - Wordmark: "Kompou" in Inter SemiBold (SIL Open Font License; the outlines are in
//   wordmark.json, made by outline-font.py), a neutral grotesque close to Segoe UI, set a
//   little tighter than text. The two o's are the accent: the boxes of the word (Kompou is
//   梱包, packing). The wordmark is outlines, so the logo does not depend on an installed
//   font; only the taglines are <text> (sentence case, no letter spacing).
// - Icon (app-icon-design): one literal metaphor, a package box, drawn
//   straight-on on a 48-unit grid with 2-unit outer and 1-unit inner corners. No
//   letters, no plate: the box is the silhouette. Two layers (lid over body), a
//   drop shadow that separates them, gradients at 120 degrees with one step each.
//   The blues are chosen so that the box body and lid (most of the icon) pass 3:1
//   contrast on both the light and the dark taskbar.
// - A separate small icon on a 16-unit grid, pixel-fitted, for 16-32 px, with
//   the same tape cut and label reduced to whole pixels.
//
// Outputs: kompou-logo.svg, kompou-logo-dark.svg, kompou-badge.svg, kompou-banner.svg,
//          kompou-emblem.svg, kompou-icon.svg, kompou-icon-small.svg
// tools/make-icon.mjs turns the two icon SVGs into src/res/kompou.ico.
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

const out = process.argv[2] ?? dirname(fileURLToPath(import.meta.url));

// Brand blue ramp around racing blue (#1A47B8), and neutrals close to the Fluent text colours.
const BLUE = {
  10: "#E8EEFD",
  20: "#C9D6F7",
  40: "#5F84E6",
  50: "#4A74E4",
  60: "#3361D8",
  70: "#1A47B8", // racing blue
  80: "#14398F",
};
const INK = "#1B1B1B";        // ~TextFillColorPrimary (light)
const INK_2 = "#5C5C5C";      // ~TextFillColorSecondary (light)
const WHITE = "#FFFFFF";
const WHITE_2 = "#C8C8C8";    // ~TextFillColorSecondary (dark)
const FONT = "'Segoe UI Variable Text', 'Segoe UI', 'Helvetica Neue', Arial, sans-serif";
const TAGLINE = "Windows Installer packages from TypeScript";

const r = (n) => Math.round(n * 100) / 100;

function file(name, w, h, title, defs, body) {
  const lines = (s) =>
    s
      .trim()
      .split("\n")
      .map((l) => "  " + l.trim())
      .filter((l) => l.trim())
      .join("\n");
  const svg =
    `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${w} ${h}" width="${w}" height="${h}">\n` +
    `  <title>${title}</title>\n` +
    (defs ? `  <defs>\n${lines(defs).replace(/^/gm, "  ")}\n  </defs>\n` : "") +
    lines(body) +
    `\n</svg>\n`;
  writeFileSync(join(out, name), svg);
}

// ---------------------------------------------------------------- wordmark
// The letters of wordmark.json (Inter SemiBold, see outline-font.py) in local units: the
// x-height is 60 (40..100) with the baseline at y=100, like the rest of this file.
const WM = JSON.parse(readFileSync(join(dirname(fileURLToPath(import.meta.url)), "wordmark.json"), "utf8"));
const FS = 60 / WM.metrics.xHeight;   // font units -> local units
// Letter spacing for display size: Inter is spaced for text, so a logo sets it a little tighter.
const TRACK = -14;                    // font units between all letters
const KERN = { Ko: -28 };             // and between these pairs
// The accent colour: the two o's, the boxes of the word (Kompou is 梱包, packing).
const ACCENT_AT = new Set([1, 4]);

// Returns { svg, w } for the wordmark at its natural size (baseline 100), from the left edge of
// the K to the right edge of the u.
function word(ink, accent) {
  const L = WM.letters;
  let x = -L[0].bounds[0];            // in font units
  const parts = [];
  const accentParts = [];
  L.forEach((l, i) => {
    if (i > 0) x += TRACK + (KERN[L[i - 1].ch + l.ch] ?? 0);
    const t = `translate(${r(x * FS)} 100) scale(${+FS.toFixed(6)} ${-FS.toFixed(6)})`;
    (ACCENT_AT.has(i) ? accentParts : parts).push(`<path transform="${t}" d="${l.d}"/>`);
    if (i < L.length - 1) x += l.advance;
  });
  const w = (x + L[L.length - 1].bounds[2]) * FS;
  const svg = `<g fill="${ink}">${parts.join("")}</g><g fill="${accent}">${accentParts.join("")}</g>`;
  return { svg, w };
}
const WORD_TOP = 100 - WM.metrics.capHeight * FS;                                       // the top of the K
const WORD_BOTTOM = 100 - Math.min(...WM.letters.map((l) => l.bounds[1])) * FS;         // the foot of the p

// Places the wordmark so that its x-height (40..100) maps to [y, y + xh].
function placeWord(w, x, y, xh) {
  const s = xh / 60;
  return `<g transform="translate(${r(x)} ${r(y - 40 * s)}) scale(${+s.toFixed(5)})">${w.svg}</g>`;
}

// -------------------------------------------------------------------- icon
// 48-unit grid. Body and lid with 2-unit outer corners, the tape with 1-unit corners.
function iconDefs(id) {
  return `
    <linearGradient id="${id}-body" x1="0" y1="0" x2="1" y2="1" gradientTransform="rotate(-15 .5 .5)">
      <stop offset="0" stop-color="${BLUE[50]}"/><stop offset="1" stop-color="${BLUE[60]}"/>
    </linearGradient>
    <linearGradient id="${id}-lid" x1="0" y1="0" x2="1" y2="1" gradientTransform="rotate(-15 .5 .5)">
      <stop offset="0" stop-color="${BLUE[40]}"/><stop offset="1" stop-color="${BLUE[50]}"/>
    </linearGradient>
    <linearGradient id="${id}-tape" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0" stop-color="${BLUE[10]}"/><stop offset="1" stop-color="${BLUE[20]}"/>
    </linearGradient>
    <filter id="${id}-shadow" x="-10%" y="-20%" width="120%" height="160%">
      <feDropShadow dx="0" dy="0.5" stdDeviation="0.6" flood-color="${BLUE[80]}" flood-opacity="0.45"/>
    </filter>
    <filter id="${id}-ground" x="-20%" y="-20%" width="140%" height="160%">
      <feDropShadow dx="0" dy="0.75" stdDeviation="0.75" flood-color="#000" flood-opacity="0.22"/>
    </filter>
  `;
}

// The tape ends on the front with a cut at the old logo's 14 degree slant.
const TAPE_LEAN = -6 * Math.tan((14 * Math.PI) / 180);

// The box in 48-unit coordinates.
function iconBody(id) {
  return `
    <g filter="url(#${id}-ground)">
      <rect x="6" y="15" width="36" height="27" rx="2" fill="url(#${id}-body)"/>
      <path d="M21,15 H27 V${r(25 + TAPE_LEAN)} L21,25 Z" fill="url(#${id}-tape)"/>
      <rect x="29" y="31" width="9" height="7" rx="1" fill="${BLUE[10]}"/>
      <rect x="31" y="33" width="5" height="1" rx="0.5" fill="${BLUE[50]}"/>
      <rect x="31" y="35" width="3" height="1" rx="0.5" fill="${BLUE[50]}"/>
      <g filter="url(#${id}-shadow)">
        <rect x="5" y="8" width="38" height="10" rx="2" fill="url(#${id}-lid)"/>
        <rect x="21" y="8" width="6" height="10" fill="url(#${id}-tape)"/>
      </g>
    </g>
  `;
}

// The icon at `size` px with its top-left at (x, y).
function placeIcon(id, x, y, size) {
  return `<g transform="translate(${r(x)} ${r(y)}) scale(${+(size / 48).toFixed(5)})">${iconBody(id)}</g>`;
}

// 16-unit grid, pixel-fitted, for 16-32 px: flat colours, no shadows; a darker
// line under the lid stands in for its shadow. The slanted end of the tape is a
// one-pixel step (the left column is longer, as in the large icon), and the
// label is a 3x2 block without its lines.
function smallIcon() {
  return `
    <rect x="2" y="5" width="12" height="9" rx="1" fill="${BLUE[60]}"/>
    <rect x="7" y="5" width="1" height="5" fill="${BLUE[20]}"/>
    <rect x="8" y="5" width="1" height="4" fill="${BLUE[20]}"/>
    <rect x="10" y="10" width="3" height="2" fill="${BLUE[10]}"/>
    <rect x="2" y="7" width="12" height="1" fill="${BLUE[80]}" fill-opacity="0.45"/>
    <rect x="1" y="2" width="14" height="5" rx="1" fill="${BLUE[40]}"/>
    <rect x="7" y="2" width="2" height="5" fill="${BLUE[10]}"/>
  `;
}

file("kompou-icon.svg", 512, 512, "Kompou icon", iconDefs("i"), placeIcon("i", 0, 0, 512));
file("kompou-icon-small.svg", 512, 512, "Kompou icon, 16-32 px", "", `<g transform="scale(32)">${smallIcon()}</g>`);

// ---------------------------------------------------------------- lockups
// Horizontal: icon, then the wordmark with the tagline under it. The box's bottom
// sits on the baseline of the last line (the wordmark, or the tagline when there
// is one), and the box is `grow` times as tall as the text block, so it rises
// above the k.
// Without a tagline the box spans less, so it grows more (the badge).
// The tagline's baseline under the wordmark's, in x-heights: it clears the p's descender.
const TAG_GAP = 0.86;

function horizontal(ink, accent, sub, { tagline = true, xh = 60, pad = 8, grow = tagline ? 1.1 : 1.3 } = {}) {
  const w = word(ink, accent);
  const s = xh / 60;
  const wordTop = WORD_TOP * s;                 // above the x-height
  const tagSize = r(xh * 0.3);
  const textH = (40 - WORD_TOP) * s + xh + (tagline ? r(xh * TAG_GAP) : 0); // top of the k .. last baseline
  const boxH = textH * grow;
  const textTop = pad + (boxH - textH);         // top of the k
  const xTop = textTop + (40 - WORD_TOP) * s;   // x-height top
  const base = xTop + xh;
  const tagBase = base + r(xh * TAG_GAP);
  const blockBottom = tagline ? tagBase + tagSize * 0.25 : base + ((WORD_BOTTOM - 100) * s); // with descenders
  const lastBase = tagline ? tagBase : base;
  // Box: lid top at 8/48, body bottom at 42/48 (the ground shadow falls below it).
  const iconSize = r((boxH * 48) / 34);
  const iconY = r(lastBase - (iconSize * 42) / 48);
  const iconX = pad - iconSize * (5 / 48);      // the lid starts at 5/48: align it to the margin
  const wordX = pad + iconSize * (43 / 48) - iconSize * (5 / 48) + xh * 0.4;
  const tagW = tagline ? TAGLINE.length * tagSize * 0.5 : 0; // Segoe UI averages ~0.5 em here
  const W = Math.ceil(wordX + Math.max(w.w * s, tagW) + pad);
  const Hh = Math.ceil(Math.max(blockBottom, iconY + iconSize * (42.75 / 48)) + pad);
  const body =
    placeIcon("l", iconX, iconY, iconSize) +
    "\n" +
    placeWord(w, wordX, xTop, xh) +
    (tagline
      ? `\n<text x="${r(wordX + 1)}" y="${r(tagBase)}" fill="${sub}" font-family="${FONT}" font-size="${tagSize}">${TAGLINE}</text>`
      : "");
  return { W, H: Hh, body, wordTop };
}

{
  const l = horizontal(INK, BLUE[70], INK_2);
  file("kompou-logo.svg", l.W, l.H, "Kompou", iconDefs("l"), l.body);
}
{
  const l = horizontal(WHITE, BLUE[40], WHITE_2);
  file("kompou-logo-dark.svg", l.W, l.H, "Kompou", iconDefs("l"), l.body);
}

// Badge: icon and wordmark on a Fluent card (light), for "built with Kompou".
{
  const inner = horizontal(INK, BLUE[70], INK_2, { tagline: false, xh: 36, pad: 0 });
  const padX = 20, padY = 16;
  const W = inner.W + padX * 2;
  const Hh = inner.H + padY * 2;
  const body = `
    <rect x="0.5" y="0.5" width="${W - 1}" height="${Hh - 1}" rx="8" fill="#FBFBFB" stroke="#000" stroke-opacity="0.08"/>
    <g transform="translate(${padX} ${padY})">${inner.body}</g>
  `;
  file("kompou-badge.svg", W, Hh, "Kompou badge", iconDefs("l"), body);
}

// Banner (README header): a dark base with a soft accent bloom, as on Windows 11,
// self-backed so that it reads the same in light and dark viewers.
{
  const W = 1280, Hh = 320;
  const inner = horizontal(WHITE, BLUE[40], WHITE_2, { xh: 78, pad: 0 });
  const x = 104;
  const y = Math.round((Hh - inner.H) / 2);
  const defs = `
    <radialGradient id="bloom" cx="1040" cy="40" r="620" gradientUnits="userSpaceOnUse">
      <stop offset="0" stop-color="${BLUE[60]}" stop-opacity="0.55"/>
      <stop offset="0.45" stop-color="${BLUE[70]}" stop-opacity="0.22"/>
      <stop offset="1" stop-color="${BLUE[70]}" stop-opacity="0"/>
    </radialGradient>
    <radialGradient id="bloom2" cx="1180" cy="360" r="380" gradientUnits="userSpaceOnUse">
      <stop offset="0" stop-color="${BLUE[40]}" stop-opacity="0.25"/>
      <stop offset="1" stop-color="${BLUE[40]}" stop-opacity="0"/>
    </radialGradient>
    ${iconDefs("l")}
  `;
  const body = `
    <rect width="${W}" height="${Hh}" rx="8" fill="#1C1C1C"/>
    <rect width="${W}" height="${Hh}" rx="8" fill="url(#bloom)"/>
    <rect width="${W}" height="${Hh}" rx="8" fill="url(#bloom2)"/>
    <rect x="0.5" y="0.5" width="${W - 1}" height="${Hh - 1}" rx="7.5" fill="none" stroke="#FFF" stroke-opacity="0.08"/>
    <g transform="translate(${x} ${y})">${inner.body}</g>
  `;
  file("kompou-banner.svg", W, Hh, "Kompou: Windows Installer packages from TypeScript", defs, body);
}

// Emblem: the icon over the wordmark, centred.
{
  const w = word(INK, BLUE[70]);
  const xh = 60;
  const iconSize = 200;
  const pad = 8;
  const wordW = w.w;
  const W = Math.ceil(Math.max(wordW, iconSize * (38 / 48)) + pad * 2);
  const iconX = (W - iconSize) / 2;
  const iconY = pad - iconSize * (8 / 48);           // lid top at the margin
  const iconBottom = iconY + iconSize * (42 / 48);
  const xTop = iconBottom + 28 + (40 - WORD_TOP);
  const Hh = Math.ceil(xTop + xh + (WORD_BOTTOM - 100) + pad);
  const body = placeIcon("l", iconX, iconY, iconSize) + "\n" + placeWord(w, (W - wordW) / 2, xTop, xh);
  file("kompou-emblem.svg", W, Hh, "Kompou emblem", iconDefs("l"), body);
}
