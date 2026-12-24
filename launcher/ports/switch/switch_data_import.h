#pragma once
#include "launcher/core/import/data_import.h"
#include <vector>

namespace pal4::switch_game {
using launcher::DataImportResult;
std::string ReadinessError();
bool DataReady() noexcept;
std::vector<std::filesystem::path> FindDataPackages();
std::vector<std::filesystem::path> FindSavePackages();
DataImportResult ImportDataPackage(const std::filesystem::path &package, bool wantSaves,
                                   const launcher::DataProgress &progress = {});
DataImportResult ImportSavePackage(const std::filesystem::path &package, bool overwrite,
                                   const launcher::DataProgress &progress = {});
} // namespace pal4::switch_game
