#include "game_feedback.h"
#ifdef __APPLE__
#include "../../ports/apple/apple_player.h"
#endif
#include "core/base/diagnostic_snapshots.h"
#include "lodepng.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <random>
#include <utility>
#ifdef __SWITCH__
#include <switch.h>
#include "../../ports/switch/tap.h"
#endif

namespace pal4::sdl_game {
#ifdef __ANDROID__
bool TakeAndroidFeedbackRequest() noexcept;
void SetAndroidFeedbackVisible(bool visible);
#endif
namespace {
std::string NewReportId(){
    std::array<unsigned char,16> bytes{};
#ifdef __SWITCH__
    if(R_FAILED(csrngInitialize()))throw std::runtime_error("Switch random source unavailable");
    const auto randomResult=csrngGetRandomBytes(bytes.data(),bytes.size());
    csrngExit();
    if(R_FAILED(randomResult))throw std::runtime_error("Switch random source unavailable");
#else
    std::random_device random;
    for(auto& byte:bytes)byte=static_cast<unsigned char>(random());
#endif
    bytes[6]=(bytes[6]&0x0f)|0x40;
    bytes[8]=(bytes[8]&0x3f)|0x80;
    std::ostringstream id;
    id<<std::hex<<std::setfill('0');
    for(std::size_t i=0;i<bytes.size();++i){
        if(i==4||i==6||i==8||i==10)id<<'-';
        id<<std::setw(2)<<static_cast<unsigned>(bytes[i]);
    }
    return id.str();
}
bool ValidId(std::string_view id){
    if(id.size()!=36||id[14]!='4'||std::string_view("89ab").find(id[19])==std::string_view::npos)return false;
    for(std::size_t i=0;i<id.size();++i)
        if(i==8||i==13||i==18||i==23){
            if(id[i]!='-')return false;
        }else if(std::string_view("0123456789abcdef").find(id[i])==std::string_view::npos)return false;
    return true;
}
std::string EncodeBase64(const std::vector<std::uint8_t>& bytes){
    constexpr std::string_view alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    result.reserve((bytes.size()+2)/3*4);
    for(std::size_t i=0;i<bytes.size();i+=3){
        const auto remaining=bytes.size()-i;
        const unsigned bits=(unsigned(bytes[i])<<16)|(remaining>1?unsigned(bytes[i+1])<<8:0)|
            (remaining>2?unsigned(bytes[i+2]):0);
        result+=alphabet[(bits>>18)&63];result+=alphabet[(bits>>12)&63];
        result+=remaining>1?alphabet[(bits>>6)&63]:'=';
        result+=remaining>2?alphabet[bits&63]:'=';
    }
    return result;
}
std::string Summary(const FeedbackSnapshot& snapshot,const std::string& testerId){
    std::ostringstream info;
    info.imbue(std::locale::classic());
    info<<"测试员 "<<testerId.substr(0,8);
    if(!snapshot.version.empty())info<<" · "<<snapshot.version;
    info<<"\n界面："<<(snapshot.load?"读档":snapshot.save?"存档":snapshot.puzzle?"机关":
         snapshot.combat_selector?"战斗指令":snapshot.target?"选择目标":snapshot.combat?"战斗":
         snapshot.tutorial?"教程":snapshot.menu?"菜单":snapshot.dialogue?"对话":snapshot.title?"主菜单":"场景");
    if(!snapshot.page.empty())info<<" ("<<snapshot.page<<')';
    if(FeedbackIdentifier(snapshot.world,24)){
        info<<"\n场景："<<snapshot.world;
        if(FeedbackIdentifier(snapshot.scene,24))info<<" / "<<snapshot.scene;
        if(snapshot.story)info<<" · 剧情 "<<*snapshot.story;
    }
    if(snapshot.position&&std::ranges::all_of(*snapshot.position,[](float value){return std::isfinite(value);})){
        const auto& p=*snapshot.position;
        info<<"\n坐标："<<std::fixed<<std::setprecision(1)<<p[0]<<", "<<p[1]<<", "<<p[2];
    }
    return info.str();
}
#ifdef __SWITCH__
std::optional<std::string> SwitchText(int field){
    SwkbdConfig keyboard{};
    if(R_FAILED(swkbdCreate(&keyboard,0)))return {};
    swkbdConfigMakePresetDefault(&keyboard);
    swkbdConfigSetGuideText(&keyboard,field==1?"Tester nickname":field==3?"Marker note":"Feedback comment");
    swkbdConfigSetStringLenMax(&keyboard,field==1?64:field==3?256:400);
    std::array<char,1601> buffer{};
    const auto result=swkbdShow(&keyboard,buffer.data(),buffer.size());
    swkbdClose(&keyboard);
    if(R_FAILED(result))return {};
    return std::string(buffer.data());
}
#endif
}

GameFeedback::GameFeedback(Rml::Context& context,std::filesystem::path profile)
    :view_(context),profile_(std::move(profile)){}

void GameFeedback::LoadProfile(){
    if(!testerId_.empty())return;
    std::ifstream profile(profile_,std::ios::binary);
    if(!profile){
        auto backup=profile_;backup+=".bak";
        profile.open(backup,std::ios::binary);
    }
    std::string storedId;
    std::getline(profile,storedId);
    std::getline(profile,nickname_);
    if(nickname_.size()>256)nickname_.clear();
    testerId_=FeedbackDeviceId();
    if(!ValidId(testerId_))testerId_=ValidId(storedId)?storedId:NewReportId();
    if(storedId!=testerId_){nickname_.clear();(void)SaveProfile();}
}

bool GameFeedback::SaveProfile() const{
    std::error_code error;
    std::filesystem::create_directories(profile_.parent_path(),error);
    if(error)return false;
    const auto temp=std::filesystem::path(profile_).concat(".new");
    {
        std::ofstream out(temp,std::ios::binary|std::ios::trunc);
        out<<testerId_<<'\n'<<nickname_<<'\n';
        out.close();
        if(!out)return false;
    }
    std::filesystem::rename(temp,profile_,error);
    if(!error)return true;
    // libnx/FAT cannot replace an existing target with rename. Keep the last
    // committed profile recoverable until the new one is installed.
    error.clear();
    if(!std::filesystem::is_regular_file(profile_,error) || error)return false;
    auto backup=profile_;backup+=".bak";
    std::filesystem::remove(backup,error);
    if(error)return false;
    std::filesystem::rename(profile_,backup,error);
    if(error)return false;
    std::filesystem::rename(temp,profile_,error);
    std::error_code cleanup;
    if(error)std::filesystem::rename(backup,profile_,cleanup);
    else std::filesystem::remove(backup,cleanup);
    return !error;
}

bool GameFeedback::HandleEvent(const SDL_Event& event,SDL_Window* window){
#ifdef __ANDROID__
    const bool was_open=view_.IsOpen();
    const bool consumed=view_.HandleEvent(event,window);
    if(was_open && !view_.IsOpen())SetAndroidFeedbackVisible(false);
    return consumed;
#elif defined(__SWITCH__)
    // Feedback consumes normalized contacts before the game pointer pass.
    if ((event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP) &&
        event.button.which==SDL_TOUCH_MOUSEID) {
        SDL_Event contact{};
        contact.type=event.type==SDL_MOUSEBUTTONDOWN ? SDL_FINGERDOWN : SDL_FINGERUP;
        contact.tfinger.x=float(event.button.x)/switch_game::touchWidth;
        contact.tfinger.y=float(event.button.y)/switch_game::touchHeight;
        return view_.HandleEvent(contact,window);
    }
    return view_.HandleEvent(event,window);
#else
    return view_.HandleEvent(event,window);
#endif
}
void GameFeedback::Tick(){
#ifdef __SWITCH__
    if(const int field=view_.TakeEditField())if(auto text=SwitchText(field))view_.SetFieldText(field,std::move(*text));
#endif
    if(upload_.valid()&&upload_.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        auto result=upload_.get();
        view_.SetUploading(false);
        view_.SetResult(result.ok?"已提交，报告编号："+result.message:"提交失败，可重试："+result.message);
    }
    if(auto submission=view_.TakeSubmit())Submit(std::move(*submission));
}
bool GameFeedback::TakeCaptureRequest(){
    const bool capture=view_.TakeCaptureRequest();
#ifdef __ANDROID__
    return (TakeAndroidFeedbackRequest() || capture) && !view_.IsOpen();
#elif defined(__APPLE__)
    return (TakeAppleFeedbackRequest() || capture) && !view_.IsOpen();
#else
    return capture;
#endif
}
bool GameFeedback::IsOpen() const{return view_.IsOpen();}
void GameFeedback::Draw(int width,int height){view_.Draw(width,height);}
void GameFeedback::Open(const FeedbackSnapshot& snapshot,std::vector<std::uint8_t> rgba,int width,int height){
    LoadProfile();
    for(std::size_t i=3;i<rgba.size();i+=4)rgba[i]=255;
    pixels_=std::make_shared<const std::vector<std::uint8_t>>(std::move(rgba));
    width_=width;height_=height;
    std::ostringstream context;
    WriteFeedbackSnapshot(context,snapshot);
    context_=context.str();reportId_.clear();lastDraft_.clear();
    view_.Open(pixels_,width_,height_,Summary(snapshot,testerId_),nickname_);
#ifdef __ANDROID__
    SetAndroidFeedbackVisible(true);
#endif
    if(pixels_->empty())view_.SetResult("无法取得游戏截图，请关闭后重试。");
}

void GameFeedback::Submit(FeedbackSubmission submission){
    if(upload_.valid()||!pixels_||pixels_->empty())return;
    submission.nickname.erase(std::remove_if(submission.nickname.begin(),submission.nickname.end(),
        [](char c){return c=='\r'||c=='\n';}),submission.nickname.end());
    if(submission.nickname!=nickname_){
        auto previous=std::exchange(nickname_,submission.nickname);
        if(!SaveProfile()){
            nickname_=std::move(previous);
            view_.SetResult("本机无法保存测试员昵称，请检查存储空间。");
            return;
        }
    }
    std::ostringstream draft;
    draft.imbue(std::locale::classic());
    draft<<",\"nickname\":"<<portable::JsonText(submission.nickname)<<",\"comment\":"
         <<portable::JsonText(submission.comment)<<",\"markers\":[";
    bool first=true;
    for(const auto& point:submission.markers){
        if(!std::isfinite(point.x)||!std::isfinite(point.y)||
            point.x<0.f||point.x>1.f||point.y<0.f||point.y>1.f)continue;
        if(!first)draft<<',';
        first=false;
        draft<<"{\"x\":"<<point.x<<",\"y\":"<<point.y<<",\"label\":"<<portable::JsonText(point.label)<<'}';
    }
    draft<<"],\"context\":"<<context_;
    auto body=draft.str();
    try{
        if(body!=lastDraft_){reportId_=NewReportId();lastDraft_=body;}
        body="{\"schemaVersion\":1,\"reportId\":"+portable::JsonText(reportId_)+
            ",\"testerId\":"+portable::JsonText(testerId_)+body;
        upload_=std::async(std::launch::async,[pixels=pixels_,w=width_,h=height_,body=std::move(body)]() mutable {
            try{
                std::vector<std::uint8_t> png;
                if(lodepng::encode(png,*pixels,static_cast<unsigned>(w),static_cast<unsigned>(h)))
                    return FeedbackUploadResult{false,"无法编码截图"};
                body+=",\"screenshotPngBase64\":\""+EncodeBase64(png)+"\"}";
                return UploadGameFeedback(body);
            }catch(const std::exception& error){return FeedbackUploadResult{false,error.what()};}
        });
        view_.SetUploading(true);
        view_.SetResult("正在提交…");
    }catch(const std::exception&){view_.SetResult("暂时无法启动上传，请重试。");}
}
}
