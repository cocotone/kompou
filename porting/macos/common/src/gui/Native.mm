// kompou-gui on macOS: the replacement of the root's gui/Native.cpp, the
// functions of gui/Native.h with AppKit, the alert of MessageBoxW (MessageBox.cpp) and the application menu.
//
//   Windows (gui/Native.cpp)               macOS (here)
//   IFileOpenDialog                        NSOpenPanel (no recent folders in its sidebar: macOS has no API for it)
//   the Documents known folder             NSDocumentDirectory
//   ShellExecuteW "open"                   NSWorkspace (the default application of the file or URL)
//   explorer.exe /select                   Finder, the file selected (activateFileViewerSelectingURLs)
//   code.cmd -g, the "edit" verb, Notepad  code -g (on PATH or in Visual Studio Code.app), else open -t
//   the icon resource on the window        nothing: on macOS the Dock and the switcher show the bundle's icon
//   DWM dark mode, caption colour          the window's appearance and background (a transparent title bar)
//   the accent palette in the registry     NSColor.controlAccentColor and lighter / darker shades of it
//
// Built with ARC (Gui.cmake). AppKit and the Win32 compatibility layer's <windows.h> declare some of the same names
// (BOOL, GetCurrentProcess, LoadResource), so nothing here includes <windows.h>.
#include "gui/Native.h"

#include "MacApp.h"
#include "core/Process.h"

#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <objc/runtime.h>

#include <fcntl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

extern char** environ;

/// Quit (the menu, the Dock, logging out) goes past the window: it asks here (askBeforeClosing).
@interface KompouAppDelegate : NSObject <NSApplicationDelegate> {
@public
    std::function<bool()> mayClose;
}
@end

@implementation KompouAppDelegate
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender {
    return mayClose() ? NSTerminateNow : NSTerminateCancel;
}
@end

/// The target of the menu items that run a command of the page (installApplicationMenu): the command is the item's
/// representedObject.
@interface KompouMenuTarget : NSObject {
@public
    std::function<void(const std::string&)> command;
}
- (void)run:(NSMenuItem*)item;
@end

@implementation KompouMenuTarget
- (void)run:(NSMenuItem*)item {
    // About and Check for Updates are dialogs in the page: show the window when it is in the Dock.
    for (NSWindow* w in NSApp.windows)
        if (w.miniaturized) [w deminiaturize:nil];
    command(std::string([(NSString*)item.representedObject UTF8String]));
}
@end

namespace kompou::gui {

namespace {

NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

std::string utf8(NSString* s) { return s ? std::string([s UTF8String]) : std::string(); }

/// Starts a program without waiting for it (its output goes nowhere).
bool spawnDetached(const std::string& program, const std::vector<std::string>& args) {
    std::vector<char*> argv;
    argv.push_back(const_cast<char*>(program.c_str()));
    for (auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    pid_t pid = 0;
    int rc = posix_spawn(&pid, program.c_str(), &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    return rc == 0;
}

/// The colour `c` mixed with `with` (white or black) by `amount`, as "#rrggbb".
std::string mix(NSColor* c, double with, double amount) {
    auto channel = [&](CGFloat v) { return int(std::lround((v * (1 - amount) + with * amount) * 255)); };
    char hex[8];
    std::snprintf(hex, sizeof hex, "#%02x%02x%02x", channel(c.redComponent), channel(c.greenComponent),
                  channel(c.blueComponent));
    return hex;
}

} // namespace

std::optional<std::string> showOpenDialog(void* owner, FileDialogKind kind, const std::string& initialDir,
                                          const std::vector<std::string>& places) {
    @autoreleasepool {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = YES;
        panel.canChooseDirectories = NO;
        panel.allowsMultipleSelection = NO;
        panel.resolvesAliases = YES;
        std::vector<const char*> extensions;
        switch (kind) {
            case FileDialogKind::Definition:
                panel.message = @"Open a package definition";
                extensions = {"ts", "mts", "cts", "js", "mjs", "cjs", "json"};
                break;
            case FileDialogKind::Package:
                panel.message = @"Open a Windows Installer package";
                extensions = {"msi"};
                break;
            case FileDialogKind::AnyFile:
                break;
            case FileDialogKind::Practice:
                panel.message = @"Add a practice";
                extensions = {"json"};
                break;
            case FileDialogKind::Folder:
                panel.message = @"Choose a folder";
                panel.canChooseFiles = NO;
                panel.canChooseDirectories = YES;
                panel.canCreateDirectories = YES;
                break;
        }
        NSMutableArray<UTType*>* types = [NSMutableArray array];
        for (const char* e : extensions)
            if (UTType* t = [UTType typeWithFilenameExtension:@(e)]) [types addObject:t];
        if (types.count) panel.allowedContentTypes = types;
        if (!initialDir.empty()) panel.directoryURL = [NSURL fileURLWithPath:ns(initialDir) isDirectory:YES];
        (void)places;  // NSOpenPanel has no API for the sidebar: the panel's own Recents covers it
        (void)owner;  // app-modal: the panel comes up over the window and blocks the page as the Windows dialog does
        if ([panel runModal] != NSModalResponseOK || !panel.URL) return std::nullopt;
        return utf8(panel.URL.path);
    }
}

void shellOpen(const std::string& target) {
    @autoreleasepool {
        NSString* s = ns(target);
        NSURL* url = nil;
        NSRange scheme = [s rangeOfString:@":"];
        if (scheme.location != NSNotFound && scheme.location > 1 && ![s hasPrefix:@"/"]) url = [NSURL URLWithString:s];
        if (!url) url = [NSURL fileURLWithPath:s];
        [[NSWorkspace sharedWorkspace] openURL:url];
    }
}

void revealInExplorer(const std::string& path) {
    @autoreleasepool {
        [[NSWorkspace sharedWorkspace] activateFileViewerSelectingURLs:@[ [NSURL fileURLWithPath:ns(path)] ]];
    }
}

void openInEditor(const std::string& path, int line) {
    // VS Code: its `code` command on PATH, or the one inside the app (a GUI app started from Finder has a short
    // PATH, without /usr/local/bin or /opt/homebrew/bin).
    std::string code = findOnPath("code");
    if (code.empty()) {
        @autoreleasepool {
            NSURL* app = [[NSWorkspace sharedWorkspace] URLForApplicationWithBundleIdentifier:@"com.microsoft.VSCode"];
            if (app) {
                std::string inside = utf8(app.path) + "/Contents/Resources/app/bin/code";
                if (access(inside.c_str(), X_OK) == 0) code = inside;
            }
        }
    }
    if (!code.empty() && spawnDetached(code, {"-g", path + ":" + std::to_string(line > 0 ? line : 1)})) return;
    // The default text editor (the line is lost, as with the Windows "edit" verb).
    spawnDetached("/usr/bin/open", {"-t", path});
}

long long fileTimeMs(const std::string& path) {
    struct stat st {};
    if (stat(path.c_str(), &st) != 0) return -1;
    return static_cast<long long>(st.st_mtimespec.tv_sec) * 1000 + st.st_mtimespec.tv_nsec / 1000000;
}

void setWindowIcon(void*) {
    // Windows draws the icon in the title bar and the taskbar from the window; macOS shows the application's icon
    // (the .icns of kompou-gui.app) in the Dock and the switcher, and none on the window.
}

bool systemUsesDarkTheme() {
    @autoreleasepool {
        NSAppearanceName name = [NSApp.effectiveAppearance
            bestMatchFromAppearancesWithNames:@[ NSAppearanceNameAqua, NSAppearanceNameDarkAqua ]];
        return [name isEqualToString:NSAppearanceNameDarkAqua];
    }
}

void setWindowTheme(void* window, bool dark, bool chosen) {
    @autoreleasepool {
        NSWindow* w = (__bridge NSWindow*)window;
        if (!w) return;
        // The page gets the window's appearance as prefers-color-scheme. Without one of its own the window follows macOS,
        // and the page learns of a change.
        w.appearance = chosen ? [NSAppearance appearanceNamed:dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua] : nil;
        // The title bar shows the window's background, the page's base layer (--base in style.css), so that the
        // title bar and the page's title area read as one surface (the caption colour of Windows 11).
        w.titlebarAppearsTransparent = YES;
        w.backgroundColor = [NSColor colorWithName:nil
                                   dynamicProvider:^NSColor*(NSAppearance* appearance) {
                                       NSAppearanceName name = [appearance
                                           bestMatchFromAppearancesWithNames:@[ NSAppearanceNameAqua, NSAppearanceNameDarkAqua ]];
                                       double v = ([name isEqualToString:NSAppearanceNameDarkAqua] ? 0x20 : 0xf3) / 255.0;
                                       return [NSColor colorWithSRGBRed:v green:v blue:v alpha:1];
                                   }];
    }
}

bool confirmDiscard(void*, const std::string& question) {
    @autoreleasepool {
        static bool asking = false;
        if (asking) return false;
        asking = true;
        [NSApp activateIgnoringOtherApps:YES];  // Quit in the Dock's menu does not bring the app to the front
        NSAlert* alert = [[NSAlert alloc] init];
        alert.messageText = @"Kompou";
        alert.informativeText = ns(question);
        alert.alertStyle = NSAlertStyleWarning;
        [alert addButtonWithTitle:@"Cancel"];
        [alert addButtonWithTitle:@"Discard Changes"].hasDestructiveAction = YES;
        bool discard = [alert runModal] == NSAlertSecondButtonReturn;
        asking = false;
        return discard;
    }
}

void askBeforeClosing(void* window, std::function<bool()> unsaved) {
    @autoreleasepool {
        NSWindow* w = (__bridge NSWindow*)window;
        if (!w) return;
        auto mayClose = [window, unsaved = std::move(unsaved)] {
            return !unsaved() || confirmDiscard(window, closeQuestion);
        };
        static KompouAppDelegate* application = [[KompouAppDelegate alloc] init];  // NSApp does not retain its delegate
        application->mayClose = mayClose;
        NSApp.delegate = application;
        // The window's delegate is choc's, whose windowShouldClose: always closes: ask first.
        SEL selector = @selector(windowShouldClose:);
        Method method = class_getInstanceMethod([(NSObject*)w.delegate class], selector);
        if (!method) return;
        auto original = reinterpret_cast<BOOL (*)(id, SEL, id)>(method_getImplementation(method));
        method_setImplementation(method, imp_implementationWithBlock(^BOOL(id self, id sender) {
            return mayClose() ? original(self, selector, sender) : NO;
        }));
    }
}

std::vector<std::string> systemAccentPalette() {
    @autoreleasepool {
        NSColor* accent = [NSColor.controlAccentColor colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
        if (!accent) return {};
        // Light3, Light2, Light1, Accent, Dark1, Dark2, Dark3: Windows gives these; macOS gives the accent only, so
        // the shades are the accent mixed with white and black.
        return {mix(accent, 1, 0.7), mix(accent, 1, 0.45), mix(accent, 1, 0.2), mix(accent, 0, 0),
                mix(accent, 0, 0.15), mix(accent, 0, 0.45), mix(accent, 0, 0.7)};
    }
}

/// The application menu: About / Check for Updates / Hide / Quit, Edit (the clipboard and undo in the page), Window and
/// Help (the links of the page's Help menu). choc's window does not make one, and without an Edit menu the standard
/// shortcuts do not reach the web view.
void installApplicationMenu(std::function<void(const std::string&)> command) {
    @autoreleasepool {
        // NSApp is nil until the application object is made, which choc does only with its window: without this, the
        // menu set below is lost.
        [NSApplication sharedApplication];
        static KompouMenuTarget* target = [[KompouMenuTarget alloc] init];  // menu items do not retain their target
        target->command = std::move(command);
        auto addCommand = [&](NSMenu* menu, NSString* title, NSString* name) {
            NSMenuItem* item = [menu addItemWithTitle:title action:@selector(run:) keyEquivalent:@""];
            item.target = target;
            item.representedObject = name;
        };
        NSMenu* bar = [[NSMenu alloc] init];
        auto submenu = [&](NSString* title) {
            NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
            NSMenu* menu = [[NSMenu alloc] initWithTitle:title];
            item.submenu = menu;
            [bar addItem:item];
            return menu;
        };
        NSMenu* app = submenu(@"Kompou");
        addCommand(app, @"About Kompou", @"about");
        addCommand(app, @"Check for Updates…", @"updates");
        [app addItem:[NSMenuItem separatorItem]];
        addCommand(app, @"Settings…", @"settings");
        app.itemArray.lastObject.keyEquivalent = @",";
        [app addItem:[NSMenuItem separatorItem]];
        [app addItemWithTitle:@"Hide Kompou" action:@selector(hide:) keyEquivalent:@"h"];
        NSMenuItem* others = [app addItemWithTitle:@"Hide Others" action:@selector(hideOtherApplications:)
                                     keyEquivalent:@"h"];
        others.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagOption;
        [app addItemWithTitle:@"Show All" action:@selector(unhideAllApplications:) keyEquivalent:@""];
        [app addItem:[NSMenuItem separatorItem]];
        [app addItemWithTitle:@"Quit Kompou" action:@selector(terminate:) keyEquivalent:@"q"];

        NSMenu* edit = submenu(@"Edit");
        [edit addItemWithTitle:@"Undo" action:@selector(undo:) keyEquivalent:@"z"];
        NSMenuItem* redo = [edit addItemWithTitle:@"Redo" action:@selector(redo:) keyEquivalent:@"z"];
        redo.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagShift;
        [edit addItem:[NSMenuItem separatorItem]];
        [edit addItemWithTitle:@"Cut" action:@selector(cut:) keyEquivalent:@"x"];
        [edit addItemWithTitle:@"Copy" action:@selector(copy:) keyEquivalent:@"c"];
        [edit addItemWithTitle:@"Paste" action:@selector(paste:) keyEquivalent:@"v"];
        [edit addItemWithTitle:@"Select All" action:@selector(selectAll:) keyEquivalent:@"a"];

        NSMenu* window = submenu(@"Window");
        [window addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
        [window addItemWithTitle:@"Zoom" action:@selector(performZoom:) keyEquivalent:@""];
        [window addItem:[NSMenuItem separatorItem]];
        // Command-W is the page's: it closes the project or the package shown.
        NSMenuItem* closeWindow = [window addItemWithTitle:@"Close Window" action:@selector(performClose:) keyEquivalent:@"W"];
        closeWindow.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagShift;
        NSApp.windowsMenu = window;

        NSMenu* help = submenu(@"Help");
        addCommand(help, @"Documentation", @"documentation");
        addCommand(help, @"Official Repository (GitHub)", @"repository");
        addCommand(help, @"Release Notes", @"releases");
        addCommand(help, @"Report a Problem", @"issues");
        NSApp.helpMenu = help;

        NSApp.mainMenu = bar;
    }
}

} // namespace kompou::gui

namespace kompou::gui {

int alert(const std::string& caption, const std::string& text, bool critical, bool yesNo) {
    @autoreleasepool {
        NSAlert* alert = [[NSAlert alloc] init];
        alert.messageText = ns(caption);
        alert.informativeText = ns(text);
        alert.alertStyle = critical ? NSAlertStyleCritical : NSAlertStyleInformational;
        if (yesNo) {
            [alert addButtonWithTitle:@"Yes"];
            [alert addButtonWithTitle:@"No"];
            return [alert runModal] == NSAlertFirstButtonReturn ? 1 : 0;
        }
        [alert addButtonWithTitle:@"OK"];
        [alert runModal];
        return 1;
    }
}

} // namespace kompou::gui
