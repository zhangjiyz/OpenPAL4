#pragma once

#include <RmlUi/Core/FontEngineInterface.h>
#include <RmlUi/Core/FontGlyph.h>
#include <memory>

namespace pal4::rmlui::detail {
void StrengthenGlyph(const Rml::FontGlyph& glyph, int pixel_size);
std::unique_ptr<Rml::FontEngineInterface> CreateMobileFontEngine();
}
