#pragma once

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <cstdint>
#include <map>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace cp {

struct Rect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    bool contains(float px, float py) const
    {
        return px >= x && py >= y && px < x + w && py < y + h;
    }
    bool intersects(const Rect &other) const
    {
        return x < other.x + other.w && x + w > other.x && y < other.y + other.h &&
               y + h > other.y;
    }
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    float cx() const { return x + w * 0.5f; }
    float cy() const { return y + h * 0.5f; }
    Rect inset(float value) const
    {
        return Rect{x + value, y + value, w - value * 2.0f, h - value * 2.0f};
    }
    Rect inset(float horizontal, float vertical) const
    {
        return Rect{x + horizontal, y + vertical, w - horizontal * 2.0f,
                    h - vertical * 2.0f};
    }
    Rect offset(float dx, float dy) const { return Rect{x + dx, y + dy, w, h}; }
    Rect withHeight(float value) const { return Rect{x, y, w, value}; }
    SDL_FRect toSDLF() const { return SDL_FRect{x, y, w, h}; }
};

inline SDL_Color rgba(int r, int g, int b, int a = 255)
{
    return SDL_Color{static_cast<Uint8>(r), static_cast<Uint8>(g), static_cast<Uint8>(b),
                     static_cast<Uint8>(a)};
}

inline SDL_Color withAlpha(SDL_Color color, int alpha)
{
    color.a = static_cast<Uint8>(alpha < 0 ? 0 : (alpha > 255 ? 255 : alpha));
    return color;
}

inline SDL_Color mixColor(SDL_Color a, SDL_Color b, float t)
{
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    const auto mix = [t](Uint8 av, Uint8 bv) {
        return static_cast<Uint8>(static_cast<float>(av) +
                                  (static_cast<float>(bv) - static_cast<float>(av)) * t);
    };
    return SDL_Color{mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.a, b.a)};
}

inline SDL_Color lighten(SDL_Color color, float amount)
{
    return mixColor(color, rgba(255, 255, 255, color.a), amount);
}

inline SDL_Color darken(SDL_Color color, float amount)
{
    return mixColor(color, rgba(0, 0, 0, color.a), amount);
}

enum class Icon {
    None,
    Dice,
    Table,
    Sigma,
    History,
    Sliders,
    Info,
    Play,
    Stop,
    Refresh,
    Trash,
    Plus,
    Minus,
    Check,
    ChevronDown,
    ChevronLeft,
    ChevronRight,
    Close,
    Image,
    Folder,
    Download,
    Upload,
    Keyboard,
    Sparkles,
    Users,
    Target,
    Calendar,
    Wand,
    Lock,
    Save,
    Search,
    Home,
    ArrowUpRight,
    Infinity,
    Palette,
    Link,
    Copy,
    Monitor,
    Clock,
};

struct UITheme {
    SDL_Color background = rgba(244, 246, 250);
    SDL_Color panel = rgba(255, 255, 255, 242);
    SDL_Color panelStrong = rgba(255, 255, 255, 255);
    SDL_Color panelBorder = rgba(226, 232, 240);
    SDL_Color text = rgba(30, 41, 59);
    SDL_Color textSecondary = rgba(100, 116, 139);
    SDL_Color textMuted = rgba(148, 163, 184);
    SDL_Color accent = rgba(43, 124, 211);
    SDL_Color accentText = rgba(255, 255, 255);
    SDL_Color accentSoft = rgba(43, 124, 211, 28);
    SDL_Color input = rgba(247, 249, 252);
    SDL_Color inputBorder = rgba(226, 232, 240);
    SDL_Color hover = rgba(15, 23, 42, 12);
    SDL_Color divider = rgba(15, 23, 42, 18);
    SDL_Color danger = rgba(225, 70, 78);
    SDL_Color success = rgba(22, 163, 74);
    SDL_Color warning = rgba(217, 119, 6);
    SDL_Color shadow = rgba(15, 23, 42, 44);
    SDL_Color wallScrim = rgba(255, 255, 255, 32);
    bool dark = false;
};

enum class ButtonStyle { Primary, Secondary, Ghost, Soft, Danger, Link };

struct ButtonOptions {
    ButtonStyle style = ButtonStyle::Secondary;
    Icon icon = Icon::None;
    Icon rightIcon = Icon::None;
    bool enabled = true;
    int fontSize = 13;
    bool bold = false;
};

enum class TextAlign { Left, Center, Right };
enum class VAlign { Top, Middle, Bottom };

struct TextMetrics {
    float width = 0.0f;
    float height = 0.0f;
};

struct TextFieldOptions {
    std::string placeholder;
    Icon icon = Icon::None;
    int fontSize = 14;
    int maxCodepoints = 64;
    bool numeric = false;
};

struct TextFieldResult {
    bool submitted = false;
    bool focused = false;
};

class UI {
public:
    UI();
    ~UI();

    bool init(SDL_Window *window, SDL_Renderer *renderer, const std::string &assetDir,
              std::string &error);
    void shutdown();

    void setTheme(const UITheme &theme) { theme_ = theme; }
    UITheme &theme() { return theme_; }
    const UITheme &theme() const { return theme_; }
    SDL_Renderer *renderer() const { return renderer_; }
    SDL_Window *window() const { return window_; }

    void beginFrame(double time, double dt);
    void endFrame();
    void processFocusClick();

    void onMouseMove(float x, float y);
    void onMouseDown(float x, float y);
    void onMouseUp(float x, float y);
    void onWheel(float y);
    void handleTextInput(const char *text);
    void handleTextEditing(const char *text);
    bool handleKeyDown(const SDL_KeyboardEvent &event);
    bool hasTextFocus() const { return focus_.active(); }
    bool takeValueCommitted()
    {
        const bool value = valueCommitted_;
        valueCommitted_ = false;
        return value;
    }
    bool textFocusIs(const std::string &id) const
    {
        return focus_.active() && focus_.id == id;
    }
    void clearFocus(bool commit = true);
    void requestFocus(const std::string &id);

    float mouseX() const { return mouseX_; }
    float mouseY() const { return mouseY_; }
    bool mouseDown() const { return mouseDown_; }
    bool mousePressed() const { return mousePressed_; }
    bool mouseReleased() const { return mouseReleased_; }
    float wheelDelta() const { return wheel_; }
    void consumeWheel() { wheel_ = 0.0f; }
    double time() const { return time_; }
    double dt() const { return dt_; }

    void setInputBlocked(bool blocked) { inputBlocked_ = blocked; }
    bool inputBlocked() const { return inputBlocked_; }
    bool hovered(const Rect &rect) const;
    bool clicked(const Rect &rect);
    bool mouseDownIn(const Rect &rect) const;
    float hoverAmount(const std::string &id, bool hovered, float speed = 16.0f);
    void setPointerCursor() { cursor_ = CursorKind::Pointer; }
    void setTextCursor() { cursor_ = CursorKind::Text; }
    void setDefaultCursor() { cursor_ = CursorKind::Default; }

    void fill(const Rect &rect, SDL_Color color);
    void roundRect(const Rect &rect, float radius, SDL_Color color);
    void roundRectOutline(const Rect &rect, float radius, SDL_Color color,
                          float thickness = 1.0f);
    void shadow(const Rect &rect, float radius, SDL_Color color, float offsetY = 5.0f);
    void circle(float centerX, float centerY, float diameter, SDL_Color color);
    void line(float x1, float y1, float x2, float y2, float thickness, SDL_Color color);
    void triangle(float x1, float y1, float x2, float y2, float x3, float y3,
                  SDL_Color color);
    void ring(float centerX, float centerY, float radius, float thickness,
              SDL_Color trackColor, SDL_Color progressColor, float progress);
    void icon(Icon icon, const Rect &rect, SDL_Color color, float thickness = 1.6f);
    void card(const Rect &rect, float radius = 14.0f, bool elevated = true,
              float alphaScale = 1.0f);
    void subCard(const Rect &rect, float radius = 10.0f, bool bordered = true);
    void texture(SDL_Texture *texture, const Rect &dst, SDL_Color tint = rgba(255, 255, 255),
                 float alpha = 1.0f, bool cover = false, const SDL_FRect *srcOverride = nullptr);

    TextMetrics measure(const std::string &text, int fontSize, bool bold = false,
                        bool mono = false);
    float lineHeight(int fontSize, bool bold = false, bool mono = false);
    void text(const std::string &content, const Rect &box, int fontSize, SDL_Color color,
              TextAlign align = TextAlign::Left, VAlign valign = VAlign::Middle,
              bool bold = false, bool mono = false, float alpha = 1.0f,
              bool ellipsis = true);
    void paragraph(const std::string &content, const Rect &box, int fontSize,
                   SDL_Color color, bool bold = false, bool mono = false,
                   float alpha = 1.0f, float lineGap = 4.0f);
    std::string ellipsize(const std::string &text, float maxWidth, int fontSize,
                          bool bold = false, bool mono = false);

    bool button(const std::string &id, const Rect &rect, const std::string &label,
                const ButtonOptions &options = {});
    int segmented(const std::string &id, const Rect &rect,
                  const std::vector<std::string> &labels, const std::vector<Icon> &icons,
                  int selected, bool enabled = true, int fontSize = 13);
    bool checkbox(const std::string &id, const Rect &rect, const std::string &label,
                  bool value, bool enabled = true);
    bool toggleSwitch(const std::string &id, const Rect &rect, bool value,
                      bool enabled = true);
    bool slider(const std::string &id, const Rect &rect, int &value, int minValue,
                int maxValue, int step = 1);
    TextFieldResult textField(const std::string &id, const Rect &rect, std::string &value,
                              const TextFieldOptions &options = {});
    bool intField(const std::string &id, const Rect &rect, int &value, int minValue,
                  int maxValue, int step = 1, int fontSize = 14, bool steppers = true);
    void scrollbar(const Rect &area, float scroll, float contentHeight, float viewHeight);

    void pushClip(const Rect &rect);
    void popClip();
    void resetClip();

    SDL_Texture *createTextureFromSurface(SDL_Surface *surface);

private:
    enum class CursorKind { Default, Pointer, Text };
    enum class FocusKind { None, Text, Integer };

    struct TextTexture {
        SDL_Texture *texture = nullptr;
        int width = 0;
        int height = 0;
        std::uint64_t lastUse = 0;
    };

    struct MaskTexture {
        SDL_Texture *texture = nullptr;
        int width = 0;
        int height = 0;
        std::uint64_t lastUse = 0;
    };

    struct FocusState {
        FocusKind kind = FocusKind::None;
        std::string id;
        std::string *text = nullptr;
        int *intTarget = nullptr;
        int intMin = 0;
        int intMax = 999999;
        std::string intBuffer;
        int cursor = 0;
        int anchor = 0;
        int scrollX = 0;
        int maxCodepoints = 64;
        bool numeric = false;
        bool usedThisFrame = false;
        Rect rect{};
        bool dragSelecting = false;
        std::string composition;
        bool active() const { return kind != FocusKind::None; }
    };

    TTF_Font *font(int size, bool bold, bool mono);
    SDL_Texture *roundMask(int width, int height, int radius);
    SDL_Texture *ringMask(int width, int height, int radius, int thickness);
    SDL_Texture *shadowMask(int width, int height, int radius);
    SDL_Texture *getMask(int kind, int width, int height, int radius, int thickness);
    TextTexture &getTextTexture(const std::string &content, TTF_Font *font);
    void evictCaches();
    void drawTextTexture(const std::string &content, TTF_Font *font, float x, float y,
                         SDL_Color color, float alpha);
    void startTextFocus(const std::string &id, std::string *value, const Rect &rect,
                        int maxCodepoints, bool numeric);
    void startIntFocus(const std::string &id, int *value, const Rect &rect, int minValue,
                       int maxValue);
    void commitFocus();
    void drawFocusText(const Rect &rect, std::string &text, int fontSize, bool mono,
                       bool numeric, bool integer);
    void updateTextInputArea();
    void applyEditKey(SDL_Keycode key, SDL_Keymod mod, bool repeat);
    void insertFocusText(std::string_view text);
    void eraseSelection();
    std::string *focusText();
    std::string selectedFocusText() const;
    void setCursorFromMouse(const Rect &textRect, int fontSize, bool mono, bool integer);
    void drawCaretAndSelection(const Rect &textRect, const std::string &text, int fontSize,
                               bool mono, int fontPad, bool integer);
    SDL_Rect intersectClip(const SDL_Rect &current, const SDL_Rect &requested);

    SDL_Window *window_ = nullptr;
    SDL_Renderer *renderer_ = nullptr;
    std::string assetDir_;
    UITheme theme_;

    std::map<std::tuple<int, bool, bool>, TTF_Font *> fonts_;
    std::string regularFontPath_;
    std::string boldFontPath_;
    std::string monoFontPath_;
    bool boldIsFaux_ = false;

    std::unordered_map<std::string, TextTexture> textCache_;
    std::map<std::tuple<int, int, int, int, int>, MaskTexture> maskCache_;
    std::unordered_map<std::string, float> hoverAnim_;
    std::string activeSlider_;

    std::vector<SDL_Rect> clipStack_;
    SDL_Rect currentClip_{0, 0, 0, 0};
    bool hasClip_ = false;

    FocusState focus_;
    std::string focusRequest_;
    std::string submitId_;
    bool submitRequested_ = false;
    bool selectingFocus_ = false;
    bool valueCommitted_ = false;

    double time_ = 0.0;
    double dt_ = 0.016;
    std::uint64_t frame_ = 0;
    float mouseX_ = 0.0f;
    float mouseY_ = 0.0f;
    bool mouseDown_ = false;
    bool mousePressed_ = false;
    bool mouseReleased_ = false;
    float wheel_ = 0.0f;
    bool inputBlocked_ = false;
    CursorKind cursor_ = CursorKind::Default;
    CursorKind appliedCursor_ = CursorKind::Default;

    SDL_Cursor *cursorDefault_ = nullptr;
    SDL_Cursor *cursorPointer_ = nullptr;
    SDL_Cursor *cursorText_ = nullptr;
};

} // namespace cp

