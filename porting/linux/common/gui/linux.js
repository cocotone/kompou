// ---- porting/linux/common/gui/linux.js -----------------------------------------------------------------------------
// Appended to the root's src/gui/web/app.js by the Linux build (porting/linux/common/Gui.cmake), before
// porting/common/gui/posix.js, which adapts the paths, words, icons and fonts of the page with the settings here.
// The page's shortcuts (Ctrl+1, Ctrl+O, ...) are those of Linux already.
(() => {
  "use strict";

  window.kompouPorting = {
    os: "Linux",
    // style.css names Windows fonts only. The desktop's font (system-ui; Cantarell on GNOME, Ubuntu on Ubuntu), then
    // the usual Noto families, with Noto Sans CJK for Japanese; for the code, Cascadia Mono when it is installed
    // (fonts-cascadia-code), else the distribution's monospace fonts.
    fonts: {
      "--sans": 'system-ui, Cantarell, Ubuntu, "Noto Sans", "Noto Sans CJK JP", sans-serif',
      "--display": 'system-ui, Cantarell, Ubuntu, "Noto Sans", "Noto Sans CJK JP", sans-serif',
      "--mono": '"Cascadia Mono", "DejaVu Sans Mono", "Ubuntu Mono", "Noto Sans Mono", "Noto Sans Mono CJK JP", monospace',
    },
    words: [
      // The file manager differs by desktop (Files, Dolphin, Thunar, ...): the words of Chromium and Firefox on Linux.
      ["Show in Explorer", "Show in Folder"],
      ["kompou-gui.exe path\\to\\installer.ts", "kompou-gui path/to/installer.ts"],
      ["Put esbuild.exe next to kompou-gui.exe (the release zip has it)", "Put esbuild next to kompou-gui (the release has it)"],
      ["choose esbuild.exe…", "choose esbuild…"],
    ],
    projectRoots: ["home", "root", "tmp", "mnt", "media", "opt", "srv", "usr", "var", "run", "etc"],
  };
})();
