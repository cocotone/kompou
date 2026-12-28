// The numbers in the header of an .rpm, for its writer (linuxpkg/Rpm.cpp) and `kompou import` (linuxpkg/Import.cpp).
#pragma once

#include <cstdint>

namespace kompou::linuxpkg::rpmtag {

// The tags of the header (rpm's rpmtag.h).
enum Tag : uint32_t {
    kI18nTable = 100, kName = 1000, kVersion = 1001, kRelease = 1002, kSummary = 1004, kDescription = 1005, kBuildTime = 1006,
    kBuildHost = 1007, kSize = 1009, kVendor = 1011, kLicense = 1014, kPackager = 1015, kGroup = 1016, kUrl = 1020, kOs = 1021,
    kArch = 1022, kPreIn = 1023, kPostIn = 1024, kPreUn = 1025, kPostUn = 1026, kFileSizes = 1028, kFileModes = 1030,
    kFileRdevs = 1033, kFileMtimes = 1034, kFileDigests = 1035, kFileLinkTos = 1036, kFileFlags = 1037, kFileUserName = 1039,
    kFileGroupName = 1040, kSourceRpm = 1044, kFileVerifyFlags = 1045, kPreInProg = 1085, kPostInProg = 1086, kPreUnProg = 1087, kPostUnProg = 1088, kFileDevices = 1095, kFileInodes = 1096,
    kFileLangs = 1097, kDirIndexes = 1116, kBaseNames = 1117, kDirNames = 1118, kPayloadFormat = 1124, kPayloadCompressor = 1125,
    kPayloadFlags = 1126, kPostTrans = 1152, kPostTransProg = 1154, kLongSize = 5009, kFileDigestAlgo = 5011, kEncoding = 5062, kPayloadDigest = 5092,
    kPayloadDigestAlgo = 5093, kPayloadDigestAlt = 5097,
};
// Name, flags and version of each kind of relation.
struct RelationTags { uint32_t name, flags, version; };
constexpr RelationTags kProvides{1047, 1112, 1113}, kRequires{1049, 1048, 1050}, kConflicts{1054, 1053, 1055}, kObsoletes{1090, 1114, 1115},
    kRecommends{5046, 5048, 5047};

// Flags of relations (rpm's rpmds.h) and of files (rpmfiles.h).
constexpr uint32_t kLess = 1 << 1, kGreater = 1 << 2, kEqual = 1 << 3, kScriptPostTrans = 1 << 5, kInterpreter = 1 << 8, kScriptPreIn = 1 << 9, kFoundRequires = 1 << 14, kRpmlib = 1 << 24;
constexpr uint32_t kConfig = 1 << 0, kNoReplace = 1 << 4;

} // namespace kompou::linuxpkg::rpmtag
