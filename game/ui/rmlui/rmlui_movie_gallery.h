#pragma once
#include "ui/game/dialog_assets.h"
#include "core/resources/original_database.h"
#include <array>
#include <cstdint>
#include <memory>
#include <string>
namespace Rml {class Context;}
namespace pal4::sdl_game {
class Media;
class RmlMovieGallery final {
public:
 RmlMovieGallery(Rml::Context&,std::string,portable::UiReader,const portable::OriginalDatabaseCatalogs&,Media&,const std::uint32_t& unlock_mask);
 ~RmlMovieGallery();
 void Open();void Close();bool Visible()const noexcept;
 bool AwaitingPlayback()const noexcept;
 void ResumeAfterPlayback();
 bool SlotEnabled(unsigned index)const;
 std::array<float,2> SlotCenter(unsigned index)const;
 void Draw(float);bool Key(std::uint32_t);void PointerMove(float,float);void PointerDown();void PointerUp();void PointerCancel();
private:struct Impl;std::unique_ptr<Impl> impl_;
};
}
