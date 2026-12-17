// 8.3 short file names for the Filename / DefaultDir column data types.
//
// Windows Installer stores names as "SHORT|Long Name" when the long name is not
// itself a valid short name (Windows Installer reference: "Filename" data type).
// Short names must be unique within one target directory, so callers keep one
// ShortNameScope per directory.
#pragma once

#include <map>
#include <set>
#include <string>
#include <string_view>

namespace kompou::msi {

/// True if `name` is a legal 8.3 name (base <= 8, extension <= 3, legal characters).
bool isValidShortName(std::string_view name);

/// True if `name` is a legal long file name (no \ / : * ? " < > |, not empty).
bool isValidLongName(std::string_view name);

class ShortNameScope {
public:
    /// Reserves a name the user specified explicitly (or a long name that is already 8.3).
    /// Returns false when it is already taken.
    bool reserve(std::string_view shortName);

    /// Returns the value for a Filename/DefaultDir column: "long" if long is a valid
    /// short name and free, otherwise "SHORT~N|long" with a generated unique short name.
    std::string makeFilename(std::string_view longName, std::string_view explicitShort = {});

    /// What makeFilename(longName) would return now, without reserving anything.
    std::string preview(std::string_view longName) const;

private:
    std::string candidate(std::string_view longName, int n) const;
    std::string generate(std::string_view longName);
    std::set<std::string> used_;  // uppercase
    // The first N of generate() that can be free, by the candidate with N = 1: those before it are taken.
    std::map<std::string, int> next_;
};

} // namespace kompou::msi
