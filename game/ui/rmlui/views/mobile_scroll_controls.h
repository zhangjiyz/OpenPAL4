#pragma once
#include "ui/game/scrollbar_geometry.h"
#include "ui/rmlui/mobile_ui.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace pal4::rmlui::detail {
// All distances are in the shared 800x600 design space. Keep the list's
// original 32-unit gutter intact: widening it would steal taps from rows.
inline float ScrollThumbLength(float track,float natural){
    const float original=OriginalScrollbarThumbLength(track,natural);
    if(!MobileUiEnabled())return original;
    // Leave room to drag on short tracks, including small tutorial windows.
    return std::max(original,std::min(36.f,track*.45f));
}

// Call after checking the end buttons. Keep the actual press offset (even
// negative) when grabbing the halo, so the first motion does not jump.
inline bool ScrollThumbHit(float y,float top,float length){
    const float pad=MobileUiEnabled() && length>0?6.f:0.f;
    return y>=top-pad && y<top+length+pad;
}

struct AudioSliderGeometry {
    std::array<float,4> box;
    float width,height,travel,left,top;
    bool mobile;
    AudioSliderGeometry(std::array<float,4> rect,float w,float h,float value)
        :box(rect),width(w),height(h),mobile(MobileUiEnabled()){
        if(mobile && w>0 && h>0){
            // The two 38dp-high audio rails touch. A uniform scale would
            // either keep the 25dp grip narrow or intrude on its neighbour.
            width*=std::clamp(std::min(34.f/w,box[2]*.4f/w),1.f,1.4f);
            height*=std::clamp(34.f/h,1.f,1.4f);
        }
        travel=std::max(0.f,box[2]-width);
        left=travel*(1.f-value);
        if(!mobile)left=std::floor(left+.5f);
        top=mobile?(box[3]-height)*.5f:0.f;
    }
    bool HitsTrack(float x,float y)const{
        if(box[2]<=0 || box[3]<=0)return false;
        const float dx=mobile?8.f:0.f;
        const float dy=mobile?std::max(0.f,(44.f-box[3])*.5f):0.f;
        return x>=box[0]-dx && x<box[0]+box[2]+dx && y>=box[1]-dy && y<box[1]+box[3]+dy;
    }
    bool GrabsThumb(float x)const{
        const float pad=mobile?std::clamp((44.f-width)*.5f,4.f,10.f):0.f;
        return x>=box[0]+left-pad && x<box[0]+left+width+pad;
    }
    float Value(float x,float offset)const{
        if(travel<=0)return 0;
        return std::clamp(1.f-(x-box[0]-offset)/travel,0.f,1.f);
    }
};
}
