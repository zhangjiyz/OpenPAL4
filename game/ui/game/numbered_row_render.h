#pragma once
#include "ui/game/numbered_list_item_render.h"

namespace pal4 {
// Semantic save-card data. Image keys belong to the painter, never to a DLL
// object layout. Rectangles retain the original {top,bottom,left,right} order.
struct NumberedRowData {
    std::string number, name;
    bool detailed{}, hovered{}, alternate{}, unreadable{};
    std::array<std::uint32_t,4> players{}, levels{};
    std::int32_t story{}, seconds{};
    std::uint32_t scene{};
    std::uint32_t detail_image{}, empty_image{}, selected_image{}, thumbnail{};
    float detail_width{}, detail_height{};
};

NumberedRowData NumberedRowFromSaveData(std::int32_t slot,const std::array<std::uint32_t,13>&,std::string_view marker);

class INumberedRowPainter : public INumberedListRenderDataRuntime {
public:
    virtual void Image(std::uint32_t image,const std::array<float,4>& rect,float alpha,
                       const std::array<float,4>& clip,bool first_flag,bool second_flag) = 0;
    virtual void Number(std::string_view,const std::array<float,4>& rect,float alpha,
                        const std::array<float,4>& clip) = 0;
    virtual void Text(std::string_view utf8,std::uint32_t format,const std::array<float,4>& rect,
                      float alpha,const std::array<float,4>& clip) = 0;
    virtual std::array<float,4> Intersect(const std::array<float,4>&,const std::array<float,4>&) = 0;
    virtual std::string Utf8(std::string_view game_text) = 0;
    virtual std::string SceneName(const NumberedRowData& row) { return row.name; }
};

// Shared reviewed NumberedListItem::Render recipe. No UI toolkit, memory image,
// allocator, font object, input state, game clock or filesystem is owned here.
void RenderNumberedRow(const NumberedRowData&,const std::array<float,4>& rect,float alpha,
                       const std::array<float,4>& clip,INumberedRowPainter&);
}
