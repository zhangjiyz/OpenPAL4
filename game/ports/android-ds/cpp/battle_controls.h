#pragma once
#include "render_hooks.h"
#include "battle_selector.h"
#include "secondary_screen.h"
#include "ui/rmlui/views/session.h"
#include <RmlUi/Core.h>
#include <string_view>

namespace pal4::rmlui {
// Keep the original controls alive for gamepad input, timers and callbacks.
// The main document still owns the timed joint attack prompt on the top display.
class BattleControls {
    bool lower_{};
public:
    BattleSelector selector;

    bool RoutesPointer(std::string_view layout) const {
        return lower_ && layout != "CombatMainWindow";
    }

    void Route(Rml::Context& context, Session& session, std::string_view layout) {
        if (!layout.starts_with("Combat") || context.GetName() == sdl_game::kCommandContext) return;

        // The first HUD snapshot arrives after Present. Route the controls
        // before any sibling document can render this shared context.
        const bool lower = sdl_game::SecondaryActive();
        if (lower == lower_) return;
        lower_ = lower;
        auto route = [lower](Rml::Element& element) {
            if (lower) element.SetProperty("opacity", "0");
            else element.RemoveProperty("opacity");
        };
        if (layout == "CombatMainWindow") {
            for (auto name : {"StaticActionSequence", "guai", "guaishuliang", "X", "PanelMonsterInfo",
                              "StaticRole1", "StaticRole2", "StaticRole3", "StaticMonster1", "StaticMonster2",
                              "StaticMonster3", "StaticMonster4", "StaticMonster5", "StaticMonster6"})
                route(session.Element("controls", name));
        } else if (layout == "CombatRoleState" || layout == "CombatActionConsoleWindow" ||
                   layout == "CombatMagicSelectWindow" || layout == "CombatStuntSelectWindow" ||
                   layout == "CombatPropertySelectWindow") {
            route(session.Document("controls"));
        } else lower_ = false;
    }

    // Only the secondary pass may expose this modal in the shared Rml context.
    static void DrawSelector(Rml::Context& context, Session& session) {
        auto& doc = session.Document("controls");
        doc.RemoveProperty("opacity");
        try {
            context.Update();
            context.Render();
        } catch (...) {
            doc.SetProperty("opacity", "0");
            throw;
        }
        doc.SetProperty("opacity", "0");
        context.Update();
    }
};
}
