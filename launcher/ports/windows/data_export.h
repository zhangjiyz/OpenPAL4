#pragma once
#include "jobs.h"

namespace pal4::sdl_game::windows {
struct ExportRequest {
    std::filesystem::path data, ui, target;
    bool saves{};
};
void ExportPackage(const ExportRequest &, Worker &);
std::shared_ptr<Worker> ExportAsync(ExportRequest);
void DownloadHdUi(const std::filesystem::path &target, Worker &);
} // namespace pal4::sdl_game::windows
