// Access game objects only on the SDL thread. Android receives immutable snapshots.
#include "secondary_screen.h"
#include "render/vulkan/sdl_player_platform.h"
#include "core/session/game_session.h"
#include "ui/game/minimap.h"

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
};

struct UiFrame {
    std::vector<std::uint8_t> pixels;
    int width, height;
};

struct Snapshot {
    int actions{};
    std::shared_ptr<const UiFrame> ui;
    std::string title;
    std::shared_ptr<const MapLayer> layer;
    int x{-1}, y{-1};
    float rotation{};
    // Each row is slot, level, HP, max HP, rage, MP, max MP.
    std::vector<jint> party;
};

std::mutex guard;
std::shared_ptr<const Snapshot> pending;
std::atomic<bool> enabled{false};
std::atomic<int> action{0};
std::atomic<int> menuUnits{0};
bool routed = false;
std::shared_ptr<const UiFrame> latestUi;

struct MapCache {
    const Texture* source{};
    std::string scene;
    int revision{};
    bool masked{};
    std::shared_ptr<const MapLayer> image;
    Clock::time_point nextMaskCheck{};

    void clear() {
        source = nullptr;
        image.reset();
        scene.clear();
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
        if (image && source == texture && scene == key && masked == mask &&
            texture->width == image->width && texture->height == image->height) {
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
int TakeSecondaryAction() noexcept { return action.exchange(0); }

bool SecondaryMenuVisible() noexcept { return SecondaryActive() && bool(latestUi); }

bool BeginSecondaryMenu(vulkan::SdlPlayerPlatform& platform) {
    const int units = menuUnits.load();
    if (!SecondaryActive() || units<=0) return false;
    static Clock::time_point next;
    const auto now = Clock::now();
    std::function<void(std::vector<std::uint8_t>,int,int)> deliver;
    if (!latestUi || latestUi->width != units*4 || now >= next) {
        deliver = [](auto data, int width, int height) {
            latestUi = std::make_shared<UiFrame>(UiFrame{std::move(data),width,height});
        };
        next = now + std::chrono::milliseconds(60);
    }
    return platform.BeginSecondaryMenu(units,std::move(deliver),routed);
}

void PublishSecondaryScreen(const portable::ChapterHost* host, unsigned actions) noexcept {
    const bool menu = routed;
    routed = false;
    if (!menu || !enabled.load()) latestUi.reset();
    static MapCache cache;
    static Clock::time_point next{};
    if (!enabled.load(std::memory_order_relaxed)) {
        if (cache.image) cache.clear();
        return;
    }
    const auto now = Clock::now();
    static bool previous;
    static std::weak_ptr<const UiFrame> sent;
    if (menu == previous && (latestUi ? latestUi == sent.lock() : now < next)) return;
    previous = menu;
    sent = latestUi;
    next = now + std::chrono::milliseconds(80);
    try {
        auto frame = std::make_shared<Snapshot>();
        frame->actions = int(actions);
        frame->ui = latestUi;
        if (latestUi) {
            std::lock_guard lock(guard);
            if (enabled.load()) pending = std::move(frame);
            return;
        }
        const auto state = host && host->application_states ? host->application_states->CurrentStateId() : 0u;
        if (host && state == 1 && host->arena) {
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
                    // The original actor sprite points down at zero yaw. Our path points up.
                    frame->rotation = 180.f - std::bit_cast<float>(player.direction_bits[1]);
                }
            } else cache.clear();
            if (host->players.Prepared() && !host->players.GraphicsSuspended()) {
                const auto& slots = host->players.Slots();
                std::array<int,4> order{0,1,2,3};
                std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
                    return std::bit_cast<int>(slots[a].script_index) < std::bit_cast<int>(slots[b].script_index);
                });
                for (int i : order) {
                    if (!slots[i].inventory_enabled) continue;
                    const auto& p = slots[i].progress;
                    frame->party.insert(frame->party.end(), {i, p.level, p.hp, int(p.effective.core[0]),
                                                             p.rage, p.mp, int(p.effective.core[2])});
                }
            }
        } else {
            cache.clear();
            if (state == 3) frame->title = "战斗中";
        }
        std::lock_guard lock(guard);
        if (enabled.load()) pending = std::move(frame);
    } catch (const std::exception& e) {
        enabled.store(false);
        __android_log_print(ANDROID_LOG_WARN, "PAL4", "Secondary display paused: %s", e.what());
    }
}
}

extern "C" JNIEXPORT void JNICALL Java_org_pal4_port_SecondaryScreen_nativeEnable(
    JNIEnv*, jclass, jboolean active) {
    std::lock_guard lock(guard);
    pending.reset();
    action.store(0);
    menuUnits.store(0);
    enabled.store(active == JNI_TRUE);
}

extern "C" JNIEXPORT void JNICALL Java_org_pal4_port_SecondaryScreen_nativeAction(
    JNIEnv*, jclass, jint value) {
    if (enabled.load() && value >= 1 && value <= 10) action.store(value);
}

extern "C" JNIEXPORT void JNICALL Java_org_pal4_port_SecondaryScreen_nativePoll(
    JNIEnv* env, jobject receiver, jint previous, jint units) {
    if (units > 0) menuUnits.store(units);
    std::shared_ptr<const Snapshot> frame;
    {
        std::lock_guard lock(guard);
        frame.swap(pending);
    }
    if (!frame) return;
    const auto& layer = frame->layer;
    const auto type = env->GetObjectClass(receiver);
    if (!type) return;
    if (const auto& ui = frame->ui) {
        const auto method = env->GetMethodID(type, "receiveUi", "(IILjava/nio/ByteBuffer;)V");
        if (!method) return;
        // The Java callback copies this buffer into its bitmap before returning.
        auto buffer = env->NewDirectByteBuffer(const_cast<std::uint8_t*>(ui->pixels.data()),ui->pixels.size());
        if (buffer) env->CallVoidMethod(receiver,method,ui->width,ui->height,buffer);
        return;
    }
    const auto deliver = env->GetMethodID(type, "receive", "(Ljava/lang/String;[IIIFIII[II)V");
    if (!deliver) return;
    const auto title = env->NewStringUTF(frame->title.c_str());
    if (!title) return;
    const auto party = env->NewIntArray(frame->party.size());
    if (!party) return;
    if (!frame->party.empty()) env->SetIntArrayRegion(party, 0, frame->party.size(), frame->party.data());
    jintArray pixels = nullptr;
    if (layer && layer->revision != previous) {
        pixels = env->NewIntArray(layer->pixels.size());
        if (!pixels) return;
        env->SetIntArrayRegion(pixels, 0, layer->pixels.size(), layer->pixels.data());
    }
    if (!env->ExceptionCheck())
        env->CallVoidMethod(receiver, deliver, title, party, frame->x, frame->y, frame->rotation,
                            layer ? layer->revision : 0, layer ? layer->width : 0, layer ? layer->height : 0, pixels, frame->actions);
}
