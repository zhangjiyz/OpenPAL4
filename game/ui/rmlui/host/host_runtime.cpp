#include "ui/rmlui/host/host_runtime.h"
#include "mobile_font.h"
#include "../mobile_ui.h"
#include "../views/custom_font_catalog.h"
#include "../views/original_font_source.h"
#include "../views/font_effects.h"
#include "../views/state_image.h"
#include <RmlUi/Core.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <algorithm>
#include <cctype>
#include <iostream>
namespace pal4::rmlui {
namespace {
class System final:public Rml::SystemInterface,public OriginalFontSources {
    std::chrono::steady_clock::time_point start_=std::chrono::steady_clock::now();
    std::ofstream log_;
public:
    explicit System(const std::string& path):log_(path){if(!log_)throw std::runtime_error("cannot open RmlUi log");}
    double GetElapsedTime() override{return std::chrono::duration<double>(std::chrono::steady_clock::now()-start_).count();}
    void JoinPath(Rml::String& translated,const Rml::String& document,const Rml::String& path) override{
        // RmlUi's sample default strips a leading '/', treating it as a
        // resource-root marker. This host uses native filesystem paths, including
        // absolute paths supplied by Session for sequence animation frames.
        if(std::filesystem::path(path).is_absolute())translated=std::filesystem::path(path).lexically_normal().generic_string();
        else Rml::SystemInterface::JoinPath(translated,document,path);
    }
    bool LogMessage(Rml::Log::Type type,const Rml::String& message) override{log_<<int(type)<<": "<<message<<'\n';log_.flush();return true;}
};
bool active_host=false;
}
struct HostRuntime::Impl {
    std::string root;System system;Rml::Context* context{};bool initialized{};
    // RmlUi borrows font bytes until Shutdown, including partial-start failures.
    std::vector<std::vector<std::uint8_t>> font_bytes;
    std::unique_ptr<Rml::FontEngineInterface> mobile_font;
    std::unique_ptr<Rml::FontEffectInstancer> gradient_instancer;
    std::unique_ptr<Rml::ElementInstancer> state_image_instancer;
    static std::string AssetRoot(const std::string& assets){
#ifdef __SWITCH__
        // libnx device-qualified paths are absolute outside std::filesystem's POSIX grammar.
        if(assets.starts_with("sdmc:/") || assets.starts_with("romfs:/"))return assets;
#endif
        return std::filesystem::absolute(assets).generic_string();
    }
    Impl(std::string assets,const std::string& log,Rml::RenderInterface& renderer,portable::UiReader reader):root(AssetRoot(assets)),system(log){
        if(active_host)throw std::logic_error("only one RmlUi game host may be active");
        if(root.back()!='/')root+='/';
        try{
            Rml::SetSystemInterface(&system);Rml::SetRenderInterface(&renderer);
            if(MobileUiEnabled()){
                mobile_font=detail::CreateMobileFontEngine();
                Rml::SetFontEngineInterface(mobile_font.get());
            }
            initialized=Rml::Initialise();if(!initialized)throw std::runtime_error("RmlUi initialization failed");
            state_image_instancer=detail::CreateStateImageInstancer();
            Rml::Factory::RegisterElementInstancer("pal4-state-image",state_image_instancer.get());
            gradient_instancer=detail::CreateVerticalGradientFontEffectInstancer();
            Rml::Factory::RegisterFontEffectInstancer("vertical-gradient",gradient_instancer.get());
            if(reader){
                portable::DialogAssets source(std::move(reader));
                for(const auto* definition:{"Dialog_SIMSUN","System","SystemBold"}){
                    const auto font=source.DynamicFont(definition);
                    auto family="pal4-"+font.name;
                    std::transform(family.begin(),family.end(),family.begin(),[](unsigned char c){return char(std::tolower(c));});
                    const auto& bytes=*system.Register(source,font.member);
                    if(!Rml::LoadFontFace(Rml::Span<const Rml::byte>(bytes.data(),bytes.size()),family,Rml::Style::FontStyle::Normal,Rml::Style::FontWeight::Normal,true))
                        throw std::runtime_error("cannot load original dynamic font: "+font.member);
                }
            }else{
              std::ifstream fonts(root+"fonts.txt");std::string line;bool loaded=false;
              while(std::getline(fonts,line)){
                if(!line.empty() && line.back()=='\r')line.pop_back();
                const auto tab=line.find('\t');
                if(tab==line.npos)throw std::runtime_error("invalid font catalog");
                loaded=Rml::LoadFontFace(root+line.substr(0,tab),line.substr(tab+1),Rml::Style::FontStyle::Normal,Rml::Style::FontWeight::Normal,true)||loaded;
              }
              if(!loaded)throw std::runtime_error("no original dynamic fonts loaded");
            }
            // Project fonts are explicit aliases alongside the original game
            // fonts. Never register them as fallback or read an OS font path.
            const auto custom_catalog=root+"custom-fonts.txt";
            if(std::filesystem::exists(custom_catalog)){
                Rml::String catalog;
                if(!Rml::GetFileInterface()->LoadFile(custom_catalog,catalog))
                    throw std::runtime_error("cannot read installed custom font catalog");
                for(const auto& face:detail::ParseCustomFontCatalog(catalog)){
                    Rml::String data;
                    if(!Rml::GetFileInterface()->LoadFile(root+face.file,data)||data.empty()||data.size()>64u*1024u*1024u)
                        throw std::runtime_error("cannot read installed custom font: "+face.file);
                    font_bytes.emplace_back(data.begin(),data.end());
                    const auto& bytes=font_bytes.back();
                    if(!Rml::LoadFontFace(Rml::Span<const Rml::byte>(bytes.data(),bytes.size()),face.family,
                        Rml::Style::FontStyle::Normal,Rml::Style::FontWeight::Normal,false))
                        throw std::runtime_error("cannot load installed custom font: "+face.file);
                }
            }
            context=Rml::CreateContext("pal4-game-ui",{800,600});if(!context)throw std::runtime_error("RmlUi context creation failed");
            active_host=true;
        }catch(...){if(initialized)Rml::Shutdown();if(mobile_font)Rml::SetFontEngineInterface(nullptr);Rml::SetRenderInterface(nullptr);Rml::SetSystemInterface(nullptr);throw;}
    }
    ~Impl(){const auto removed=Rml::RemoveContext("pal4-game-ui");context=nullptr;Rml::Shutdown();system.Clear();font_bytes.clear();Rml::SetRenderInterface(nullptr);Rml::SetSystemInterface(nullptr);active_host=false;
        std::clog << "RmlUi host retirement: context_removed=" << removed << " source_font_buffers=" << font_bytes.size() << " active_host=" << active_host << '\n';}
};
HostRuntime::HostRuntime(std::string assets,const std::string& log,Rml::RenderInterface& renderer,portable::UiReader reader):impl_(std::make_unique<Impl>(std::move(assets),log,renderer,std::move(reader))){}
HostRuntime::~HostRuntime()=default;
Rml::Context& HostRuntime::Context(){return *impl_->context;}
const std::string& HostRuntime::AssetRoot() const{return impl_->root;}
}
