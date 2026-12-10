#include "msi/Sequences.h"

namespace kompou::msi {

void SequenceTable::addFixed(const std::string& action, int sequence, const std::string& condition) {
    if (byAction_.count(action))
        throw FatalError("KOMPOU1401", "action '" + action + "' is scheduled twice in " + name_,
                         "Schedule each action at most once per sequence table.");
    if (bySeq_.count(sequence))
        throw FatalError("KOMPOU1402",
                         "sequence number " + std::to_string(sequence) + " in " + name_ + " is used by both '" +
                             bySeq_[sequence].action + "' and '" + action + "'",
                         "Pick a different sequence number, or use after/before instead of a fixed number.");
    bySeq_[sequence] = SequenceItem{action, condition, sequence};
    byAction_[action] = sequence;
}

std::optional<int> SequenceTable::sequenceOf(const std::string& action) const {
    auto it = byAction_.find(action);
    if (it == byAction_.end()) return std::nullopt;
    return it->second;
}

static std::string knownActions(const std::map<std::string, int>& m) {
    std::string s;
    for (auto& [a, _] : m) {
        if (!s.empty()) s += ", ";
        s += a;
    }
    return s;
}

int SequenceTable::addAfter(const std::string& action, const std::string& anchor, const std::string& condition,
                            const std::string& where) {
    auto a = byAction_.find(anchor);
    if (a == byAction_.end())
        throw FatalError(Diagnostic{Severity::Error, "KOMPOU1403", where,
                                    "cannot schedule '" + action + "' after '" + anchor + "': '" + anchor +
                                        "' is not in " + name_,
                                    "Use one of the actions present in " + name_ + ": " + knownActions(byAction_)});
    int lo = a->second;
    while (relative_.count(lo + 1)) ++lo;  // keep earlier "after anchor" actions first
    auto next = bySeq_.upper_bound(lo);
    int hi = next == bySeq_.end() ? 32767 : next->first;
    if (hi - lo < 2)
        throw FatalError(Diagnostic{Severity::Error, "KOMPOU1404", where,
                                    "no free sequence number between '" + anchor + "' (" + std::to_string(lo) + ") and '" +
                                        (next == bySeq_.end() ? "end" : next->second.action) + "' in " + name_,
                                    "Give '" + action + "' an explicit `sequence` number instead of `after`."});
    int seq = lo + 1;
    addFixed(action, seq, condition);
    relative_.insert(seq);
    return seq;
}

int SequenceTable::addBefore(const std::string& action, const std::string& anchor, const std::string& condition,
                             const std::string& where) {
    auto a = byAction_.find(anchor);
    if (a == byAction_.end())
        throw FatalError(Diagnostic{Severity::Error, "KOMPOU1403", where,
                                    "cannot schedule '" + action + "' before '" + anchor + "': '" + anchor +
                                        "' is not in " + name_,
                                    "Use one of the actions present in " + name_ + ": " + knownActions(byAction_)});
    int hi = a->second;
    while (relative_.count(hi - 1)) --hi;  // keep earlier "before anchor" actions last
    auto it = bySeq_.find(hi);
    int lo = it == bySeq_.begin() ? 0 : std::prev(it)->first;
    if (hi - lo < 2)
        throw FatalError(Diagnostic{Severity::Error, "KOMPOU1404", where,
                                    "no free sequence number before '" + anchor + "' in " + name_,
                                    "Give '" + action + "' an explicit `sequence` number instead of `before`."});
    int seq = hi - 1;
    addFixed(action, seq, condition);
    relative_.insert(seq);
    return seq;
}

std::vector<SequenceItem> SequenceTable::items() const {
    std::vector<SequenceItem> out;
    for (auto& [_, item] : bySeq_) out.push_back(item);
    return out;
}

std::vector<SequenceTable> standardSequences(const StandardActionNeeds& n) {
    // Sequence numbers follow the Windows Installer reference topics
    // "Suggested InstallUISequence" / "Suggested InstallExecuteSequence" /
    // "Suggested AdminUISequence" / "Suggested AdminExecuteSequence" /
    // "Suggested AdvtExecuteSequence".
    SequenceTable ui("InstallUISequence");
    if (n.upgrade) ui.addFixed("FindRelatedProducts", 25);
    if (n.appSearch) ui.addFixed("AppSearch", 50);
    if (n.launchConditions) ui.addFixed("LaunchConditions", 100);
    ui.addFixed("ValidateProductID", 700);
    ui.addFixed("CostInitialize", 800);
    ui.addFixed("FileCost", 900);
    ui.addFixed("CostFinalize", 1000);
    if (n.upgrade) ui.addFixed("MigrateFeatureStates", 1200);
    ui.addFixed("ExecuteAction", 1300);

    SequenceTable ex("InstallExecuteSequence");
    if (n.upgrade) ex.addFixed("FindRelatedProducts", 25);
    if (n.appSearch) ex.addFixed("AppSearch", 50);
    if (n.launchConditions) ex.addFixed("LaunchConditions", 100);
    ex.addFixed("ValidateProductID", 700);
    ex.addFixed("CostInitialize", 800);
    ex.addFixed("FileCost", 900);
    ex.addFixed("CostFinalize", 1000);
    if (n.upgrade) ex.addFixed("MigrateFeatureStates", 1200);
    ex.addFixed("InstallValidate", 1400);
    ex.addFixed("InstallInitialize", 1500);
    ex.addFixed("ProcessComponents", 1600);
    ex.addFixed("UnpublishFeatures", 1800);
    if (n.services) {
        ex.addFixed("StopServices", 1900, "VersionNT");
        ex.addFixed("DeleteServices", 2000, "VersionNT");
    }
    if (n.typeLibs) ex.addFixed("UnregisterTypeLibraries", 2300);
    if (n.fonts) ex.addFixed("UnregisterFonts", 2500);
    if (n.registry || n.removeRegistry) ex.addFixed("RemoveRegistryValues", 2600);
    if (n.classInfo) ex.addFixed("UnregisterClassInfo", 2700);
    if (n.extensionInfo) ex.addFixed("UnregisterExtensionInfo", 2800);
    if (n.progIdInfo) ex.addFixed("UnregisterProgIdInfo", 2900);
    if (n.mimeInfo) ex.addFixed("UnregisterMIMEInfo", 3000);
    if (n.iniFiles) ex.addFixed("RemoveIniValues", 3100);
    if (n.shortcuts) ex.addFixed("RemoveShortcuts", 3200);
    if (n.environment) ex.addFixed("RemoveEnvironmentStrings", 3300);
    if (n.duplicateFiles) ex.addFixed("RemoveDuplicateFiles", 3400);
    if (n.files || n.removeFiles) ex.addFixed("RemoveFiles", 3500);
    ex.addFixed("RemoveFolders", 3600);
    ex.addFixed("CreateFolders", 3700);
    if (n.moveFiles) ex.addFixed("MoveFiles", 3800);
    if (n.files) ex.addFixed("InstallFiles", 4000);
    if (n.duplicateFiles) ex.addFixed("DuplicateFiles", 4210);
    if (n.shortcuts) ex.addFixed("CreateShortcuts", 4500);
    if (n.classInfo) ex.addFixed("RegisterClassInfo", 4600);
    if (n.extensionInfo) ex.addFixed("RegisterExtensionInfo", 4700);
    if (n.progIdInfo) ex.addFixed("RegisterProgIdInfo", 4800);
    if (n.mimeInfo) ex.addFixed("RegisterMIMEInfo", 4900);
    if (n.registry) ex.addFixed("WriteRegistryValues", 5000);
    if (n.iniFiles) ex.addFixed("WriteIniValues", 5100);
    if (n.environment) ex.addFixed("WriteEnvironmentStrings", 5200);
    if (n.fonts) ex.addFixed("RegisterFonts", 5300);
    if (n.typeLibs) ex.addFixed("RegisterTypeLibraries", 5500);
    if (n.services) {
        ex.addFixed("InstallServices", 5800, "VersionNT");
        if (n.serviceConfig) ex.addFixed("MsiConfigureServices", 5850, "VersionNT");
        ex.addFixed("StartServices", 5900, "VersionNT");
    }
    ex.addFixed("RegisterUser", 6000);
    ex.addFixed("RegisterProduct", 6100);
    ex.addFixed("PublishFeatures", 6300);
    ex.addFixed("PublishProduct", 6400);
    ex.addFixed("InstallFinalize", 6600);
    if (n.upgrade) {
        // RemoveExistingProducts placement (reference: "RemoveExistingProducts Action").
        const auto& s = n.removeExistingProductsSchedule;
        if (s == "afterInstallInitialize") ex.addFixed("RemoveExistingProducts", 1501);
        else if (s == "afterInstallExecute") {
            ex.addFixed("InstallExecute", 6500);
            ex.addFixed("RemoveExistingProducts", 6501);
        } else if (s == "afterInstallFinalize") ex.addFixed("RemoveExistingProducts", 6601);
        else ex.addFixed("RemoveExistingProducts", 1401);
    }

    SequenceTable aui("AdminUISequence");
    aui.addFixed("CostInitialize", 800);
    aui.addFixed("FileCost", 900);
    aui.addFixed("CostFinalize", 1000);
    aui.addFixed("ExecuteAction", 1300);

    SequenceTable aex("AdminExecuteSequence");
    aex.addFixed("CostInitialize", 800);
    aex.addFixed("FileCost", 900);
    aex.addFixed("CostFinalize", 1000);
    aex.addFixed("InstallValidate", 1400);
    aex.addFixed("InstallInitialize", 1500);
    aex.addFixed("InstallAdminPackage", 3900);
    // ICE26: InstallFiles is required in AdminExecuteSequence even without files.
    aex.addFixed("InstallFiles", 4000);
    aex.addFixed("InstallFinalize", 6600);

    SequenceTable adv("AdvtExecuteSequence");
    adv.addFixed("CostInitialize", 800);
    adv.addFixed("CostFinalize", 1000);
    adv.addFixed("InstallValidate", 1400);
    adv.addFixed("InstallInitialize", 1500);
    if (n.shortcuts) adv.addFixed("CreateShortcuts", 4500);
    if (n.classInfo) adv.addFixed("RegisterClassInfo", 4600);
    if (n.extensionInfo) adv.addFixed("RegisterExtensionInfo", 4700);
    if (n.progIdInfo) adv.addFixed("RegisterProgIdInfo", 4800);
    if (n.mimeInfo) adv.addFixed("RegisterMIMEInfo", 4900);
    if (n.typeLibs) adv.addFixed("RegisterTypeLibraries", 5500);
    adv.addFixed("PublishFeatures", 6300);
    adv.addFixed("PublishProduct", 6400);
    adv.addFixed("InstallFinalize", 6600);

    return {std::move(ui), std::move(ex), std::move(aui), std::move(aex), std::move(adv)};
}

} // namespace kompou::msi
