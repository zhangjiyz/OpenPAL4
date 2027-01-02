#pragma once
#include "rmlui_forge.h"

namespace pal4::sdl_game {
// SmithWindow::UpdatePrescriptionItemDescription reads PRA_PROPERTY (+0x28)
// for both non-foundry tabs. Keep it first, even without a target or materials.
inline std::string ForgeRecipeAttributes(const auto& recipe,const ForgePresentationCallbacks& callbacks) {
    std::string text=recipe.property;
    // Four usable lines above anniu1: up to two lines of original property
    // text and two compact rows of live stock / required quantity.
    for(std::size_t i=0;i<recipe.materials.size();++i){
        const auto& material=recipe.materials[i];
        if(i%2==0){
            if(!text.empty())text+='\n';
            text+="持有：";
        }else text+="、";
        text+=callbacks.material_name(material.id)+" "+std::to_string(callbacks.material_count(material.id))
            +"/"+std::to_string(material.quantity);
    }
    return text;
}
}
