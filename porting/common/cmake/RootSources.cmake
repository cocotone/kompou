# Classification of every .cpp under the root src/ (porting/README.md).
#
#   kompou_root_source(<path under src/> <target> <disposition> ...)
#
# <target>: which porting target compiles it
#   QUICKJS  the QuickJS library (kompou_quickjs)
#   LIB      kompou_lib (everything but main(); the tests link it too)
#   CLI      the kompou executable
#   GUI      the kompou-gui executable (macOS: kompou-gui.app)
#
# <disposition>:
#   AS_IS                          compiled unchanged; Windows APIs come from the Win32 compatibility layer (winapi/)
#   REPLACED <file>... <sha256>    porting/<file> is compiled instead. A file written <os>:<file> is the replacement
#                                  on that OS only (macos:macos/common/src/gui/Native.mm); one without is for both.
#                                  <sha256> is the hash of the root file the replacements were written against
#                                  (kompou_root_file_hash in CheckRoot.cmake: SHA-256 of the content with CRLF read as
#                                  LF). When the root file changes, CheckRoot reports it: review the replacements, then
#                                  put the new hash here (`cmake -DPRINT_HASHES=ON -P porting/common/cmake/CheckRoot.cmake`).
#   MACOS                          compiled unchanged as AS_IS, but only with KOMPOU_MACOS_TARGETS (the macOS
#                                  targets, the root's CMakeLists.txt); left out otherwise
#   PENDING <phase>                not built yet; the phase that adds it
#   EXCLUDED <reason>              never built on macOS / Linux
#
# A .cpp under src/ that is not listed here stops the configure step (CheckRoot.cmake): classify it here.
# Header replacements (porting/common/include) are listed the same way with target HEADER.

macro(kompou_root_source path target disposition)
    list(APPEND KOMPOU_ROOT_SOURCES "${path}")
    set("KOMPOU_ROOT_SOURCE_TARGET_${path}" "${target}")
    set("KOMPOU_ROOT_SOURCE_DISPOSITION_${path}" "${disposition}")
    set("KOMPOU_ROOT_SOURCE_ARGS_${path}" "${ARGN}")
endmacro()

set(KOMPOU_ROOT_SOURCES "")

kompou_root_source(js/QuickJS.cpp               QUICKJS AS_IS)

kompou_root_source(core/Text.cpp                LIB AS_IS)
kompou_root_source(core/Json.cpp                LIB AS_IS)
kompou_root_source(core/Uuid.cpp                LIB AS_IS)
kompou_root_source(core/TsText.cpp              LIB AS_IS)
kompou_root_source(core/Sha1.cpp                LIB MACOS)
kompou_root_source(core/Compress.cpp            LIB MACOS)   # miniz
kompou_root_source(core/Xml.cpp                 LIB MACOS)   # kompou import / diff of .pkg and .dmg
kompou_root_source(core/Diagnostics.cpp         LIB AS_IS)
kompou_root_source(core/Process.cpp             LIB REPLACED common/src/core/Process.cpp
    b132a52c9d56c88c11035757d9b6e2a5de76a378073b36fae5c482cba2cee8b6)   # posix_spawn, PATH search, no shell, environment overrides
kompou_root_source(ir/FromJson.cpp              LIB AS_IS)
kompou_root_source(ir/Localization.cpp          LIB AS_IS)
kompou_root_source(frontend/Frontend.cpp        LIB REPLACED common/src/frontend/Frontend.cpp
    4442a73301cb255292f978e7becb09fc1302b5c118c2618728060de59f357299)   # esbuild's names, .reg files, getenv
kompou_root_source(lint/Lint.cpp                LIB AS_IS)
kompou_root_source(msi/Schema.cpp               LIB AS_IS)
kompou_root_source(msi/Tables.cpp               LIB AS_IS)
kompou_root_source(msi/ShortNames.cpp           LIB AS_IS)
kompou_root_source(msi/Sequences.cpp            LIB AS_IS)
kompou_root_source(msi/Lower.cpp                LIB AS_IS)
kompou_root_source(msi/Cabinet.cpp              LIB AS_IS)
kompou_root_source(msi/Writer.cpp               LIB AS_IS)
kompou_root_source(msi/Compare.cpp              LIB AS_IS)
kompou_root_source(msi/Ui.cpp                   LIB AS_IS)
kompou_root_source(msi/Preview.cpp              LIB AS_IS)
kompou_root_source(msi/UiStrings.cpp            LIB AS_IS)
kompou_root_source(msi/Dump.cpp                 LIB AS_IS)
kompou_root_source(msi/PeMeaning.cpp            LIB AS_IS)
kompou_root_source(msi/Validate.cpp             LIB REPLACED common/src/msi/Validate.cpp
    f5f41fd9426a48b9c7ddcdba3fdbfd50608053d3fd6ae7f48524c2a2ea7455e6)   # KOMPOU5003: ICE needs Windows Installer
kompou_root_source(msi/IceHints.cpp             LIB AS_IS)
kompou_root_source(msi/Build.cpp                LIB AS_IS)
kompou_root_source(msi/Inspect.cpp              LIB AS_IS)
kompou_root_source(msi/Import.cpp               LIB AS_IS)
kompou_root_source(pipeline/BuildPipeline.cpp   LIB AS_IS)
# The macOS packages (--target pkg / dmg): plain C++, no Windows API. The writers can be left out (as in the root's
# src/CMakeLists.txt); pkg/Check and pkg/Folders are built always (`kompou init`, the macOS practices).
kompou_root_source(pkg/Bom.cpp                  LIB MACOS)
kompou_root_source(pkg/Build.cpp                LIB MACOS)
kompou_root_source(pkg/Check.cpp                LIB AS_IS)
kompou_root_source(pkg/Compare.cpp              LIB MACOS)
kompou_root_source(pkg/Cpio.cpp                 LIB MACOS)
kompou_root_source(pkg/Distribution.cpp         LIB MACOS)
kompou_root_source(pkg/Folders.cpp              LIB AS_IS)
kompou_root_source(pkg/Import.cpp               LIB MACOS)
kompou_root_source(pkg/Languages.cpp            LIB MACOS)
kompou_root_source(pkg/Lower.cpp                LIB MACOS)
kompou_root_source(pkg/Names.cpp                LIB MACOS)
kompou_root_source(pkg/Read.cpp                 LIB MACOS)
kompou_root_source(pkg/Uninstaller.cpp          LIB MACOS)
kompou_root_source(pkg/Xar.cpp                  LIB MACOS)
kompou_root_source(dmg/Build.cpp                LIB MACOS)
kompou_root_source(dmg/DsStore.cpp              LIB MACOS)
kompou_root_source(dmg/Hfs.cpp                  LIB MACOS)
kompou_root_source(dmg/Read.cpp                 LIB MACOS)
kompou_root_source(dmg/Udif.cpp                 LIB MACOS)
# Code signing: portable (SHA-256, PE/CAB/CFB readers, jsign or a command; signtool reports KOMPOU0407).
# `kompou sign --stage msi` records external cabinets by opening the finished package with MSIDBOPEN_TRANSACT,
# which the MSI layer of the port does not offer yet: KOMPOU0420 there (`kompou build --signing` records them
# before the package is written, and works).
kompou_root_source(practice/Generate.cpp        LIB AS_IS)
kompou_root_source(practice/Practices.cpp       LIB AS_IS)
kompou_root_source(sign/Config.cpp              LIB AS_IS)
kompou_root_source(sign/Detect.cpp              LIB AS_IS)
kompou_root_source(sign/DetectApple.cpp         LIB AS_IS)
kompou_root_source(sign/Glob.cpp                LIB AS_IS)
kompou_root_source(sign/MacStage.cpp            LIB MACOS)
kompou_root_source(sign/Package.cpp             LIB AS_IS)
kompou_root_source(sign/Plan.cpp                LIB AS_IS)
kompou_root_source(sign/Secrets.cpp             LIB AS_IS)
kompou_root_source(sign/Sha256.cpp              LIB AS_IS)
kompou_root_source(sign/Signer.cpp              LIB AS_IS)
kompou_root_source(sign/Stage.cpp               LIB AS_IS)

kompou_root_source(cli/main.cpp                 CLI AS_IS)   # wmain(); common/src/cli/PosixMain.cpp calls it
kompou_root_source(cli/Commands.cpp             CLI AS_IS)
kompou_root_source(cli/BuildCommand.cpp         CLI AS_IS)
kompou_root_source(cli/InitCommand.cpp          CLI AS_IS)
kompou_root_source(cli/SignCommand.cpp          CLI AS_IS)
kompou_root_source(cli/PracticesCommand.cpp     CLI AS_IS)
kompou_root_source(cli/TargetsCommand.cpp       CLI AS_IS)

# kompou-gui (Phase 6): macOS, and Linux with the rust backend (Porting.cmake). GuiApp.cpp takes
# common/src/gui/SystemWebView.h first (<os>/common/Gui.cmake).
kompou_root_source(gui/GuiApp.cpp               GUI AS_IS)
kompou_root_source(gui/Native.cpp               GUI REPLACED
    macos:macos/common/src/gui/Native.mm        # AppKit
    linux:linux/common/src/gui/Native.cpp       # GTK 3, GIO and the desktop portal
    9a469b16044f91f3ab5f82220e57b430ebcc918882882b1965c6bb6be2ddbdba)
kompou_root_source(gui/main.cpp                 GUI REPLACED
    macos:macos/common/src/gui/main.cpp         # main(), the application menu
    linux:linux/common/src/gui/main.cpp         # main(), the program's name for the desktop file
    4a4ac26f99b13a12d3c22cc1e4f7e40521361f0e86a847e0374c6b179c4c108f)
kompou_root_source(gui/WebView2Loader.cpp       GUI EXCLUDED "loads WebView2 (Windows only)")
