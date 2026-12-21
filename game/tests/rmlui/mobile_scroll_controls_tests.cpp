#include "ui/rmlui/views/mobile_scroll_controls.h"
#include <iostream>
#include <source_location>
#include <stdexcept>
#include <string>

namespace {
void Check(bool ok,std::source_location where=std::source_location::current()){
    if(!ok)throw std::runtime_error("mobile scroll controls: line "+std::to_string(where.line()));
}
}

int main()try{
    using namespace pal4::rmlui;
    using namespace pal4::rmlui::detail;
    constexpr std::array rail{100.f,80.f,160.f,20.f};
    SetMobileUiEnabled(false);
    const AudioSliderGeometry original(rail,20,20,.5f);
    Check(original.width==20 && original.left==70 && original.top==0);
    Check(!original.HitsTrack(150,75) && !original.GrabsThumb(169));
    Check(ScrollThumbLength(200,17)==17 && !ScrollThumbHit(29,30,17));

    SetMobileUiEnabled(true);
    const AudioSliderGeometry touch(rail,20,20,.5f);
    Check(touch.width==28 && touch.height==28 && touch.top==-4);
    Check(touch.HitsTrack(150,75) && !touch.HitsTrack(150,65) && !touch.HitsTrack(90,90));
    const float grip=rail[0]+touch.left-4;
    Check(touch.GrabsThumb(grip) && !touch.GrabsThumb(110));
    Check(touch.Value(grip,-4)==.5f); // Grabbing outside the visible grip does not seek.
    Check(touch.Value(180,touch.width*.5f)==.5f);
    Check(touch.Value(50,-4)==1 && touch.Value(400,-4)==0);
    Check(ScrollThumbLength(200,17)==36 && ScrollThumbLength(60,17)==27);
    Check(ScrollThumbLength(12,17)==12 && ScrollThumbLength(-4,17)==0);
    Check(ScrollThumbHit(24,30,36) && !ScrollThumbHit(23,30,36));
    Check(ScrollThumbHit(71,30,36) && !ScrollThumbHit(72,30,36));
    Check(!ScrollThumbHit(30,30,0));
    std::cout<<"mobile and original slider / scrollbar geometry passed\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
