// ---- porting/macos/common/gui/macos.js -----------------------------------------------------------------------------
// Appended to the root's src/gui/web/app.js by the macOS build (porting/macos/common/Gui.cmake), before
// porting/common/gui/posix.js, which adapts the paths, words, icons and fonts of the page with the settings here.
// This file also makes Command take the place of Ctrl for the page's own
// shortcuts (1, 2, 3, 4, O, Shift+O, W, S, B); the clipboard and undo keys are the Edit menu's.
(() => {
  "use strict";

  window.kompouPorting = {
    os: "macOS",
    // style.css names Windows fonts only, which left the code in BIZ UDGothic and the text in Helvetica: the system
    // font (SF Pro, Hiragino Sans for Japanese) and SF Mono (ui-monospace) instead.
    fonts: {
      "--sans": '-apple-system, BlinkMacSystemFont, "Hiragino Sans", sans-serif',
      "--display": '-apple-system, BlinkMacSystemFont, "Hiragino Sans", sans-serif',
      "--mono": 'ui-monospace, Menlo, Monaco, "Hiragino Sans", monospace',
    },
    words: [
      ["Show in Explorer", "Show in Finder"],
      ["kompou-gui.exe path\\to\\installer.ts", "kompou-gui path/to/installer.ts"],
      ["Put esbuild.exe next to kompou-gui.exe (the release zip has it)", "Put esbuild next to kompou-gui (the release has it)"],
      ["choose esbuild.exe…", "choose esbuild…"],
      ["Ctrl+Shift+", "⇧⌘"],
      ["Ctrl+", "⌘"],
    ],
    projectRoots: ["Users", "Volumes", "Applications", "Library", "System", "private", "tmp", "var", "opt", "usr", "home"],
  };

  // Command for Ctrl.
  window.addEventListener(
    "keydown",
    e => {
      if (!e.metaKey || e.ctrlKey || e.altKey || !["1", "2", "3", "4", "o", "w", "s", "b"].includes(e.key.toLowerCase())) return;
      if (e.shiftKey && e.key.toLowerCase() === "w") return; // the menu's Close Window
      e.preventDefault();
      e.stopImmediatePropagation();
      // To the document, where the page listens: not to the code editor, whose macOS keys give Ctrl+O and Ctrl+B
      // their Emacs meanings (a new line, a step left).
      document.dispatchEvent(new KeyboardEvent("keydown", { key: e.key, code: e.code, ctrlKey: true, shiftKey: e.shiftKey, bubbles: true, cancelable: true }));
    },
    true,
  );
})();
