// Cabinet creation with cabinet.dll's FCI API.
//
// Windows Installer requires the files in a cabinet to be stored under their
// File table key and in File.Sequence order (Windows Installer reference:
// "Media Table", "File Table", "Using Cabinets and Compressed Sources").
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kompou::msi {

struct CabEntry {
    std::string sourcePath;  // file on disk
    std::string nameInCab;   // File table key
    uint64_t size = 0;       // bytes (uncompressed)
};

/// Splits `entries` (in File.Sequence order) into cabinets at file boundaries: a cabinet ends
/// before the file that would take it over `maxBytes` of file data or `maxFiles` files. A file
/// larger than `maxBytes` gets a cabinet of its own. Returns the number of files in each cabinet.
std::vector<size_t> planCabinets(const std::vector<CabEntry>& entries, uint64_t maxBytes, size_t maxFiles);

/// Name of cabinet `index` (1-based) of `count`: the name itself for a single cabinet, otherwise
/// the stem shortened to fit the number into 8.3 ("product.cab" -> "product1.cab", "produc12.cab").
std::string cabinetName(const std::string& name, size_t index, size_t count);

/// Builds `cabPath` from `entries` (in order). compression: "none" | "mszip" | "lzx".
void buildCabinet(const std::string& cabPath, const std::vector<CabEntry>& entries, const std::string& compression);

/// Extracts one file (by its name inside the cabinet) with the FDI API.
/// Returns false if the cabinet does not contain it.
bool extractFromCabinet(const std::string& cabPath, const std::string& nameInCab, const std::string& destPath);

/// How much may still be extracted. Files of a cabinet can share their data (WiX stores equal files once), so the size of
/// a cabinet does not bound what comes out of it.
struct ExtractLimit {
    uint64_t left = 0;     // bytes
    bool reached = false;  // a file was larger than `left`: it and the files after it were not extracted
};

/// Extracts the files named in `files` (name inside the cabinet -> destination path) in one pass.
/// Returns how many were extracted.
size_t extractFromCabinet(const std::string& cabPath, const std::map<std::string, std::string>& files,
                          ExtractLimit* limit = nullptr);

} // namespace kompou::msi
