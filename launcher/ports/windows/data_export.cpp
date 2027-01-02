#include "data_export.h"
#include "launcher/core/import/data_sources.h"
#include "launcher/core/import/data_paths.h"
#include "launcher/core/import/data_zip.h"
#include "launcher/core/import/package_writer.h"
#include "launcher/core/integrity/data_sha256.h"
#include "hd_ui.h"
#include <fstream>
#include <objbase.h>

namespace pal4::sdl_game::windows {
namespace {
namespace fs = std::filesystem;
using launcher::data_detail::Check;

void Status(Worker &worker, const std::string &text) {
    Check(!worker.cancelled, "已取消导出。");
    std::lock_guard lock(worker.statusMutex);
    worker.status = text;
}

bool MatchesPin(std::string_view index) {
    launcher::DataSha256 hash;
    hash.Update(index.data(), index.size());
    return hash.Finish() == hd_ui::pin.indexSha256;
}

// A working mod is not necessarily the distributable UI. Match the same
// size / SHA-256 / CRC32 / relative path index as stage_android_steam.py.
bool OfficialUi(const fs::path &dir, const Worker &worker) {
    if (!hd_ui::Complete(dir)) return false;
    std::map<std::string, fs::path> files;
    for (const auto &entry : fs::recursive_directory_iterator(dir)) {
        if (worker.cancelled || files.size() >= 50000 || entry.is_symlink()) return false;
        if (!entry.is_regular_file()) continue;
        const auto name = entry.path().lexically_relative(dir).generic_u8string();
        files.emplace(std::string(reinterpret_cast<const char *>(name.data()), name.size()), entry.path());
    }
    std::vector<char> buffer(65536);
    std::string index;
    std::uint64_t total = 0;
    for (const auto &[name, path] : files) {
        std::ifstream in(path, std::ios::binary);
        std::uint32_t crc = ~0u;
        launcher::DataSha256 sha;
        std::uint64_t size = 0;
        while (in) {
            in.read(buffer.data(), buffer.size());
            const auto count = static_cast<std::size_t>(in.gcount());
            size += count;
            total += count;
            if (worker.cancelled || total > (512ull << 20)) return false;
            sha.Update(buffer.data(), count);
            crc = launcher::data_detail::UpdateCrc32(crc, buffer.data(), count);
        }
        if (!in.eof() || in.bad()) return false;
        index += std::to_string(size) + '\t' + sha.Finish() + '\t' + std::to_string(~crc) + '\t' + name + '\n';
    }
    return MatchesPin(index);
}

fs::path PackageUi(const ExportRequest &request, Worker &worker) {
    Status(worker, "正在核对高清界面包");
    const auto cache = hd_ui::Cache();
    if (OfficialUi(cache, worker)) return cache;
    if (request.ui != cache && OfficialUi(request.ui, worker)) return request.ui;
    // A customized game mod can hide a separate, unmodified offline copy.
    for (const auto &root : {request.data.parent_path(), hd_ui::ProgramDirectory()}) {
        if (root.empty()) continue;
        for (const auto &dir : {root / "ui/rmlui", root / ("OpenPAL4-HD-UI-" + std::string(hd_ui::pin.version))})
            if (dir != request.ui && OfficialUi(dir, worker)) return dir;
    }
    Status(worker, "正在下载并校验官方高清界面包");
    DownloadHdUi(cache, worker);
    return cache;
}

// Publish only a closed, verified file. A racing writer must never be replaced.
struct Output {
    fs::path stage;
    explicit Output(const fs::path &target) {
        GUID id{};
        wchar_t name[40]{};
        Check(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id, name, 40), "无法创建临时文件名。");
        stage = target.parent_path() / (std::wstring(L".openpal4-") + name);
        Check(fs::create_directory(stage), "无法创建导出暂存目录。");
    }
    fs::path file() const { return stage / L"data.part"; }
    ~Output() {
        std::error_code ec;
        fs::remove(file(), ec);
        fs::remove(stage, ec);
    }
};
} // namespace

void ExportPackage(const ExportRequest &request, Worker &worker) try {
    using namespace launcher;
    const auto &target = request.target;
    Check(_wcsicmp(request.data.filename().c_str(), L"gamedata") == 0 &&
          fs::is_directory(request.data), "请先选择原版 gamedata 目录。");
    Check(_wcsicmp(target.extension().c_str(), L".pal4data") == 0, "请使用 .pal4data 扩展名。");
    Check(!fs::exists(fs::symlink_status(target)), "文件已存在，请更换文件名，不会覆盖已有数据。");
    Output stage(target);
    const auto root = request.data.parent_path();
    DataLocations loc{root, root / "save"};
    loc.standaloneUi = PackageUi(request, worker);
    const auto scratch = fs::temp_directory_path() / "OpenPAL4-data-export";
    auto prepared = data_sources::Prepare(loc, scratch, true, data_sources::Purpose::package,
                                          [&](const char *step) { Status(worker, step); });
    std::ofstream out(stage.file(), std::ios::binary);
    Check(bool(out), "无法创建数据包。");
    int previous = -1;
    package_writer::WriteData(loc, std::move(prepared.files), request.saves, out,
        [&](std::uint64_t done, std::uint64_t total) {
            if (worker.cancelled) return false;
            const int progress = total ? int(done * 200 / total) : 0;
            if (progress != previous) {
                previous = progress;
                const bool writing = progress >= 100;
                Status(worker, std::string(writing ? "正在写入数据包 " : "正在校验原版资源 ") +
                              std::to_string(writing ? progress - 100 : progress) + "%");
            }
            return true;
        },
        [&](const std::string &index, const std::string &uiIndex) {
            const auto manifest = data_sources::Validate(index, loc, data_sources::Purpose::package);
            Check(manifest.hasUi && MatchesPin(uiIndex), "高清界面包内容已变化，请重新获取后再试。");
            Check(fs::space(stage.stage).available >= manifest.total + 3 * index.size(),
                  "导出位置空间不足，请更换目录。");
        });
    out.close();
    Check(bool(out), "写入数据包失败，请检查剩余空间。");
    Status(worker, "正在完成导出");
    Check(MoveFileExW(stage.file().c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH),
          "无法保存数据包，请检查目标文件是否已存在或被占用。");
} catch (const fs::filesystem_error &error) {
    // filesystem_error::what() may use the Windows ANSI code page, while
    // launcher messages must be UTF-8.
    const auto path = error.path1().u8string();
    throw std::runtime_error("无法访问文件，请检查路径、权限和可用空间：" +
                             std::string(reinterpret_cast<const char *>(path.data()), path.size()));
}
} // namespace pal4::sdl_game::windows
