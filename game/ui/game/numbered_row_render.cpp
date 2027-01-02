#include "ui/game/numbered_row_render.h"
#include "core/base/time_formatter.h"
#include <algorithm>
#include <bit>

namespace pal4 {
NumberedRowData NumberedRowFromSaveData(std::int32_t slot,const std::array<std::uint32_t,13>& words,std::string_view marker) {
    NumberedRowData row;row.number=std::to_string(slot+1);row.name=marker;row.alternate=words[0]!=0;
    std::copy_n(words.begin()+1,4,row.players.begin());std::copy_n(words.begin()+5,4,row.levels.begin());
    row.story=std::bit_cast<std::int32_t>(words[9]);row.seconds=std::bit_cast<std::int32_t>(words[10]);row.scene=words[11];row.detailed=words[12]!=0;
    return row;
}
void RenderNumberedRow(const NumberedRowData& row,const std::array<float,4>& rect,float alpha,
    const std::array<float,4>& clip,INumberedRowPainter& runtime) {
    auto adjusted_clip = clip;
    adjusted_clip[1] += 4.0f;
    const auto detail_image=row.detail_image;
    const std::array<float,4> frame_rect{rect[0],rect[0]+row.detail_height,rect[2],rect[2]+row.detail_width};
    const auto detailed=row.detailed;
    if (detailed) {
        const auto secondary_image = row.thumbnail;
        if (secondary_image != 0u) {
            const std::array<float, 4> secondary_rect{
                rect[0] + 7.0f, rect[0] + 82.0f,
                rect[2] + 495.0f, rect[2] + 593.0f};
            runtime.Image(secondary_image,
                                    secondary_rect, alpha,
                                    adjusted_clip, false, false);
        }
        runtime.Image(detail_image, frame_rect,
                                alpha, adjusted_clip, true, false);
    } else {
        runtime.Image(row.empty_image,
                                frame_rect, alpha, adjusted_clip,
                                true, false);
    }

    const std::array<float, 4> number_rect{
        rect[0] + 37.0f, rect[0] + 50.0f,
        rect[2] + 7.0f, rect[2] + 21.0f};
    runtime.Number(row.number,number_rect,alpha,adjusted_clip);

    if (row.unreadable) {
        const std::array<float,4> warning_rect{
            rect[0]+37.f,rect[0]+54.f,rect[2]+40.f,rect[2]+480.f};
        runtime.Text(row.name,0u,warning_rect,alpha,adjusted_clip);
    } else if (detailed) {
        float icon_x = rect[2] + 27.0f;
        const auto variant = row.alternate
                                 ? 2u : 1u;
        for (std::uint32_t slot = 0u; slot < 4u; ++slot) {
            const auto present = row.players[slot];
            if (present == 0u) continue;
            const auto icon = runtime.GetIconImage(slot, 6u, variant);
            const std::array<float, 4> icon_rect{
                rect[0] + 3.0f, rect[0] + 74.0f,
                icon_x, icon_x + 53.0f};
            auto icon_clip = runtime.Intersect(icon_rect,
                                                   adjusted_clip);
            icon_clip[1] -= 1.0f;
            runtime.Image(icon, icon_rect, alpha,
                                    icon_clip, false, false);
            const auto level = row.levels[slot];
            const auto formatted = runtime.FormatItemCount(0xc9u, level);
            const auto utf8 = runtime.Utf8(formatted);
            const std::array<float, 4> count_rect{
                rect[0] + 70.0f, rect[0] + 81.0f,
                icon_x, icon_x + 53.0f};
            runtime.Text(utf8,
                                   2u, count_rect, alpha,
                                   adjusted_clip);
            icon_x += 53.0f;
        }

        const auto threshold = row.story;
        const auto records = runtime.GetGameRecords();
        const NumberedGameRecord* last = nullptr;
        for (const auto& record : records)
            if (record.threshold <= threshold) last = &record;
        if (last != nullptr) {
            const std::array<float, 4> first_rect{
                rect[0] + 38.0f, rect[0] + 52.0f,
                rect[2] + 259.0f, rect[2] + 303.0f};
            runtime.Text(runtime.Utf8(last->first_text),
                0u,
                first_rect, alpha, adjusted_clip);
            const std::array<float, 4> second_rect{
                rect[0] + 64.0f, rect[0] + 77.0f,
                rect[2] + 259.0f, rect[2] + 471.0f};
            runtime.Text(runtime.Utf8(last->second_text),
                0u,
                second_rect, alpha, adjusted_clip);
        }

        const auto seconds = row.seconds;
        const std::array<float, 4> time_rect{
            rect[0] + 38.0f, rect[0] + 52.0f,
            rect[2] + 325.0f, rect[2] + 400.0f};
        runtime.Text(runtime.Utf8(
                TimeFormatter::FormatSeconds(seconds)),
            0u,
            time_rect, alpha, adjusted_clip);

        const auto trigger = row.scene;
        if (runtime.TriggerObject(trigger)) {
            runtime.TriggerPlayer(trigger);
            const std::array<float, 4> name_rect{
                rect[0] + 11.0f, rect[0] + 27.0f,
                rect[2] + 259.0f, rect[2] + 315.0f};
            runtime.Text(runtime.Utf8(
                    runtime.SceneName(row)),
                0u,
                name_rect, alpha, adjusted_clip);
        }
    }

    if (row.hovered)
        runtime.Image(row.selected_image,
                                frame_rect, alpha, adjusted_clip,
                                true, false);
}
}
