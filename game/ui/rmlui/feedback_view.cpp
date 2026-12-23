#include "feedback_view.h"
#include <RmlUi/Core.h>
#include <RmlUi/Core/ElementInstancer.h>
#include <RmlUi/Core/MeshUtilities.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace pal4::sdl_game {
namespace {
std::string Escape(const std::string &s) {
    std::string r;
    for (char c : s) {
        switch (c) {
        case '&':
            r += "&amp;";
            break;
        case '<':
            r += "&lt;";
            break;
        case '>':
            r += "&gt;";
            break;
        default:
            r += c;
        }
    }
    return r;
}
// Count Unicode scalar starts, as used by the server's character limits.
std::size_t Utf8Count(const std::string &s) {
    return std::count_if(s.begin(), s.end(),
                         [](char c) { return (static_cast<unsigned char>(c) & 0xc0) != 0x80; });
}
std::string LimitText(const std::string &value, std::size_t limit, bool single_line) {
    std::string out;
    std::size_t count = 0;
    for (std::size_t i = 0; i < value.size();) {
        const auto start = i++;
        while (i < value.size() && (static_cast<unsigned char>(value[i]) & 0xc0) == 0x80)
            ++i;
        if (single_line && (value[start] == '\n' || value[start] == '\r'))
            continue;
        if (count++ == limit)
            break;
        out.append(value, start, i - start);
    }
    return out;
}
void Backspace(std::string &s) {
    if (s.empty())
        return;
    auto i = s.size() - 1;
    while (i && (static_cast<unsigned char>(s[i]) & 0xc0) == 0x80)
        --i;
    s.erase(i);
}
class Preview final : public Rml::Element {
  public:
    explicit Preview(const Rml::String &tag) : Element(tag) {}
    std::shared_ptr<const std::vector<std::uint8_t>> pixels;
    int w{}, h{};
    Rml::CallbackTexture texture;
    Rml::Geometry geometry;
    Rml::Vector2f size{};
    void OnRender() override {
        auto *render = GetRenderManager();
        const auto area = GetBox().GetSize(Rml::BoxArea::Content);
        if (!render || !pixels || w <= 0 || h <= 0 || pixels->size() != std::size_t(w) * std::size_t(h) * 4 ||
            area.x <= 0 || area.y <= 0)
            return;
        if (!texture) {
            auto p = pixels;
            const Rml::Vector2i dim{w, h};
            texture = render->MakeCallbackTexture(
                [p, dim](const Rml::CallbackTextureInterface &t) { return t.GenerateTexture(*p, dim); });
        }
        if (!geometry || size != area) {
            Rml::Mesh mesh;
            Rml::MeshUtilities::GenerateQuad(mesh, {}, area, {255, 255, 255, 255}, {0, 0}, {1, 1});
            geometry = render->MakeGeometry(std::move(mesh));
            size = area;
        }
        geometry.Render(GetAbsoluteOffset(Rml::BoxArea::Content), texture);
    }
};
constexpr const char *markup = R"RML(<rml><head><style>
body { margin:0; font-family:pal4-system; color:#e8f0e8; } .box { position:absolute; box-sizing:border-box; } #launch {background-color:#29443cee; border:1px #99c8ad; text-align:center; border-radius:8px;} #shade {background-color:#101b1de6;} #panel {background-color:#20342f; border:2px #789e84; border-radius:8px;} .button {background-color:#385a4b; border:1px #8aac92; text-align:center;} .field {background-color:#101f1b; border:1px #71917a; overflow:hidden;} #summary {color:#b7cabb; overflow:hidden; white-space:pre-wrap;} #comment {white-space:pre-wrap;} .marker {background-color:#d64438; color:white; text-align:center; border-radius:50%;} #status {color:#e9d9a4;}
</style></head><body><div id="launch" class="box">问题反馈</div><div id="shade" class="box"></div><div id="panel" class="box"></div><div id="title" class="box">问题反馈</div><div id="preview" class="box"></div><div id="markers" class="box"></div><div id="hint" class="box">点击截图添加标记</div><div id="marker-note" class="box field"></div><div id="nickname" class="box field"></div><div id="comment" class="box field"></div><div id="summary" class="box"></div><div id="status" class="box"></div><div id="undo" class="box button">撤销标记</div><div id="cancel" class="box button">关闭</div><div id="submit" class="box button">提交</div></body></rml>)RML";
struct Rect {
    float x{}, y{}, w{}, h{};
    bool Has(float a, float b) const { return a >= x && a < x + w && b >= y && b < y + h; }
};
void Place(Rml::Element *e, Rect r, int font = 0) {
    auto px = [](float x) { return std::to_string(x) + "px"; };
    e->SetProperty("left", px(r.x));
    e->SetProperty("top", px(r.y));
    e->SetProperty("width", px(r.w));
    e->SetProperty("height", px(r.h));
    if (font)
        e->SetProperty("font-size", px(float(font)));
}
} // namespace
struct FeedbackView::Impl {
    Rml::Context *context{};
    Rml::ElementDocument *doc{};
    Preview *preview{};
    std::string context_name;
    bool open{}, capture{}, uploading{}, owns_text{}, down{}, controller_back{}, placing{}, dirty{true},
        finger_active{};
    SDL_FingerID finger_id{};
    SDL_TouchID touch_id{};
    float down_x{}, down_y{};
    int controller_selection{}, selected_marker{-1};
    float cursor_x{.5f}, cursor_y{.5f};
    int width{800}, height{600}, field{}, edit_request{};
    Rect launch, picture, nick, comment, marker_note, undo, cancel, submit;
    std::string nickname, text, summary, status;
    std::vector<FeedbackMarker> markers;
    std::optional<FeedbackSubmission> pending;
    Impl() {
        static unsigned counter{};
        context_name = "pal4-feedback-" + std::to_string(++counter);
        context = Rml::CreateContext(context_name, {800, 600});
        if (!context)
            throw std::runtime_error("cannot create feedback context");
        try {
            doc = context->LoadDocumentFromMemory(markup);
            if (!doc)
                throw std::runtime_error("cannot create feedback document");
#ifdef __APPLE__
            doc->GetElementById("submit")->SetInnerRML("提交到服务器");
#endif
            auto *holder = doc->GetElementById("preview");
            static Rml::ElementInstancerGeneric<Preview> instancer;
            auto child = instancer.InstanceElement(holder, "feedback-preview", {});
            child->SetInstancer(&instancer);
            child->SetProperty("position", "absolute");
            child->SetProperty("width", "100%");
            child->SetProperty("height", "100%");
            preview = static_cast<Preview *>(holder->AppendChild(std::move(child)));
            doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        } catch (...) {
            Rml::RemoveContext(context_name);
            throw;
        }
    }
    ~Impl() {
        StopText();
        if (context)
            Rml::RemoveContext(context_name);
    }
    void StopText() {
        if (owns_text) {
            SDL_StopTextInput();
            owns_text = false;
        }
    }
    void Focus(int f, SDL_Window *window = nullptr) {
        field = f;
        edit_request = f;
        if (!f) {
            StopText();
            return;
        }
#if defined(__ANDROID__) || defined(PAL4_IOS)
        // SDL enables the text events at video startup without opening the
        // soft keyboard. Input-active and keyboard-shown are independent.
        int ww = 0, wh = 0;
        if (window)
            SDL_GetWindowSize(window, &ww, &wh);
        if (ww > 0 && wh > 0) {
            const auto &rect = f == 1 ? nick : f == 2 ? comment : marker_note;
            const SDL_Rect ime{int(rect.x * ww / width), int(rect.y * wh / height),
                               std::max(1, int(rect.w * ww / width)),
                               std::max(1, int(rect.h * wh / height))};
            SDL_SetTextInputRect(&ime);
        }
        // Claim the editor even if physical keyboard input was already on.
        // Tapping a field again reopens the keyboard after Android Back.
        if (!SDL_IsTextInputActive() || !window || !SDL_IsScreenKeyboardShown(window))
            SDL_StartTextInput();
        owns_text = true;
#else
        (void)window;
        if (!SDL_IsTextInputActive()) {
            SDL_StartTextInput();
            owns_text = true;
        }
#endif
    }
    void Layout() {
        float s = std::max(.25f, std::min(width / 1000.f, height / 700.f));
        float pw = std::min(width - 16.f, 920 * s), ph = std::min(height - 16.f, 660 * s),
              x = (width - pw) / 2, y = (height - ph) / 2;
        float pad = 16 * s;
        int fs = std::max(12, int(18 * s));
        float button = 38 * s;
#if defined(__ANDROID__) || defined(__APPLE__)
        launch = {}; // The draggable Activity menu owns the only launch target.
#else
        launch = {width / 2.f - 62 * s, 4 * s, 124 * s, 32 * s};
#endif
        Place(doc->GetElementById("launch"), launch, fs);
        Place(doc->GetElementById("shade"), {0, 0, float(width), float(height)});
        Place(doc->GetElementById("panel"), {x, y, pw, ph});
        Place(doc->GetElementById("title"), {x + pad, y + pad, pw - 2 * pad, 30 * s}, fs + 3);
        float availableW = pw * .57f - pad * 1.5f, availableH = ph - 190 * s;
        float aspect = preview->w > 0 && preview->h > 0 ? float(preview->w) / preview->h : 16.f / 9;
        float iw = availableW, ih = iw / aspect;
        if (ih > availableH) {
            ih = availableH;
            iw = ih * aspect;
        }
        picture = {x + pad, y + 52 * s, iw, ih};
        Place(doc->GetElementById("preview"), picture);
        Place(doc->GetElementById("markers"), picture);
        Place(doc->GetElementById("hint"), {x + pad, picture.y + ih + 5 * s, availableW, 25 * s}, fs);
        marker_note = {x + pad, picture.y + ih + 33 * s, availableW, 38 * s};
        Place(doc->GetElementById("marker-note"), marker_note, fs);
        float rx = x + pw * .57f, rw = x + pw - pad - rx;
        nick = {rx, y + 52 * s, rw, 42 * s};
        comment = {rx, y + 104 * s, rw, 150 * s};
        Place(doc->GetElementById("nickname"), nick, fs);
        Place(doc->GetElementById("comment"), comment, fs);
        Place(doc->GetElementById("summary"), {rx, y + 264 * s, rw, std::max(25.f, ph - 350 * s)},
              std::max(10, fs - 3));
        Place(doc->GetElementById("status"), {x + pad, y + ph - 84 * s, pw - 2 * pad, 30 * s}, fs);
        undo = {x + pad, y + ph - 50 * s, 120 * s, button};
        cancel = {x + pw - 250 * s, y + ph - 50 * s, 105 * s, button};
        submit = {x + pw - 130 * s, y + ph - 50 * s, 114 * s, button};
        Place(doc->GetElementById("undo"), undo, fs);
        Place(doc->GetElementById("cancel"), cancel, fs);
        Place(doc->GetElementById("submit"), submit, fs);
        const char *choices[]{"nickname", "comment", "undo", "cancel", "submit", "marker-note", "preview"};
        for (int i = 0; i < 7; ++i)
            doc->GetElementById(choices[i])
                ->SetProperty("border-color", i == controller_selection ? "#e8d28a" : "#71917a");
        const char *modal[]{"shade",   "panel",   "title",  "preview", "markers", "hint",   "nickname",
                            "comment", "summary", "status", "undo",    "cancel",  "submit", "marker-note"};
        for (auto id : modal)
            doc->GetElementById(id)->SetProperty("display", open ? "block" : "none");
        doc->GetElementById("launch")->SetProperty("display", open ? "none" : "block");
        doc->GetElementById("hint")->SetInnerRML(placing ? "方向键移动，A标记，B退出"
                                                         : "点击截图标记；手柄选中截图后按A");
        doc->GetElementById("nickname")->SetInnerRML("昵称：" + Escape(nickname) + (field == 1 ? " |" : ""));
        doc->GetElementById("comment")->SetInnerRML("问题描述：" + Escape(text) + (field == 2 ? " |" : ""));
        const bool has_marker = selected_marker >= 0 && std::size_t(selected_marker) < markers.size();
        doc->GetElementById("marker-note")
            ->SetInnerRML(has_marker ? "标记 " + std::to_string(selected_marker + 1) + " 说明：" +
                                           Escape(markers[selected_marker].label) + (field == 3 ? " |" : "")
                                     : "请先添加或选择标记");
        doc->GetElementById("summary")->SetInnerRML(Escape(summary));
        doc->GetElementById("status")->SetInnerRML(Escape(status));
        std::string m;
        for (std::size_t i = 0; i < markers.size(); ++i) {
            const auto &p = markers[i];
            m += "<div class='box marker' style='left:" + std::to_string(p.x * picture.w - 10 * s) +
                 "px;top:" + std::to_string(p.y * picture.h - 10 * s) + "px;width:" + std::to_string(20 * s) +
                 "px;height:" + std::to_string(20 * s) + "px;font-size:" + std::to_string(fs) +
                 (int(i) == selected_marker ? "px;background-color:#e6a83c'>" : "px'>") +
                 std::to_string(i + 1) + "</div>";
        }
        if (placing)
            m += "<div class='box marker' style='left:" + std::to_string(cursor_x * picture.w - 10 * s) +
                 "px;top:" + std::to_string(cursor_y * picture.h - 10 * s) +
                 "px;width:" + std::to_string(20 * s) + "px;height:" + std::to_string(20 * s) +
                 "px;background-color:#f0d060;color:#151515'>+</div>";
        doc->GetElementById("markers")->SetInnerRML(m);
    }
    void Click(float x, float y, SDL_Window *window) {
        if (!open) {
            if (launch.Has(x, y))
                capture = true;
            return;
        }
        if (cancel.Has(x, y) && !uploading) {
            open = false;
            Focus(0);
        } else if (submit.Has(x, y) && !uploading && preview->pixels && preview->w > 0 && preview->h > 0 &&
                   preview->pixels->size() == std::size_t(preview->w) * std::size_t(preview->h) * 4) {
            pending = FeedbackSubmission{nickname, text, markers};
            Focus(0);
        } else if (undo.Has(x, y) && !uploading) {
            if (!markers.empty()) {
                markers.pop_back();
                if (selected_marker >= int(markers.size()))
                    selected_marker = int(markers.size()) - 1;
                if (selected_marker < 0 && field == 3)
                    Focus(0);
            }
        } else if (nick.Has(x, y) && !uploading)
            Focus(1, window);
        else if (comment.Has(x, y) && !uploading)
            Focus(2, window);
        else if (marker_note.Has(x, y) && selected_marker >= 0 && !uploading)
            Focus(3, window);
        else if (picture.Has(x, y) && !uploading)
            SelectOrAddMarker(x, y);
    }
    void SelectOrAddMarker(float x, float y) {
        const float radius = std::max(12.f, std::min(width / 1000.f, height / 700.f) * 18.f);
        for (std::size_t i = markers.size(); i-- > 0;) {
            const float dx = x - (picture.x + markers[i].x * picture.w);
            const float dy = y - (picture.y + markers[i].y * picture.h);
            if (dx * dx + dy * dy <= radius * radius) {
                selected_marker = int(i);
                Focus(0);
                return;
            }
        }
        if (markers.size() < 32) {
            markers.push_back({std::clamp((x - picture.x) / picture.w, 0.f, 1.f),
                               std::clamp((y - picture.y) / picture.h, 0.f, 1.f),
                               {}});
            selected_marker = int(markers.size()) - 1;
            Focus(0);
        }
    }
};
FeedbackView::FeedbackView(Rml::Context &) : impl_(std::make_unique<Impl>()) {}
FeedbackView::~FeedbackView() = default;
bool FeedbackView::HandleEvent(const SDL_Event &e, SDL_Window *window) {
    auto &p = *impl_;
#if defined(__ANDROID__) || defined(PAL4_IOS)
    if (e.type == SDL_APP_WILLENTERBACKGROUND && p.open) {
        p.Focus(0);
        p.down = false;
        p.finger_active = false;
    }
#endif
    if (p.open && e.type != SDL_MOUSEMOTION && e.type != SDL_FINGERMOTION &&
        e.type != SDL_CONTROLLERAXISMOTION && e.type != SDL_JOYAXISMOTION && e.type != SDL_JOYBALLMOTION)
        p.dirty = true;
    int ww = 0, wh = 0;
    if (window)
        SDL_GetWindowSize(window, &ww, &wh);
    float x = 0, y = 0;
    bool pointer = false, pressed = false, released = false;
    if (e.type == SDL_FINGERDOWN || e.type == SDL_FINGERUP) {
        x = e.tfinger.x * p.width;
        y = e.tfinger.y * p.height;
        pointer = true;
        pressed = e.type == SDL_FINGERDOWN;
        released = !pressed;
    } else if ((e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) &&
               e.button.which != SDL_TOUCH_MOUSEID && e.button.button == SDL_BUTTON_LEFT && ww > 0 &&
               wh > 0) {
        x = float(e.button.x) * p.width / ww;
        y = float(e.button.y) * p.height / wh;
        pointer = true;
        pressed = e.type == SDL_MOUSEBUTTONDOWN;
        released = !pressed;
    }
    if (pointer) {
        const bool finger = e.type == SDL_FINGERDOWN || e.type == SDL_FINGERUP;
        if (pressed) {
            if (finger && p.finger_active)
                return p.open;
            p.down = p.open || p.launch.Has(x, y);
            if (p.down) {
                p.down_x = x;
                p.down_y = y;
                if (finger) {
                    p.finger_active = true;
                    p.finger_id = e.tfinger.fingerId;
                    p.touch_id = e.tfinger.touchId;
                }
            }
            return p.down;
        }
        if (released) {
            if (finger &&
                (!p.finger_active || p.finger_id != e.tfinger.fingerId || p.touch_id != e.tfinger.touchId))
                return p.open;
            const bool consume = p.down || p.open;
            if (p.down) {
                // Require press and release on the same control; a background touch cannot activate close.
                const Rect controls[]{p.launch,      p.picture, p.nick,   p.comment,
                                      p.marker_note, p.undo,    p.cancel, p.submit};
                for (const auto &r : controls)
                    if (r.Has(p.down_x, p.down_y) && r.Has(x, y)) {
                        p.Click(x, y, window);
                        break;
                    }
            }
            p.down = false;
            if (finger)
                p.finger_active = false;
            return consume;
        }
    }
    if (e.type == SDL_KEYDOWN && !e.key.repeat) {
        if (e.key.keysym.sym == SDLK_F11 && !p.open) {
            p.capture = true;
            return true;
        }
        if (p.open) {
            bool cancel = e.key.keysym.sym == SDLK_ESCAPE;
#if defined(__ANDROID__) || defined(PAL4_IOS)
            if (e.key.keysym.sym == SDLK_AC_BACK && window && SDL_IsScreenKeyboardShown(window)) {
                p.Focus(0);
                return true;
            }
            cancel = cancel || e.key.keysym.sym == SDLK_AC_BACK;
#endif
            if (cancel && !p.uploading) {
                p.open = false;
                p.Focus(0);
            } else if (e.key.keysym.sym == SDLK_TAB && !p.uploading)
                p.Focus(p.field == 1 ? 2 : 1, window);
            else if (e.key.keysym.sym == SDLK_BACKSPACE) {
                if (p.field == 1)
                    Backspace(p.nickname);
                else if (p.field == 2)
                    Backspace(p.text);
                else if (p.field == 3 && p.selected_marker >= 0)
                    Backspace(p.markers[p.selected_marker].label);
            } else if (e.key.keysym.sym == SDLK_RETURN && p.field == 2 && Utf8Count(p.text) < 4000)
                p.text += '\n';
            else if (e.key.keysym.sym == SDLK_RETURN && p.field == 3 && p.selected_marker >= 0 &&
                     Utf8Count(p.markers[p.selected_marker].label) < 256)
                p.markers[p.selected_marker].label += '\n';
            return true;
        }
    }
    if (e.type == SDL_CONTROLLERBUTTONDOWN) {
        const auto b = e.cbutton.button;
        if (b == SDL_CONTROLLER_BUTTON_BACK)
            p.controller_back = true;
        if (!p.open && b == SDL_CONTROLLER_BUTTON_START && p.controller_back) {
            p.capture = true;
            return true;
        }
        if (p.open) {
            if (p.placing) {
                if (b == SDL_CONTROLLER_BUTTON_B) {
                    p.placing = false;
                    return true;
                }
                if (b == SDL_CONTROLLER_BUTTON_DPAD_LEFT)
                    p.cursor_x = std::max(0.f, p.cursor_x - .02f);
                if (b == SDL_CONTROLLER_BUTTON_DPAD_RIGHT)
                    p.cursor_x = std::min(1.f, p.cursor_x + .02f);
                if (b == SDL_CONTROLLER_BUTTON_DPAD_UP)
                    p.cursor_y = std::max(0.f, p.cursor_y - .02f);
                if (b == SDL_CONTROLLER_BUTTON_DPAD_DOWN)
                    p.cursor_y = std::min(1.f, p.cursor_y + .02f);
                if (b == SDL_CONTROLLER_BUTTON_A && !p.uploading)
                    p.SelectOrAddMarker(p.picture.x + p.cursor_x * p.picture.w,
                                        p.picture.y + p.cursor_y * p.picture.h);
                return true;
            }
            if (b == SDL_CONTROLLER_BUTTON_DPAD_DOWN || b == SDL_CONTROLLER_BUTTON_DPAD_RIGHT)
                p.controller_selection = (p.controller_selection + 1) % 7;
            else if (b == SDL_CONTROLLER_BUTTON_DPAD_UP || b == SDL_CONTROLLER_BUTTON_DPAD_LEFT)
                p.controller_selection = (p.controller_selection + 6) % 7;
            else if (b == SDL_CONTROLLER_BUTTON_A && p.controller_selection == 6) {
                p.placing = true;
                p.Focus(0);
            } else if (b == SDL_CONTROLLER_BUTTON_A) {
                const Rect choices[]{p.nick, p.comment, p.undo, p.cancel, p.submit, p.marker_note, p.picture};
                const auto r = choices[p.controller_selection];
                p.Click(r.x + r.w * .5f, r.y + r.h * .5f, window);
            } else if (b == SDL_CONTROLLER_BUTTON_B && !p.uploading) {
                p.open = false;
                p.Focus(0);
            }
            return true;
        }
    }
    if (e.type == SDL_CONTROLLERBUTTONUP && e.cbutton.button == SDL_CONTROLLER_BUTTON_BACK)
        p.controller_back = false;
    if (p.open && e.type == SDL_TEXTINPUT) {
        std::string *value = p.field == 1                             ? &p.nickname
                             : p.field == 2                           ? &p.text
                             : p.field == 3 && p.selected_marker >= 0 ? &p.markers[p.selected_marker].label
                                                                      : nullptr;
        const auto limit = p.field == 1 ? 64u : p.field == 2 ? 4000u : 256u;
        if (value)
            *value = LimitText(*value + e.text.text, limit, p.field == 1);
        return true;
    }
    if (p.open && (e.type == SDL_KEYUP || e.type == SDL_TEXTEDITING || e.type == SDL_MOUSEBUTTONDOWN ||
                   e.type == SDL_MOUSEBUTTONUP || e.type == SDL_MOUSEMOTION || e.type == SDL_MOUSEWHEEL ||
                   e.type == SDL_FINGERMOTION || e.type == SDL_CONTROLLERBUTTONDOWN ||
                   e.type == SDL_CONTROLLERBUTTONUP || e.type == SDL_CONTROLLERAXISMOTION ||
                   e.type == SDL_JOYAXISMOTION || e.type == SDL_JOYBALLMOTION || e.type == SDL_JOYHATMOTION ||
                   e.type == SDL_JOYBUTTONDOWN || e.type == SDL_JOYBUTTONUP))
        return true;
    return false;
}
bool FeedbackView::TakeCaptureRequest() { return std::exchange(impl_->capture, false); }
void FeedbackView::Open(std::shared_ptr<const std::vector<std::uint8_t>> pixels, int w, int h,
                        std::string summary, std::string nickname) {
    auto &p = *impl_;
    p.preview->texture = {};
    p.preview->pixels = std::move(pixels);
    p.preview->w = w;
    p.preview->h = h;
    p.summary = std::move(summary);
    p.nickname = LimitText(nickname, 64, true);
    p.dirty = true;
    p.text.clear();
    p.markers.clear();
    p.selected_marker = -1;
    p.placing = false;
    p.cursor_x = .5f;
    p.cursor_y = .5f;
#ifdef __APPLE__
    p.status = "提交将把截图、场景与所填内容发送至项目反馈服务器";
#else
    p.status.clear();
#endif
    p.uploading = false;
    p.open = true;
    p.pending.reset();
    p.Focus(0);
}
void FeedbackView::Draw(int w, int h) {
#if defined(__ANDROID__) || defined(__APPLE__)
    if (!impl_->open) return;
#endif
    if (w <= 0 || h <= 0)
        return;
    auto &p = *impl_;
    if (p.width != w || p.height != h) {
        p.width = w;
        p.height = h;
        p.context->SetDimensions({w, h});
        p.dirty = true;
    }
    if (p.dirty) {
        p.Layout();
        p.dirty = false;
    }
    p.context->Update();
    p.context->Render();
}
std::optional<FeedbackSubmission> FeedbackView::TakeSubmit() {
    return std::exchange(impl_->pending, std::nullopt);
}
int FeedbackView::TakeEditField() { return std::exchange(impl_->edit_request, 0); }
void FeedbackView::SetFieldText(int f, std::string v) {
    if (f == 1)
        impl_->nickname = LimitText(v, 64, true);
    else if (f == 2)
        impl_->text = LimitText(v, 4000, false);
    else if (f == 3 && impl_->selected_marker >= 0)
        impl_->markers[impl_->selected_marker].label = LimitText(v, 256, false);
    impl_->dirty = true;
}
void FeedbackView::SetUploading(bool v) {
    impl_->uploading = v;
    impl_->dirty = true;
}
void FeedbackView::SetResult(std::string s) {
    impl_->status = std::move(s);
    impl_->dirty = true;
}
bool FeedbackView::IsOpen() const { return impl_->open; }
} // namespace pal4::sdl_game
