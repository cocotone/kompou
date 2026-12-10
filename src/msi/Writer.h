#pragma once

#include "core/Diagnostics.h"
#include "msi/Tables.h"

#include <string>

namespace kompou::msi {

/// Writes the database to `path` (overwriting) using msi.dll:
/// MsiOpenDatabase(MSIDBOPEN_CREATE) -> CREATE TABLE / INSERT via views ->
/// _Validation rows -> _Streams -> Summary Information -> MsiDatabaseCommit.
void writeDatabase(const Database& db, const std::string& path, Diagnostics& diags);

} // namespace kompou::msi
