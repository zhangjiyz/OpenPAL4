// Access game objects only on the SDL thread. Android receives immutable snapshots.
#include "secondary_screen.h"
#include "../../android/android_surface_size.h"
#include "secondary_combat.h"
#include "render/vulkan/rmlui_combat_factory.h"
#include "render/vulkan/sdl_player_platform.h"
#include "core/session/game_session.h"
#include "ui/game/minimap.h"
#include "core/resources/package.h"
#include "core/scene/minimap_scene_ui_actions.h"
#include "core/session/modern_gamepad.h"
#include "ui/game/dialog_assets.h"
#include <fstream>

#include <android/log.h>
#include <jni.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace {
using namespace pal4::portable;
using Clock = std::chrono::steady_clock;

struct MapLayer {
    int revision{}, width{}, height{};
    std::vector<jint> pixels;
    // Records are x, y, width, height, then ARGB pixels. The actor is always first.
    std::vector<jint> symbols;

    // Map edges can curve back on themselves. Remove only connected black padding,
    // including the dark grey corner fade on the wide Qingluan Peak map.
    void trimPadding(bool fadedCorners) {
        std::vector<int> pending;
        auto visit = [&](int i) {
            const unsigned rgb = unsigned(pixels[i]) & 0x00ffffffu;
            if (!pixels[i]) return;
            if (rgb && !(fadedCorners && rgb <= 0x303030u && rgb % 0x010101u == 0)) return;
            pixels[i] = 0;
            pending.push_back(i);
        };
        for (int x = 0; x < width; ++x) {
            visit(x);
            visit((height-1)*width+x);
        }
        for (int y = 0; y < height; ++y) {
            visit(y*width);
            visit(y*width+width-1);
        }
        while (!pending.empty()) {
            const int i = pending.back();
            pending.pop_back();
            if (i%width) visit(i-1);
            if (i%width != width-1) visit(i+1);
            if (i >= width) visit(i-width);
            if (i+width < width*height) visit(i+width);
        }
    }

    // Feather the cutout into the paper only on the wide mountain backdrop.
    // Run once per source layer, before drawing any interactive map symbols.
    void softenRim() {
        constexpr std::uint8_t radius = 36;
        std::vector<std::uint8_t> distance(pixels.size(), radius);
        for (int i = 0; i < width*height; ++i) {
            if (!pixels[i]) distance[i] = 0;
            if (i >= width) distance[i] = std::min<int>(distance[i], distance[i-width]+1);
            if (i%width) distance[i] = std::min<int>(distance[i], distance[i-1]+1);
        }
        for (int i = width*height-1; i >= 0; --i) {
            if (i+width < width*height) distance[i] = std::min<int>(distance[i], distance[i+width]+1);
            if (i%width != width-1) distance[i] = std::min<int>(distance[i], distance[i+1]+1);
            const unsigned alpha = 255u*distance[i]/radius;
            pixels[i] = std::bit_cast<jint>((alpha << 24) | (unsigned(pixels[i]) & 0x00ffffffu));
        }
    }

    void addSymbol(const Texture* icon, int x, int y) {
        if (!icon || !icon->width || !icon->height || icon->width > 128 || icon->height > 128 ||
            icon->rgba.size() != size_t(icon->width) * icon->height * 4) return;
        symbols.insert(symbols.end(), {x, y, int(icon->width), int(icon->height)});
        for (size_t i = 0; i < icon->rgba.size(); i += 4) {
            const auto* p = icon->rgba.data() + i;
            symbols.push_back(std::bit_cast<jint>((unsigned(p[3]) << 24) | (p[0] << 16) | (p[1] << 8) | p[2]));
        }
    }
};

struct UiFrame {
    std::vector<std::uint8_t> pixels;
    int width, height;
};

using pal4::sdl_game::BattleHud;
using pal4::sdl_game::BattleTap;
bool battleVisible{};
int battleTicket{};
int battleMode{-1};
uint32_t battleOwner{};
BattleTap battleTap;

struct Snapshot {
    std::optional<BattleHud> battle;
    int ticket{};
    int actions{}, movementMode{};
    std::shared_ptr<const UiFrame> ui;
    std::string title;
    std::shared_ptr<const MapLayer> layer;
    int x{-1}, y{-1};
    float rotation{};
    int leader{-1};
};

std::mutex guard;
std::shared_ptr<const Snapshot> pending, lastBattle;
std::atomic<bool> enabled{false};
// Invalidate work still running on the SDL thread when a Presentation is replaced.
std::atomic<unsigned> displayGeneration{0};
unsigned frameGeneration{}; // SDL thread only
std::atomic<int> action{0};
constexpr bool IsMenuTab(int value) { return value >= 1 && value <= 7; }
// The stick temporarily changes the actor's mode when walking or turning.
// Keep the selected maximum separate so the next tap advances the right mode.
std::atomic<int> movementMode{2};
pal4::android::SurfaceSize panelSize;
// Only the SDL thread reads and writes this frame state.
bool routed = false;
bool fieldHudHidden = false;
bool fieldInteraction = false;
std::shared_ptr<const UiFrame> latestUi;

struct MapCache {
    const Texture* source{};
    std::string scene;
    std::vector<MinimapIcon> icons;
    int revision{};
    bool masked{};
    std::shared_ptr<const MapLayer> image;
    Clock::time_point nextMaskCheck{};

    void clear() {
        source = nullptr;
        image.reset();
        scene.clear();
        icons.clear();
    }

    void update(const SceneMinimap& map, const std::string& key, Clock::time_point now) {
        const auto* texture = map.ActiveImage();
        if (!texture || !texture->width || !texture->height ||
            texture->width > 4096 || texture->height > 4096 ||
            texture->rgba.size() != size_t(texture->width) * texture->height * 4 ||
            texture->rgba.size() > 16u * 1024 * 1024) {
            clear();
            return;
        }
        const bool mask = map.DisplayMode() == 2;
        const auto& rgba = texture->rgba;
        const auto markers = map.Icons();
        const auto sameIcon = [](const MinimapIcon& a, const MinimapIcon& b) {
            return a.x == b.x && a.y == b.y && a.image == b.image;
        };
        if (image && source == texture && scene == key && masked == mask &&
            texture->width == image->width && texture->height == image->height &&
            std::equal(markers.begin(), markers.end(), icons.begin(), icons.end(), sameIcon)) {
            if (!mask || now < nextMaskCheck) return;
            nextMaskCheck = now + std::chrono::milliseconds(400);
            // Revealing the fog changes only the alpha of the original layer.
            size_t i = 0;
            while (i < image->pixels.size() && (unsigned(image->pixels[i]) >> 24) == rgba[4*i+3]) ++i;
            if (i == image->pixels.size()) return;
        }
        auto layer = std::make_shared<MapLayer>();
        layer->width = texture->width;
        layer->height = texture->height;
        layer->revision = ++revision;
        layer->pixels.resize(rgba.size()/4);
        for (size_t i = 0; i < layer->pixels.size(); ++i) {
            const auto* p = rgba.data() + 4*i;
            const unsigned alpha = mask ? p[3] : 255;
            layer->pixels[i] = std::bit_cast<jint>((alpha << 24) | (p[0] << 16) | (p[1] << 8) | p[2]);
        }
        if (!mask) {
            const bool peak = key == "Q01/Q01";
            layer->trimPadding(peak);
            if (peak) layer->softenRim();
        }
        layer->addSymbol(map.PlayerImage(), 0, 0);
        if (layer->symbols.empty()) layer->symbols.resize(4);
        for (const auto& marker : markers) {
            if (layer->symbols.size() >= 1024 * 1024) break;
            layer->addSymbol(map.IconImage(marker.image), marker.x, marker.y);
        }
        icons.assign(markers.begin(), markers.end());
        image = std::move(layer);
        scene = key;
        source = texture;
        masked = mask;
        nextMaskCheck = now + std::chrono::milliseconds(400);
    }
};
}

namespace pal4::sdl_game {
bool SecondaryActive() noexcept { return enabled.load(); }
bool SecondaryFieldHudHidden() noexcept { return fieldHudHidden; }

void AdvanceSecondaryMovement(portable::ChapterHost& host) {
    struct Movement final : IMinimapSceneUiRunModeRuntime {
        ChapterHost& host;
        explicit Movement(ChapterHost& h) : host(h) {}
        std::uint32_t ActorControl() override { return 1; }
        std::int32_t ActorControlMode(std::uint32_t) override { return movementMode.load(); }
        void SetActorControlMode(std::uint32_t, std::uint32_t, std::int32_t mode) override {
            host.controller.SetMovementMode(mode);
            movementMode.store(mode);
        }
        void UpdateCharacterMovementState(std::uint32_t) override { host.hud_movement->Update(); }
    } runtime(host);
    MinimapSceneUiActions::AdvanceRunMode(1, 0, runtime);
}

void LimitSecondaryMovement(portable::ModernGamepadPlan& plan) noexcept {
    if (!SecondaryActive()) return;
    const auto limit = movementMode.load();
    if (limit == 2) return;
    const float maxSpeed = limit == 0 ? .4f : 1.f;
    if (plan.speed_multiplier > maxSpeed) {
        plan.mode = limit;
        plan.speed_multiplier = maxSpeed;
        plan.animation_multiplier = 1.f;
    }
}

bool SecondaryMenuVisible() noexcept { return SecondaryActive() && bool(latestUi); }

bool SecondaryMenuSize(int& width, int& height) noexcept {
    if (!SecondaryMenuVisible()) return false;
    width = latestUi->width;
    height = latestUi->height;
    return true;
}

bool BeginSecondaryMenu(vulkan::SdlPlayerPlatform& platform, const std::function<void()>& prepare) {
    int w{}, h{};
    if (!SecondaryActive() || !panelSize.Read(w,h)) return false;
    const VkExtent2D size{unsigned(w),unsigned(h)};
    static VkExtent2D previous{};
    static Clock::time_point next;
    const auto now = Clock::now();
    std::function<void(std::vector<std::uint8_t>,int,int)> deliver;
    if (!latestUi || previous.width != size.width || previous.height != size.height || now >= next) {
        previous = size;
        deliver = [](auto data, int width, int height) {
            latestUi = std::make_shared<UiFrame>(UiFrame{std::move(data),width,height});
        };
        next = now + std::chrono::milliseconds(60);
    }
    return platform.BeginSecondaryMenu(size,prepare,std::move(deliver),routed);
}

BattleViewport SecondaryBattleViewport() noexcept {
    int w{},h{};
    if(!SecondaryActive() || !panelSize.Read(w,h))return {};
    return {FittedBattleWidth(w,h),h};
}
bool SecondaryCombatVisible() noexcept { return SecondaryActive() && battleVisible; }

static void ProcessBattleTap(vulkan::RmlCombatFactory* factory) {
    BattleTap tap;
    {
        std::lock_guard lock(guard);
        tap=battleTap;
        battleTap={};
    }
    if(!tap.kind || !factory || !SecondaryCombatVisible())return;
    BattleHud hud;
    if(factory->ReadBattleHud(hud) && hud.active==battleOwner && hud.mode==battleMode)
        factory->HandleBattleTap(tap);
}

SecondaryFrame BeginSecondaryFrame(const portable::ChapterHost& host, bool usePhysicalPad,
                                   vulkan::RmlCombatFactory* factory) {
    static bool restoreFieldHud = false;
    const auto generation = displayGeneration.load();
    if (frameGeneration != generation) {
        frameGeneration = generation;
        restoreFieldHud = false;
        latestUi.reset();
        battleVisible = false;
        routed = false;
    }
    SecondaryFrame frame{SecondaryActive(), action.exchange(0)};
    // Input permissions are sampled before the Rml HUD's Sync(). On the first
    // unlocked frame the shortcut page may still be hidden from the last frame.
    const bool locked = !host.scene_ui.hud_visible && host.machine_services &&
                        host.machine_services->ControlLocked();
    fieldInteraction = frame.active && (locked || restoreFieldHud ||
        (host.interaction_hints && host.interaction_hints->View().visible));
    restoreFieldHud = frame.active && locked;
    if (fieldInteraction) frame.action = 0;
    if (frame.active && factory) ProcessBattleTap(factory);
    fieldHudHidden = frame.active && usePhysicalPad && !host.scene_ui.jump_hint_visible &&
        !host.scene_ui.progress_visible && !(host.ui_countdown && !host.ui_countdown->Text().empty());
    return frame;
}

void PublishSecondaryScreen(const portable::ChapterHost* host, unsigned actions,
                            vulkan::RmlCombatFactory* factory) noexcept {

    const bool menu = routed;
    routed = false;
    if (!menu || !enabled.load()) latestUi.reset();
    static MapCache cache;
    static Clock::time_point next{};
    if (!enabled.load() || displayGeneration.load() != frameGeneration) {
        battleVisible=false;
        if (cache.image) cache.clear();
        return;
    }
    const auto now = Clock::now();
    static bool previous;
    static std::weak_ptr<const UiFrame> sent;
    const auto state = host && host->application_states ? host->application_states->CurrentStateId() : 0u;
    // Field permissions are sampled before the scene HUD is restored. Keep the
    // last menu frame until the next sample, even if it legitimately allows nothing.
    if (previous && !menu && state == 1) {
        previous = false;
        next = {};
        return;
    }
    if (battleVisible==(state==3) && menu == previous && (latestUi ? latestUi == sent.lock() : now < next)) return;
    previous = menu;
    sent = latestUi;
    next = now + std::chrono::milliseconds(state==3?32:80);
    try {
        auto frame = std::make_shared<Snapshot>();
        frame->actions = int(actions);
        frame->movementMode = movementMode.load();
        frame->ui = latestUi;
        if(!latestUi && state==3 && factory){
            auto& hud=frame->battle.emplace();
            if(!factory->ReadBattleHud(hud))frame->battle.reset();
            else factory->CaptureBattleWindow(hud);
        }
        battleVisible=frame->battle.has_value();
        if (latestUi || battleVisible) {
            std::lock_guard lock(guard);
            if (enabled.load() && displayGeneration.load() == frameGeneration) {
                if(frame->battle) {
                    const auto& b=*frame->battle;
                    if(lastBattle && lastBattle->battle==frame->battle)return;
                    // A fresh animation frame must not invalidate an in-progress ending tap.
                    const bool windowChanged=b.mode>=BattleHud::magic && b.mode<=BattleHud::item && b.window && (!lastBattle || lastBattle->battle->window!=b.window);
                    lastBattle=frame;
                    if(b.mode!=battleMode || b.active!=battleOwner || windowChanged){
                        battleMode=b.mode;
                        battleOwner=b.active;
                        ++battleTicket;
                        battleTap={};
                    }
                    frame->ticket=battleTicket;
                }
                pending = std::move(frame);
            }
            return;
        }

        if (host && state == 1 && host->arena) {
            // MapPanel reserves -1 for a transient input lock. Zero is still a
            // genuine update (e.g. a cutscene with no available controls).
            if (fieldInteraction) frame->actions = -1;
            const auto& desc = host->arena->description;
            frame->title = desc.title.empty() ? desc.world + "/" + desc.scene : desc.title;
            if (host->minimap) {
                const auto& map = *host->minimap;
                cache.update(map, desc.world + "/" + desc.scene, now);
                frame->layer = cache.image;
                const auto& player = map.Player();
                if (player.valid) {
                    frame->x = player.grid_x;
                    frame->y = player.grid_y;
                    frame->rotation = -std::bit_cast<float>(player.direction_bits[1]);
                }
            } else cache.clear();
            if (host->players.Prepared() && !host->players.GraphicsSuspended() && host->players.Leader() < 4)
                frame->leader = int(host->players.Leader());
        } else {
            cache.clear();
            if (state == 3) frame->title = "战斗中";
        }
        std::lock_guard lock(guard);
        if (displayGeneration.load() != frameGeneration) return;
        lastBattle.reset();
        battleMode=-1;
        battleTap={};
        // An older field snapshot cannot acknowledge a tab the SDL thread
        // has not consumed yet. If opening is refused, its next map frame can.
        if (enabled.load() && !IsMenuTab(action.load())) pending = std::move(frame);
    } catch (const std::exception& e) {
        std::lock_guard lock(guard);
        if (displayGeneration.load() != frameGeneration) return;
        enabled.store(false);
        __android_log_print(ANDROID_LOG_WARN, "PAL4", "Secondary display paused: %s", e.what());
    }
}
}

extern "C" JNIEXPORT jint JNICALL Java_org_pal4_port_SecondaryScreen_nativeEnable(
    JNIEnv*, jclass, jboolean active, jint selectedMode) {
    std::lock_guard lock(guard);
    pending.reset();
    lastBattle.reset();
    ++battleTicket;
    battleTap={};
    action.store(0);
    if (active) movementMode.store(selectedMode);
    panelSize.Set(0,0);
    enabled.store(active == JNI_TRUE);
    ++displayGeneration;
    return movementMode.load();
}

extern "C" JNIEXPORT void JNICALL Java_org_pal4_port_SecondaryScreen_nativeAction(
    JNIEnv*, jclass, jint value) {
    if (value < 1 || value > 11) return;
    std::lock_guard lock(guard);
    if (!enabled.load()) return;
    if (IsMenuTab(value) && pending && !pending->ui && !pending->battle) pending.reset();
    action.store(value);
}

extern "C" JNIEXPORT void JNICALL Java_org_pal4_port_BattlePanel_nativeTap(
    JNIEnv*, jclass, jint ticket, jint kind, jint value, jint actor) {
    std::lock_guard lock(guard);
    // A quick tap can finish before the SDL thread sees the press.
    // The release also handles a complete tap in that case.
    if(enabled.load() && ticket==battleTicket && (!battleTap.kind || battleTap.kind==BattleTap::press))
        battleTap={kind,value,uint32_t(actor)};
}

namespace {
// Compact array payload, decoded in BattlePanel.Frame. Never hold the snapshot
// mutex across a call to Java. Token values are opaque game ids.
void DeliverBattle(JNIEnv* env,jobject receiver,jclass type,const BattleHud& b,int ticket){
    auto method=env->GetMethodID(type,"receiveBattle","([I[Ljava/lang/String;Ljava/nio/ByteBuffer;)V");
    if(!method)return;
    std::vector<jint> numbers{ticket,b.mode,int(b.active),int(b.selectedTarget),b.selected,b.enabled,
                              b.tab,int(b.actors.size()),b.window?b.window->width:0,b.window?b.window->height:0};
    std::vector<const std::string*> labels{&b.area};
    for(const auto& a:b.actors){
        numbers.insert(numbers.end(),{int(a.token),a.role,a.hp,a.maxHp,a.rage,a.mp,a.maxMp,
                                      a.progress,a.reserve,a.eligible,a.canSwap,a.dead});
        labels.push_back(&a.icon);
        labels.push_back(&a.description);
    }
    auto data=env->NewIntArray(numbers.size());
    if(!data)return;
    env->SetIntArrayRegion(data,0,numbers.size(),numbers.data());
    auto strings=env->NewObjectArray(labels.size(),env->FindClass("java/lang/String"),nullptr);
    if(!strings)return;
    for(size_t i=0;i<labels.size();++i){
        auto s=env->NewStringUTF(labels[i]->c_str());
        if(!s)return;
        env->SetObjectArrayElement(strings,i,s);
        env->DeleteLocalRef(s);
        if(env->ExceptionCheck())return;
    }
    jobject pixels=nullptr;
    if(b.window){
        const auto& bytes=b.window->pixels;
        pixels=env->NewDirectByteBuffer(const_cast<std::uint8_t*>(bytes.data()),bytes.size());
        if(!pixels)return;
    }
    env->CallVoidMethod(receiver,method,data,strings,pixels);
}
}

static void DeliverPendingFrame(
    JNIEnv* env, jobject receiver, jint previous) {
    std::shared_ptr<const Snapshot> frame;
    {
        std::lock_guard lock(guard);
        frame.swap(pending);
    }
    if (!frame) return;
    const auto& layer = frame->layer;
    const auto type = env->GetObjectClass(receiver);
    if (!type) return;
    if(frame->battle){DeliverBattle(env,receiver,type,*frame->battle,frame->ticket);return;}
    if (const auto& ui = frame->ui) {
        const auto method = env->GetMethodID(type, "receiveUi", "(IILjava/nio/ByteBuffer;)V");
        if (!method) return;
        // The Java callback copies this buffer into its bitmap before returning.
        auto buffer = env->NewDirectByteBuffer(const_cast<std::uint8_t*>(ui->pixels.data()),ui->pixels.size());
        if (buffer) env->CallVoidMethod(receiver,method,ui->width,ui->height,buffer);
        return;
    }
    const auto deliver = env->GetMethodID(type, "receive", "(Ljava/lang/String;IIIFIII[I[III)V");
    if (!deliver) return;
    const auto title = env->NewStringUTF(frame->title.c_str());
    if (!title) return;
    jintArray pixels = nullptr, symbols = nullptr;
    if (layer && layer->revision != previous) {
        pixels = env->NewIntArray(layer->pixels.size());
        if (!pixels) return;
        env->SetIntArrayRegion(pixels, 0, layer->pixels.size(), layer->pixels.data());
        if (env->ExceptionCheck()) return;
        symbols = env->NewIntArray(layer->symbols.size());
        if (!symbols) return;
        env->SetIntArrayRegion(symbols, 0, layer->symbols.size(), layer->symbols.data());
    }
    if (!env->ExceptionCheck())
        env->CallVoidMethod(receiver, deliver, title, frame->leader, frame->x, frame->y, frame->rotation,
                            layer ? layer->revision : 0, layer ? layer->width : 0, layer ? layer->height : 0, pixels, symbols, frame->actions, frame->movementMode);
}

// A skipped frame is normal. Only a stopped producer should close the Presentation.
extern "C" JNIEXPORT jboolean JNICALL Java_org_pal4_port_SecondaryScreen_nativePoll(
    JNIEnv* env, jobject receiver, jint previous, jint width, jint height) {
    if (!enabled.load()) return JNI_FALSE;
    try {
        panelSize.Set(width,height);
        DeliverPendingFrame(env, receiver, previous);
        return enabled.load() ? JNI_TRUE : JNI_FALSE;
    } catch (const std::exception& e) {
        __android_log_print(ANDROID_LOG_WARN, "PAL4", "Secondary delivery failed: %s", e.what());
        return JNI_FALSE;
    }
}

// Older UI exports include only walking and Tianhe's skill. Read the shared
// atlas once on the artwork worker, in movement mode and then ROLE_ID order.
extern "C" JNIEXPORT jbyteArray JNICALL Java_org_pal4_port_MapArtwork_nativeShortcutAtlas(
    JNIEnv* env, jclass, jstring path, jintArray bounds) {
    // Match BindSceneSkillButton: Mengli and Ziying are reversed in the atlas.
    constexpr std::array keys{"zou", "pao", "kuaipao", "dituanniuxiangzi1",
        "dituanniuxiangzi2", "dituanniuxiangzi4", "dituanniuxiangzi3"};
    constexpr jsize count = keys.size() * 4;
    if (!path || !bounds || env->GetArrayLength(bounds) != count) return nullptr;
    const auto* name = env->GetStringUTFChars(path, nullptr);
    if (!name) return nullptr;
    std::ifstream input(name, std::ios::binary);
    env->ReleaseStringUTFChars(path, name);
    if (!input) return nullptr;
    try {
        PackageReader archive(input);
        DialogAssets assets([&](std::string_view member) {
            std::string key(member);
            std::replace(key.begin(), key.end(), '/', '\\');
            return archive.ReadIfPresent(key, 8u*1024*1024);
        });
        std::string atlas;
        jint boxes[count];
        int i = 0;
        for (auto key : keys) {
            const auto icon = assets.Image("imagesets/zhujiemian_0.imageset", key);
            if (!atlas.empty() && atlas != icon.member) return nullptr;
            atlas = icon.member;
            boxes[i++] = icon.x;
            boxes[i++] = icon.y;
            boxes[i++] = icon.width;
            boxes[i++] = icon.height;
        }
        const auto data = assets.Read(atlas);
        auto result = env->NewByteArray(data.size());
        if (!result) return nullptr;
        env->SetIntArrayRegion(bounds, 0, count, boxes);
        env->SetByteArrayRegion(result, 0, data.size(), reinterpret_cast<const jbyte*>(data.data()));
        return result;
    } catch (const std::exception& e) {
        __android_log_print(ANDROID_LOG_WARN, "PAL4", "Shortcut icons unavailable: %s", e.what());
        return nullptr;
    }
}
