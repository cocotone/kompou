// Shared by the demo products of extras/vcredist (files starting with "_" are modules, not
// packages). try-vcredist.bat builds them with these environment variables:
//
//   VCRT_DEMO_ARCH          x64, x86 or arm64: the architecture of the demo programs (default x64)
//   VCRT_DEMO_BIN           the folder of vcrt-demo-*.exe (default bin, as in the release zip)
//   VCRT_DEMO_REDIST        the folder of the app-local DLLs (default redist; make-template.bat or
//                           try-vcredist.bat copies them from Visual Studio)
//   VCRT_DEMO_MIN_VERSION   the oldest runtime the programs run with (default 14.40; try-vcredist.bat
//                           passes the linker version of vcrt-demo-md.exe)
import { env } from "kompou";
import type { VcArch } from "../templates/vcruntime";

export const arch = env("VCRT_DEMO_ARCH", "x64") as VcArch;
export const bin = env("VCRT_DEMO_BIN", "bin");
export const redist = env("VCRT_DEMO_REDIST", "redist");
export const minVersion = env("VCRT_DEMO_MIN_VERSION", "14.40") as `14.${number}`;
export const programFiles = arch === "x86" ? "ProgramFilesFolder" : "ProgramFiles64Folder";
export const manufacturer = "Kompou extras";
export const downgradeErrorMessage = "A newer version of [ProductName] is already installed.";
