#pragma once
#include "ui/game/dialog_assets.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
namespace Rml {class Context;}
namespace pal4::portable {struct ChapterHost;}
namespace pal4::sdl_game {
// Original SaveWindow page; application owns the actual save transaction.
class RmlSavePoint final {
public:
    using SaveRequest=std::function<void(std::int32_t)>;
    using CloseRequest=std::function<void()>;
    RmlSavePoint(portable::ChapterHost&,Rml::Context&,std::string root,portable::UiReader,std::filesystem::path saveRoot,SaveRequest,CloseRequest);
    ~RmlSavePoint();
    RmlSavePoint(const RmlSavePoint&)=delete;RmlSavePoint& operator=(const RmlSavePoint&)=delete;
    void Open(std::int32_t initialSlot);void Refresh(std::int32_t slot);void Close();bool Presented()const;std::optional<std::uint32_t> PromptId()const;
    void ShowSaveWarning(std::string_view text);
    void Draw(float);bool Key(std::uint32_t);void PointerMove(float,float);void PointerDown();void PointerUp();void PointerCancel();void Scroll(float);
private:struct Impl;std::unique_ptr<Impl> impl_;
};
}
