#pragma once
#include "data_import.h"
#include <map>
#include <ostream>

namespace pal4::launcher::package_writer {
using Sources = std::map<std::string, std::filesystem::path>;
// Validate both indexes before writing any bytes. Keep the Prepared audio
// lease alive through the copy pass; every source is hashed again as written.
void WriteData(const DataLocations &, Sources files, bool includeSaves, std::ostream &,
               const DataProgress &progress,
               const std::function<void(const std::string &, const std::string &)> &validateIndex);
} // namespace pal4::launcher::package_writer
