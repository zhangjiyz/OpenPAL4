#include "secondary_screen.h"
#include "core/session/game_session.h"
#include "core/scripting/tutorial.h"
#include "core/session/game_system_data.h"
#include "ui/game/minimap.h"
#include "ui/rmlui/rmlui_player_views.h"
#include "ui/rmlui/rmlui_system.h"
#include "ui/rmlui/views/viewport.h"
#include <RmlUi/Core.h>
#include <SDL.h>
#include <algorithm>
#include <array>
#include <string_view>

namespace pal4::sdl_game {
void RouteSecondaryFieldHud(Rml::Context& context) {
    // The area-name popup renders the shared context even when HUD Draw is
    // skipped. Keep the controls presented for lower-screen actions.
    const bool hidden = SecondaryFieldHudHidden();
    // Only undo overrides installed by this port. Other HUD effects can own opacity too.
    const auto overrideStyle = [hidden](Rml::Element& element, const char* property, const char* value) {
        constexpr auto saved = "data-pal4-secondary-style";
        if (hidden == element.HasAttribute(saved)) return;
        const auto* local = element.GetLocalProperty(property);
        if (hidden) {
            element.SetAttribute(saved, local ? local->ToString() : Rml::String{});
            element.SetProperty(property, value);
        } else {
            const auto prior = element.GetAttribute(saved, Rml::String{});
            element.RemoveAttribute(saved);
            if (!local || local->ToString() != value) return;
            if (prior.empty()) element.RemoveProperty(property);
            else element.SetProperty(property, prior);
        }
    };
    for (int i = 0; i < context.GetNumDocuments(); ++i) {
        auto* doc = context.GetDocument(i);
        const std::string_view path = doc->GetSourceURL();
        if (!path.ends_with("/layouts/portrait.rml") && !path.ends_with("/layouts/minimap.rml")) continue;
        overrideStyle(*doc, "opacity", "0");
        // MinimapCanvas submits textured quads directly, ignoring inherited opacity.
        if (auto* canvas = doc->QuerySelector("minimap-canvas"))
            overrideStyle(*canvas, "visibility", "hidden");
    }
}

// Match MapPanel's bottom edge and tab spacing. The menu takes over a
// button that is already pressed, so do not fade in from its idle frame.
void LayoutSecondaryToolbar(Rml::Context& context, int width, int height) {
    const float scale = rmlui::UiViewport(width,height).Scale();
    for (int i = 0; i < context.GetNumDocuments(); ++i) {
        auto* doc = context.GetDocument(i);
        const std::string_view path = doc->GetSourceURL();
        if (path.ends_with("/layouts/frameToolbar.rml")) {
            // gameInfo covers the top 165dp. Extend only the bottom rail's
            // sprite into the gap, leaving its child close button in place.
            constexpr auto railKey = "data-pal4-rail-extra";
            const float gap = std::max(0.f, height / scale - 600.f);
            if (doc->GetAttribute<float>(railKey,0.f) == gap) continue;
            if (auto* rail = doc->QuerySelector("[data-name=sha] > .sprite.normal")) {
                rail->SetProperty("top",std::to_string(-gap)+"dp");
                rail->SetProperty("height",std::to_string(435.f+gap)+"dp");
                doc->SetAttribute(railKey,gap);
            }
            continue;
        }
        if (!path.ends_with("/layouts/sysToolBar.rml")) continue;
        const float extra = std::max(0.f, width / scale - 800.f);
        constexpr auto key = "data-pal4-toolbar-extra";
        if (doc->GetAttribute<float>(key,-1.f) == extra) continue;
        doc->SetAttribute(key,extra);
        if (auto* layer = doc->QuerySelector(".source-layer")) {
            layer->SetProperty("top","auto");
            layer->SetProperty("bottom","0");
            layer->SetProperty("margin-top","0");
            layer->SetProperty("left","0");
            layer->SetProperty("margin-left","0");
            layer->SetProperty("width","100%");
        }
        if (auto* base = doc->QuerySelector("[data-name=xiaanniu]")) {
            base->SetProperty("top","auto");
            base->SetProperty("bottom","0");
            base->SetProperty("height","600dp");
        }
        Rml::ElementList tabs;
        doc->QuerySelectorAll(tabs,".toolbar-icon");
        for (std::size_t j = 0; j < tabs.size(); ++j) {
            tabs[j]->SetProperty("margin-left",std::to_string(extra*j/tabs.size())+"dp");
            if (auto* image = tabs[j]->QuerySelector("pal4-state-image"))
                image->SetAttribute("duration",0.f);
        }
    }
}

bool RouteSecondaryTouch(const SDL_Event& event) {
    if (event.type != SDL_FINGERDOWN && event.type != SDL_FINGERMOTION && event.type != SDL_FINGERUP)
        return true;
    const bool lower = event.tfinger.touchId == kSecondaryTouchDevice;
    if (event.type == SDL_FINGERDOWN && lower != SecondaryMenuVisible()) return false;
    // Keep the final release for a drag that began on this screen.
    return !lower || event.type != SDL_FINGERMOTION || SecondaryMenuVisible();
}

unsigned DispatchFieldAction(portable::ChapterHost& h, RmlChapterUi& ui,
                             RmlChapterSystemPresentation& system, int action,
                             const std::function<void()>& openHelp) {
    if (!h.scene_ui.hud_visible || !h.game_services || !h.game_services->open_system_ui ||
        portable::ChapterTextWindowView(h).visible || h.story_choice.View().visible ||
        (h.interaction_hints && h.interaction_hints->View().visible)) return 0;

    // Match MapPanel's one-based action IDs. Check the current game state
    // even if the tap came from a previously enabled button.
    constexpr std::array<unsigned, 7> entries{8, 9, 10, 11, 0, 13, 14};
    unsigned allowed = 0;
    for (unsigned i = 0; i < entries.size(); ++i) {
        if (i == 4 ? h.players.Prepared() && h.players.Slots()[3].inventory_enabled :
            system.CanOpenPage(i + 1) && h.game_entries.Get(entries[i]).value_or(0) != 0)
            allowed |= 1u << i;
    }
    if (ui.HudSystemButtonInteractive()) {
        allowed |= 1u << 10;
        if (h.settings_store) allowed |= 1u << 7;
        if (h.arena_skill_state && h.minimap && h.minimap->ActiveImage() &&
            h.game_entries.Get(GameSystemData::kMinimapSkillPermissionEntry)
                .value_or(GameSystemData::kInitialMinimapSkillPermission)) {
            allowed |= 1u << 8;
            // UseHudSkill owns the leader's skill, cost and insufficient-Qi hint.
            if (h.players.Leader() < h.players.Slots().size()) allowed |= 1u << 9;
        }
    }
    if (action < 1 || action > 11 || !(allowed & (1u << (action - 1)))) return allowed;
    switch (action) {
        case 8: openHelp(); break;
        case 9: (void)ui.PlaceHudMarker(); break;
        case 10: (void)ui.UseHudSkill(); break;
        case 11: AdvanceSecondaryMovement(h); break;
        default: h.game_services->open_system_ui(action - 1); break;
    }
    return allowed;
}
}
