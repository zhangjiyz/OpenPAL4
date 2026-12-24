#include "ui/rmlui/views/control_page_view.h"
#include "ui/rmlui/views/role_level.h"
#include "ui/rmlui/views/viewport.h"
#include <RmlUi/Core.h>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
void Check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
void Near(float actual,float expected){Check(std::abs(actual-expected)<.002f,"responsive source geometry mismatch");}
struct Renderer final:Rml::RenderInterface {
    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex>,Rml::Span<const int>)override{return 1;}
    void RenderGeometry(Rml::CompiledGeometryHandle,Rml::Vector2f,Rml::TextureHandle)override{}
    void ReleaseGeometry(Rml::CompiledGeometryHandle)override{}
    Rml::TextureHandle LoadTexture(Rml::Vector2i& size,const Rml::String&)override{size={1,1};return 1;}
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte>,Rml::Vector2i)override{return 1;}
    void ReleaseTexture(Rml::TextureHandle)override{}
    void EnableScissorRegion(bool)override{}
    void SetScissorRegion(Rml::Rectanglei)override{}
};
struct Fixture {
    std::filesystem::path path=std::filesystem::temp_directory_path()/
        ("pal4-responsive-control-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Fixture(){
        std::filesystem::create_directories(path/"layouts");
        std::ofstream(path/"sprites.txt");std::ofstream(path/"sequences.txt");
        std::ofstream(path/"layouts/Test.rml")<<R"(<rml><head><style>
body { margin:0; width:100%; height:100%; }
#canvas { position:absolute; left:0; top:0; width:100%; height:100%; }
[data-name="Root"] { position:absolute; left:0dp; top:0dp; width:100%; height:100%; pointer-events:none; }
[data-name="Child"] { position:absolute; left:auto; right:8dp; top:10dp; width:80dp; height:40dp; pointer-events:auto; }
.normal {position:absolute;width:100%;height:100%;pointer-events:none;}
.caption-variant {display:none;position:absolute;pointer-events:none;}
.caption-variant.variant-active {display:block;}
</style></head><body><div id="canvas"><div data-name="Root" data-layout-owned="left top width height"><span class="content"></span><button class="widget button" data-name="Child" data-layout-owned="left top image text-style"><img class="normal" src="authored.tga"/><span class="content" style="top:4dp;line-height:40dp;"></span><span class="caption-variant" data-variant="0">First</span><span class="caption-variant" data-variant="1">Second</span></button><div data-name="RoleLevel1" data-layout-owned="text-style">)";
        std::ofstream levelMarkup(path/"layouts/Test.rml",std::ios::app);
        const auto digit=[&](std::string_view kind,int value){
            levelMarkup<<"<span data-level-part=\""<<kind<<"\" data-level-value=\""<<value<<"\"></span>";
        };
        for(int i=1;i<=9;++i)digit("tens",i);
        digit("ten",0);
        for(int i=0;i<=9;++i)digit("ones",i);
        levelMarkup<<"</div></div></div></body></rml>";
    }
    ~Fixture(){std::error_code error;std::filesystem::remove_all(path,error);}
};
void Run(Rml::Context& context,const Fixture& fixture){
    const std::string xml=R"(<GUILayout><Window Name="Root" Type="DefaultWindow"><Property Name="UnifiedAreaRect" Value="{{0,0},{0,0},{0,804},{0,604}}"/><Property Name="UnifiedMaxSize" Value="{{1,0},{1,0}}"/><Window Name="Child" Type="OiramLook/Button"><Property Name="UnifiedAreaRect" Value="{{0,712},{0,10},{0,792},{0,50}}"/></Window><Window Name="RoleLevel1" Type="OiramLook/StaticText"/></Window></GUILayout>)";
    auto reader=[&](std::string_view member)->std::optional<std::vector<std::uint8_t>>{
        Check(member=="layouts/Test.xml","responsive fixture read unexpected original resource");
        return std::vector<std::uint8_t>(xml.begin(),xml.end());
    };
    auto view=pal4::rmlui::CreateControlPageView(context,fixture.path.generic_string(),reader,"Test",{},pal4::rmlui::RootSizing::source_maximum);
    // Ordinary source services can request their original position/extent;
    // authored responsive geometry must still own the rendered root.
    view->SetPosition("Root",{123,234});view->SetSize("Root",{804,604});
    const pal4::portable::UiImage source_image{"imagesets/source.png",0,0,16,16,16,16};
    view->SetImage("Child",source_image);view->SetButtonImages("Child",{source_image,source_image,source_image,source_image});
    view->SetTextColour("Child",0xff123456u);view->SetImageFormatting("Child",0,0);
    view->SetText("Child","Party role");
    view->SetVariant("Child",0);
    view->SetRoleLevel("RoleLevel1",42);
    view->SetPresented(true);
    auto* skin=context.GetDocument(0)->QuerySelector(".normal");auto* content=context.GetDocument(0)->QuerySelector("[data-name=Child] .content");
    Check(skin&&skin->GetAttribute<Rml::String>("src","")=="authored.tga","source image overwrote RML-owned skin");
    Check(content&&content->GetLocalProperty("color")==nullptr,"source colour overwrote RML-owned text style");
    Check(content->GetInnerRML()=="Party role","authored caption did not receive live text");
    Near(content->GetLocalProperty("top")->Get<float>(),4);
    const auto checkLevel=[&](int tens,int ones,bool ten,unsigned count){
        auto* level=context.GetDocument(0)->QuerySelector("[data-name=RoleLevel1]");
        Check(level && !level->QuerySelector(".content"),"fixture must present only authored level glyphs");
        Rml::ElementList active;
        level->QuerySelectorAll(active,".level-active");
        Check(active.size()==count,"unexpected number of active role level glyphs");
        for(const auto* part:active){
            const auto kind=part->GetAttribute<Rml::String>("data-level-part","");
            const int value=part->GetAttribute<int>("data-level-value",-1);
            Check((kind=="tens"&&value==tens)||(kind=="ones"&&value==ones)||(kind=="ten"&&ten),
                  "wrong authored role level glyph");
        }
    };
    checkLevel(4,2,true,3);
    view->SetRoleLevel("RoleLevel1",20);checkLevel(2,-1,true,2);
    view->SetRoleLevel("RoleLevel1",100);checkLevel(-1,0,false,1);
    // The original-only converter emits a plain source StaticText control.
    auto stock=context.GetDocument(0)->CreateElement("div");
    stock->SetAttribute("data-type","OiramLook/StaticText");
    stock->SetInnerRML("<span class=\"content\"></span>");
    for(const auto& [value,expected]:std::array<std::pair<int,const char*>,5>{{{1,"一"},{10,"一十"},{24,"二十四"},{40,"四十"},{100,"零"}}}){
        pal4::rmlui::detail::ApplyRoleLevel(*stock,value);
        std::string text;
        auto* value_element=stock->GetChild(0);
        for(int i=0;i<value_element->GetNumChildren();++i)text+=value_element->GetChild(i)->GetInnerRML();
        Check(text==expected,"legacy level does not show expected glyphs");
    }
    stock->SetClass("role-level",true);
    bool missing_template_rejected{};
    try{pal4::rmlui::detail::ApplyRoleLevel(*stock,24);}
    catch(const std::runtime_error&){missing_template_rejected=true;}
    Check(missing_template_rejected,"broken authored role template treated as stock");
    // A frame without its own content must not recolour an authored button
    // merely because that button is a descendant of the frame.
    auto* root_element=context.GetDocument(0)->QuerySelector("[data-name=Root]");
    root_element->RemoveChild(root_element->GetChild(0));
    view->SetTextColour("Root",0xffff0000u);
    Check(content->GetLocalProperty("color")==nullptr,"ancestor source colour crossed the nested control boundary");
    view->SetVariant("Child",1);context.Update();
    auto* selected=context.GetDocument(0)->QuerySelector("[data-variant='1']");
    Check(selected&&selected->IsVisible(),"authored variant did not switch");
    bool rejected{};try{view->SetVariant("Child",99);}catch(const std::invalid_argument&){rejected=true;}
    Check(rejected&&selected->IsClassSet("variant-active")&&view->Snapshot().controls.at("Child").variant==1u,"invalid variant corrupted current content");

    unsigned activations{};
    view->BindInput([&](const auto& event){if(event.kind==pal4::portable::ControlPointerEvent::Kind::activate){Check(event.control=="Child","responsive input selected wrong control");++activations;}});
    // Exercise a top anchor above the centered source canvas, both at native
    // resolution and fitted into a 720p render surface.
    const std::array sizes{std::array{800,600},std::array{1240,1080},std::array{827,720},
                           std::array{1280,800},std::array{1920,1080},std::array{2560,1080},std::array{800,600}};
    for(const auto& size:sizes){
        context.SetDimensions({size[0],size[1]});view->Update(0);
        view->SetPosition("Root",{99,88});view->SetSize("Root",{10,10});
        view->SetPosition("Child",{1,2});
        const pal4::rmlui::UiViewport viewport(size[0],size[1]);
        const auto origin=viewport.ToSource(0,0);const float width=size[0]/viewport.Scale(),height=size[1]/viewport.Scale();
        const auto root=view->Rectangle("Root"),child=view->Rectangle("Child");
        Near(root[0],origin[0]);Near(root[1],origin[1]);Near(root[2],width);Near(root[3],height);
        Near(child[0],origin[0]+width-88);Near(child[1],origin[1]+10);Near(child[2],80);Near(child[3],40);
        const auto parent=view->ParentSize("Child"),relative=view->RelativePosition("Child");
        Near(parent[0],width);Near(parent[1],height);Near(relative[0],(width-88)/width);Near(relative[1],10/height);
        const float x=child[0]+child[2]/2,y=child[1]+child[3]/2;
        Check(view->HitControl(x,y)=="Child","responsive hit did not follow stylesheet anchor");
        view->PointerMove(x,y);view->PointerDown();view->PointerUp();
    }
    Check(activations==sizes.size(),"responsive source requests changed input activation");
    // Property ownership is granular: CSS owns left/top, ordinary runtime
    // width/height changes must continue to work and retain the right margin.
    view->SetSize("Child",{50,20});const auto child=view->Rectangle("Child");
    Near(child[0],742);Near(child[1],10);Near(child[2],50);Near(child[3],20);
    view->SetPresented(false);Check(context.GetNumDocuments()==0,"responsive document leaked");
    view->SetPresented(true);context.Update();
    Check(context.GetDocument(0)->QuerySelector("[data-variant='1']")->IsVisible(),"reopen lost authored variant");
    checkLevel(-1,0,false,1);
    view->SetPresented(false);
}
}
namespace {
void RunRolePortrait(Rml::Context& context,const Fixture& fixture){
    std::ofstream(fixture.path/"layouts/RoleStateWindow.rml")<<R"(
<rml><head></head><body><div id="canvas"><div data-name="Root">
    <div data-name="RolePanel1" data-type="OiramLook/StaticImage" class="widget image">
        <img class="sprite normal" src="initial.tga"/><span class="content"></span></div>
    <div data-name="RolePanel2" data-type="OiramLook/StaticImage" data-layout-owned="image">
        <img class="sprite normal" data-variant="0" src="hd-a.tga"/><img class="sprite normal" data-variant="1" src="hd-b.tga"/></div>
    <div data-name="RolePanel3" data-type="OiramLook/StaticImage" data-layout-owned="image">
        <img class="sprite normal" src="broken-hd.tga"/></div>
</div></div></body></rml>)";
    const std::string xml=R"(<GUILayout><Window Name="Root" Type="DefaultWindow">
<Window Name="RolePanel1" Type="OiramLook/StaticImage"/><Window Name="RolePanel2" Type="OiramLook/StaticImage"/>
<Window Name="RolePanel3" Type="OiramLook/StaticImage"/></Window></GUILayout>)";
    const auto reader=[&](std::string_view member)->std::optional<std::vector<std::uint8_t>>{
        Check(member=="layouts/RoleStateWindow.xml","unexpected role portrait fixture read");
        return std::vector<std::uint8_t>(xml.begin(),xml.end());
    };
    auto page=pal4::rmlui::CreateControlPageView(context,fixture.path.generic_string(),reader,"RoleStateWindow");
    const pal4::portable::UiImage portrait{"imagesets/portrait.png",0,0,8,8,8,8};
    page->SetImage("RolePanel1",portrait);
    page->SetVariant("RolePanel1",0);
    page->SetVariant("RolePanel2",1);
    page->SetPresented(true);
    auto* document=context.GetDocument(0);
    auto* stock=document->QuerySelector("[data-name=RolePanel1] .normal");
    auto* hd=document->QuerySelector("[data-name=RolePanel2] [data-variant='1']");
    Check(stock && stock->GetAttribute<Rml::String>("src","").starts_with("pal4-ui:imagesets/portrait.png?"),"stock portrait did not retain source image");
    Check(hd && hd->IsClassSet("variant-active") && hd->GetAttribute<Rml::String>("src","")=="hd-b.tga","HD portrait variant not preserved");
    page->SetVariant("RolePanel1",3); // Immediate as well as deferred application.
    bool broken{};
    try{page->SetVariant("RolePanel3",0);}catch(const std::invalid_argument&){broken=true;}
    Check(broken,"missing HD variant was accepted as stock");
    page->SetPresented(false);
}
}
int main(){Renderer renderer;Rml::SystemInterface system;bool initialized{};
    try{Fixture fixture;Rml::SetRenderInterface(&renderer);Rml::SetSystemInterface(&system);Check(Rml::Initialise(),"RmlUi startup");initialized=true;
        auto* context=Rml::CreateContext("responsive-controls",{800,600});Check(context!=nullptr,"responsive context missing");Run(*context,fixture);RunRolePortrait(*context,fixture);
        Rml::RemoveContext("responsive-controls");Rml::Shutdown();initialized=false;
        std::cout<<"PASS declarative geometry ownership, source requests, percentage bounds, continuous resize and source-space input\n";return 0;
    }catch(const std::exception& error){if(initialized)Rml::Shutdown();std::cerr<<error.what()<<'\n';return 1;}
}
