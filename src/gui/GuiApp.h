// kompou-gui: a window with a WebView2 page (choc::ui::WebView) and the C++ bridge it calls.
//
//   page (src/gui/web) --window.kompou_*(...)--> bindings (message thread)
//                                                 | short work: answered directly
//                                                 | long work (build, inspect, dialogs, tables):
//                                                 v queued to one worker thread
//   page <--kompouHost.complete(id)-- result stored under /data/<id> <-- worker
//
// Results are served through fetchResource (`fetch("/data/<id>")`) instead of being pasted into
// a script, so a large report does not have to be escaped into JavaScript source.
#pragma once

#include <memory>
#include <string>

namespace kompou::gui {

class App {
public:
    explicit App(std::string initialPath);
    ~App();

    /// Creates the window and the web view. Returns false (after telling the user) when the
    /// WebView2 runtime is not available.
    bool start();

    /// Runs a command of the page's Help menu (`help.commands` in app.js: "about", "updates", ...), for a menu
    /// outside the page (the macOS menu bar). On the message thread, after start().
    void command(const std::string& name);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace kompou::gui
