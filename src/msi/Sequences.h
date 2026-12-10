// Sequence tables (InstallExecuteSequence, InstallUISequence, Admin*/Advt*).
//
// Standard actions get the conventional sequence numbers from the Windows
// Installer reference ("Suggested InstallExecuteSequence", "Suggested
// InstallUISequence", ...). Additional actions are placed relative to an
// existing action (after/before) and receive a free number in between.
#pragma once

#include "core/Diagnostics.h"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace kompou::msi {

struct SequenceItem {
    std::string action;
    std::string condition;
    int sequence = 0;
};

class SequenceTable {
public:
    explicit SequenceTable(std::string name) : name_(std::move(name)) {}

    const std::string& name() const { return name_; }
    void addFixed(const std::string& action, int sequence, const std::string& condition = {});
    bool has(const std::string& action) const { return byAction_.count(action) != 0; }
    std::optional<int> sequenceOf(const std::string& action) const;

    /// Places `action` right after/before `anchor`. Throws FatalError with a fix hint
    /// if the anchor is missing or there is no free number left between neighbours.
    int addAfter(const std::string& action, const std::string& anchor, const std::string& condition,
                 const std::string& where);
    int addBefore(const std::string& action, const std::string& anchor, const std::string& condition,
                  const std::string& where);

    std::vector<SequenceItem> items() const;  // sorted by sequence

private:
    std::string name_;
    std::map<int, SequenceItem> bySeq_;
    std::map<std::string, int> byAction_;
    std::set<int> relative_;
};

/// Which standard actions a package needs, derived from the tables it has.
struct StandardActionNeeds {
    bool upgrade = false;
    bool launchConditions = false;
    bool appSearch = false;
    bool files = false;
    bool removeFiles = false;
    bool registry = false;
    bool removeRegistry = false;
    bool shortcuts = false;
    bool environment = false;
    bool createFolders = false;
    bool duplicateFiles = false;
    bool iniFiles = false;
    bool services = false;
    bool serviceConfig = false;
    bool classInfo = false;
    bool extensionInfo = false;
    bool progIdInfo = false;
    bool mimeInfo = false;
    bool fonts = false;
    bool moveFiles = false;
    bool typeLibs = false;
    std::string removeExistingProductsSchedule = "afterInstallValidate";
};

std::vector<SequenceTable> standardSequences(const StandardActionNeeds& needs);

} // namespace kompou::msi
