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
#   MACOS_IMPORT                   the same with KOMPOU_MACOS_IMPORT (reading .pkg and .dmg files)
#   LINUX                          the same with KOMPOU_LINUX_TARGETS (the Linux targets, and reading .deb and .rpm files)
#   ANY_IMPORT                     the same with KOMPOU_MACOS_IMPORT or KOMPOU_LINUX_TARGETS (what the readers of both share)
#   MACOS_OR_LINUX                 the same with KOMPOU_MACOS_TARGETS or KOMPOU_LINUX_TARGETS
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
kompou_root_source(core/Sha1.cpp                LIB MACOS_OR_LINUX)
kompou_root_source(core/Compress.cpp            LIB MACOS_OR_LINUX)   # miniz
kompou_root_source(core/CpioReader.cpp          LIB ANY_IMPORT)
kompou_root_source(core/Inflate.cpp             LIB ANY_IMPORT)   # miniz
kompou_root_source(core/OutputFolder.cpp        LIB ANY_IMPORT)
kompou_root_source(core/PackageDiff.cpp         LIB ANY_IMPORT)
kompou_root_source(core/Xml.cpp                 LIB MACOS_IMPORT)
kompou_root_source(core/Diagnostics.cpp         LIB AS_IS)
kompou_root_source(core/Process.cpp             LIB REPLACED common/src/core/Process.cpp
    46de45e606e329f853348f98bd87756b1246f24190479e4dd49a15297f6f038d)   # posix_spawn, PATH search, no shell, environment overrides
kompou_root_source(ir/FromJson.cpp              LIB AS_IS)
kompou_root_source(ir/Localization.cpp          LIB AS_IS)
kompou_root_source(ir/WindowsOnly.cpp           LIB AS_IS)
kompou_root_source(frontend/Frontend.cpp        LIB REPLACED common/src/frontend/Frontend.cpp
    dbda1b0424ac09213b71a279780d59d6fcd71d7b2a3afa3bee68bc9616c84ec7)   # esbuild's names, .reg files, getenv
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
    970fbc751e6b692df61f5b9f0d7f71801a516731a3b9cdc94072549a7554950d)   # KOMPOU5003: ICE needs Windows Installer
kompou_root_source(msi/IceHints.cpp             LIB AS_IS)
kompou_root_source(msi/Build.cpp                LIB AS_IS)
kompou_root_source(msi/Inspect.cpp              LIB AS_IS)
kompou_root_source(msi/Import.cpp               LIB AS_IS)
kompou_root_source(pipeline/BuildPipeline.cpp   LIB AS_IS)
# The macOS packages (--target pkg / dmg): plain C++, no Windows API. The writers can be left out (as in the root's
# src/CMakeLists.txt); pkg/Check, pkg/Folders and pkg/Identifiers are built always (`kompou init`, the macOS practices).
# The readers (`kompou import` and `kompou diff` of these files) have an option of their own.
kompou_root_source(pkg/Bom.cpp                  LIB MACOS)
kompou_root_source(pkg/Build.cpp                LIB MACOS)
kompou_root_source(pkg/Check.cpp                LIB AS_IS)
kompou_root_source(pkg/Compare.cpp              LIB MACOS_IMPORT)
kompou_root_source(pkg/Cpio.cpp                 LIB MACOS)
kompou_root_source(pkg/Distribution.cpp         LIB MACOS)
kompou_root_source(pkg/Folders.cpp              LIB AS_IS)
kompou_root_source(pkg/Identifiers.cpp          LIB AS_IS)
kompou_root_source(pkg/Import.cpp               LIB MACOS_IMPORT)
kompou_root_source(pkg/Languages.cpp            LIB MACOS)
kompou_root_source(pkg/LanguagesReader.cpp      LIB MACOS_IMPORT)
kompou_root_source(pkg/Lower.cpp                LIB MACOS)
kompou_root_source(pkg/Names.cpp                LIB MACOS)
kompou_root_source(pkg/OtherTools.cpp           LIB MACOS_IMPORT)
kompou_root_source(pkg/Read.cpp                 LIB MACOS_IMPORT)
kompou_root_source(pkg/Uninstaller.cpp          LIB MACOS)
kompou_root_source(pkg/Xar.cpp                  LIB MACOS)
kompou_root_source(pkg/XarReader.cpp            LIB MACOS_IMPORT)
kompou_root_source(dmg/Build.cpp                LIB MACOS)
kompou_root_source(dmg/DsStore.cpp              LIB MACOS)
kompou_root_source(dmg/Hfs.cpp                  LIB MACOS)
kompou_root_source(dmg/Read.cpp                 LIB MACOS_IMPORT)
kompou_root_source(dmg/Udif.cpp                 LIB MACOS)
# The Linux packages (--target deb, rpm): as the macOS ones.
kompou_root_source(linuxpkg/Check.cpp           LIB AS_IS)
kompou_root_source(linuxpkg/Compare.cpp         LIB LINUX)
kompou_root_source(linuxpkg/Deb.cpp             LIB LINUX)
kompou_root_source(linuxpkg/DebReader.cpp       LIB LINUX)
kompou_root_source(linuxpkg/Elf.cpp             LIB LINUX)
kompou_root_source(linuxpkg/Folders.cpp         LIB AS_IS)
kompou_root_source(linuxpkg/Import.cpp          LIB LINUX)
kompou_root_source(linuxpkg/Lower.cpp           LIB LINUX)
kompou_root_source(linuxpkg/OtherTools.cpp      LIB LINUX)
kompou_root_source(linuxpkg/Output.cpp          LIB LINUX)
kompou_root_source(linuxpkg/Rpm.cpp             LIB LINUX)
kompou_root_source(linuxpkg/RpmHeader.cpp       LIB LINUX)
kompou_root_source(linuxpkg/RpmReader.cpp       LIB LINUX)
kompou_root_source(linuxpkg/Scripts.cpp         LIB LINUX)
kompou_root_source(linuxpkg/Tar.cpp             LIB LINUX)
kompou_root_source(linuxpkg/TarReader.cpp       LIB LINUX)
kompou_root_source(linuxpkg/Unpack.cpp          LIB LINUX)
# Code signing: portable (SHA-256, PE/CAB/CFB readers, jsign or a command; signtool reports KOMPOU0407).
# `kompou sign --stage msi` records external cabinets by opening the finished package with MSIDBOPEN_TRANSACT,
# which the MSI layer of the port does not offer yet: KOMPOU0420 there (`kompou build --signing` records them
# before the package is written, and works).
kompou_root_source(practice/Generate.cpp        LIB AS_IS)
kompou_root_source(practice/Practices.cpp       LIB AS_IS)
kompou_root_source(project/NewProject.cpp       LIB AS_IS)
kompou_root_source(sign/Config.cpp              LIB AS_IS)
kompou_root_source(sign/Detect.cpp              LIB AS_IS)
kompou_root_source(sign/DetectApple.cpp         LIB AS_IS)
kompou_root_source(sign/Glob.cpp                LIB AS_IS)
kompou_root_source(sign/MacStage.cpp            LIB MACOS)
kompou_root_source(sign/Package.cpp             LIB AS_IS)
kompou_root_source(sign/Plan.cpp                LIB AS_IS)
kompou_root_source(sign/RpmPackage.cpp          LIB LINUX)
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
    bb27b75ab0b9c6a98b706e6a4b2767d792cc6a00e7fa4eecb9208508f9c56455)
kompou_root_source(gui/main.cpp                 GUI REPLACED
    macos:macos/common/src/gui/main.cpp         # main(), the application menu
    linux:linux/common/src/gui/main.cpp         # main(), the program's name for the desktop file
    4a4ac26f99b13a12d3c22cc1e4f7e40521361f0e86a847e0374c6b179c4c108f)
kompou_root_source(gui/WebView2Loader.cpp       GUI EXCLUDED "loads WebView2 (Windows only)")
