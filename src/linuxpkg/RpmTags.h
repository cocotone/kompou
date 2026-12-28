// The numbers in the header of an .rpm, for its writer (linuxpkg/Rpm.cpp) and `kompou import` (linuxpkg/Import.cpp).
#pragma once

#include <cstdint>

namespace kompou::linuxpkg::rpmtag {

// The tags of the header (rpm's rpmtag.h).
enum Tag : uint32_t {
    kI18nTable = 100, kName = 1000, kVersion = 1001, kRelease = 1002, kEpoch = 1003, kSummary = 1004, kDescription = 1005, kBuildTime = 1006,
    kBuildHost = 1007, kSize = 1009, kVendor = 1011, kLicense = 1014, kPackager = 1015, kGroup = 1016, kUrl = 1020, kOs = 1021,
    kArch = 1022, kPreIn = 1023, kPostIn = 1024, kPreUn = 1025, kPostUn = 1026, kFileSizes = 1028, kFileModes = 1030,
    kFileRdevs = 1033, kFileMtimes = 1034, kFileDigests = 1035, kFileLinkTos = 1036, kFileFlags = 1037, kFileUserName = 1039,
    kFileGroupName = 1040, kSourceRpm = 1044, kFileVerifyFlags = 1045, kPreInProg = 1085, kPostInProg = 1086, kPreUnProg = 1087, kPostUnProg = 1088, kFileDevices = 1095, kFileInodes = 1096,
    kFileLangs = 1097, kDirIndexes = 1116, kBaseNames = 1117, kDirNames = 1118, kPayloadFormat = 1124, kPayloadCompressor = 1125,
    kPayloadFlags = 1126, kPostTrans = 1152, kPostTransProg = 1154, kLongSize = 5009, kFileDigestAlgo = 5011, kEncoding = 5062, kPayloadDigest = 5092,
    kPayloadDigestAlgo = 5093, kPayloadDigestAlt = 5097,
    // Those that Kompou does not write.
    kTriggerScripts = 1065, kVerifyScript = 1079, kVerifyScriptProg = 1091, kTriggerScriptProg = 1092, kPrefixes = 1098, kPreTrans = 1151,
    kPreTransProg = 1153, kLongFileSizes = 5008, kFileCaps = 5010, kFileTriggerScripts = 5066, kFileTriggerScriptProg = 5067,
    kTransFileTriggerScripts = 5076, kTransFileTriggerScriptProg = 5077, kPreUnTrans = 5103, kPostUnTrans = 5104, kPreUnTransProg = 5105,
    kPostUnTransProg = 5106, kPreInFlags = 5020, kPostInFlags = 5021, kPreUnFlags = 5022, kPostUnFlags = 5023, kPreTransFlags = 5024,
    kPostTransFlags = 5025, kVerifyScriptFlags = 5026, kPreUnTransFlags = 5107, kPostUnTransFlags = 5108,
    // Of triggers: the script of each relation, and the flags and priority of each script.
    kTriggerIndex = 1069, kTriggerScriptFlags = 5027, kFileTriggerIndex = 5070, kFileTriggerScriptFlags = 5068, kFileTriggerPriorities = 5084,
    kTransFileTriggerIndex = 5080, kTransFileTriggerScriptFlags = 5078, kTransFileTriggerPriorities = 5085,
};
// Name, flags and version of each kind of relation.
struct RelationTags { uint32_t name, flags, version; };
constexpr RelationTags kProvides{1047, 1112, 1113}, kRequires{1049, 1048, 1050}, kConflicts{1054, 1053, 1055}, kObsoletes{1090, 1114, 1115},
    kRecommends{5046, 5048, 5047};
constexpr RelationTags kOrder{5035, 5037, 5036}, kSuggests{5049, 5051, 5050}, kSupplements{5052, 5054, 5053}, kEnhances{5055, 5057, 5056};
constexpr RelationTags kTriggers{1066, 1068, 1067}, kFileTriggers{5069, 5072, 5071}, kTransFileTriggers{5079, 5082, 5081};

// Flags of relations (rpm's rpmds.h), of files (rpmfiles.h) and of scripts (rpmscript.h).
constexpr uint32_t kLess = 1 << 1, kGreater = 1 << 2, kEqual = 1 << 3, kScriptPostTrans = 1 << 5, kInterpreter = 1 << 8, kScriptPreIn = 1 << 9, kFoundRequires = 1 << 14, kMissingOk = 1 << 19, kRpmlib = 1 << 24, kConfigRelation = 1 << 28;
constexpr uint32_t kConfig = 1 << 0, kNoReplace = 1 << 4, kGhost = 1 << 6;
struct FlagName { uint32_t flag; const char* name; };
/// As a spec file calls them, but for scripts: %pre in "Requires(pre)", %triggerin in "trigger-1(in)".
constexpr FlagName kRelationFlagNames[] = {
    {1u << 7, "pretrans"}, {kScriptPreIn, "pre"}, {kScriptPreIn << 1, "post"}, {kScriptPreIn << 2, "preun"}, {kScriptPreIn << 3, "postun"}, {kScriptPostTrans, "posttrans"},
    {1u << 20, "preuntrans"}, {1u << 21, "postuntrans"}, {kScriptPreIn << 4, "verify"}, {1u << 6, "prereq"}, {1u << 29, "meta"}, {kMissingOk, "missingok"},
    {1u << 25, "prein"}, {1u << 16, "in"}, {1u << 17, "un"}, {1u << 18, "postun"}};
constexpr FlagName kFileFlagNames[] = {{kConfig, "config"}, {1u << 3, "missingok"}, {kNoReplace, "noreplace"}, {kGhost, "ghost"},
                                       {1u << 1, "doc"},  {1u << 7, "license"},   {1u << 8, "readme"},      {1u << 12, "artifact"}};
constexpr FlagName kScriptFlagNames[] = {{1u << 0, "expand"}, {1u << 1, "qformat"}, {1u << 2, "critical"}};

} // namespace kompou::linuxpkg::rpmtag
