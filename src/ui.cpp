#include "ui.h"

#include "util.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <numbers>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace cp {

namespace {

// Text is rasterized at 2x and downscaled when drawn. This keeps glyphs crisp
// on 1080p/1440p/4K presentation windows even though the layout is authored in
// the fixed 1280x800 design space.
constexpr float kTextOversample = 2.0f;

bool isAsciiOnly(std::string_view text)
{
    for (unsigned char c : text) {
        if (c >= 0x80) {
            return false;
        }
    }
    return true;
}

SDL_Color colorFromFColor(const SDL_FColor &color)
{
    return SDL_Color{static_cast<Uint8>(color.r * 255.0f),
                     static_cast<Uint8>(color.g * 255.0f),
                     static_cast<Uint8>(color.b * 255.0f),
                     static_cast<Uint8>(color.a * 255.0f)};
}

SDL_FColor fcolor(SDL_Color color)
{
    return SDL_FColor{static_cast<float>(color.r) / 255.0f,
                      static_cast<float>(color.g) / 255.0f,
                      static_cast<float>(color.b) / 255.0f,
                      static_cast<float>(color.a) / 255.0f};
}

SDL_Color blendColor(SDL_Color a, SDL_Color b, float t)
{
    return mixColor(a, b, t);
}

std::string joinPath(const std::string &base, const std::string &relative)
{
    if (base.empty()) {
        return relative;
    }
    if (base.back() == '/' || base.back() == '\\') {
        return base + relative;
    }
    return base + "/" + relative;
}

bool fileExists(const std::string &path)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(pathFromUtf8(path), ec);
}

std::string windowsFontsDirectory()
{
#ifdef _WIN32
    wchar_t buffer[MAX_PATH];
    const UINT length = GetWindowsDirectoryW(buffer, MAX_PATH);
    if (length > 0) {
        std::filesystem::path fonts(buffer);
        fonts /= L"Fonts";
        return pathToUtf8(fonts);
    }
#endif
    return "C:/Windows/Fonts";
}

float clampf(float value, float low, float high)
{
    return std::max(low, std::min(high, value));
}

int roundedToInt(float value)
{
    return static_cast<int>(std::lround(value));
}

bool isAsciiDigit(char c)
{
    return c >= '0' && c <= '9';
}

} // namespace

// ---------------------------------------------------------------------------
// Construction and fonts
// ---------------------------------------------------------------------------

UI::UI() = default;

UI::~UI()
{
    shutdown();
}

bool UI::init(SDL_Window *window, SDL_Renderer *renderer, const std::string &assetDir,
              std::string &error)
{
    window_ = window;
    renderer_ = renderer;
    assetDir_ = assetDir;
    if (!window_ || !renderer_) {
        error = "窗口或渲染器初始化失败";
        return false;
    }
    if (!TTF_Init()) {
        error = std::string("SDL_ttf 初始化失败：") + SDL_GetError();
        return false;
    }

    const std::string fontsDir = windowsFontsDirectory();
    auto find = [&](const std::vector<std::string> &candidates) -> std::string {
        for (const auto &candidate : candidates) {
            if (fileExists(candidate)) {
                return candidate;
            }
        }
        return {};
    };

    regularFontPath_ = find({
        joinPath(assetDir_, "fonts/NotoSansSC-Regular.otf"),
        joinPath(assetDir_, "fonts/SourceHanSansSC-Regular.otf"),
        joinPath(assetDir_, "fonts/ui-regular.ttf"),
        joinPath(assetDir_, "fonts/ui-regular.otf"),
        fontsDir + "/msyh.ttc",
        fontsDir + "/Deng.ttf",
        fontsDir + "/simhei.ttf",
        fontsDir + "/segoeui.ttf",
    });
    boldFontPath_ = find({
        joinPath(assetDir_, "fonts/NotoSansSC-Bold.otf"),
        joinPath(assetDir_, "fonts/SourceHanSansSC-Bold.otf"),
        joinPath(assetDir_, "fonts/ui-bold.ttf"),
        joinPath(assetDir_, "fonts/ui-bold.otf"),
        fontsDir + "/msyhbd.ttc",
        fontsDir + "/Deng.ttf",
        fontsDir + "/simhei.ttf",
        regularFontPath_,
    });
    monoFontPath_ = find({
        joinPath(assetDir_, "fonts/JetBrainsMono-Regular.ttf"),
        joinPath(assetDir_, "fonts/ui-mono.ttf"),
        fontsDir + "/consola.ttf",
        fontsDir + "/CascadiaMono.ttf",
        fontsDir + "/lucon.ttf",
        regularFontPath_,
    });
    if (regularFontPath_.empty()) {
        error = "找不到可用的中文字体。请在 assets/fonts 放入字体，或在 Windows 字体目录中安装微软雅黑。";
        return false;
    }
    if (boldFontPath_.empty() || boldFontPath_ == regularFontPath_) {
        boldIsFaux_ = true;
        boldFontPath_ = regularFontPath_;
    }
    if (monoFontPath_.empty()) {
        monoFontPath_ = regularFontPath_;
    }

    cursorDefault_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
    cursorPointer_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
    cursorText_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_TEXT);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    return true;
}

void UI::shutdown()
{
    if (window_) {
        SDL_StopTextInput(window_);
    }
    for (auto &[key, fontPtr] : fonts_) {
        if (fontPtr) {
            TTF_CloseFont(fontPtr);
        }
    }
    fonts_.clear();
    for (auto &[key, entry] : textCache_) {
        if (entry.texture) {
            SDL_DestroyTexture(entry.texture);
        }
    }
    textCache_.clear();
    for (auto &[key, entry] : maskCache_) {
        if (entry.texture) {
            SDL_DestroyTexture(entry.texture);
        }
    }
    maskCache_.clear();
    if (cursorDefault_) {
        SDL_DestroyCursor(cursorDefault_);
        cursorDefault_ = nullptr;
    }
    if (cursorPointer_) {
        SDL_DestroyCursor(cursorPointer_);
        cursorPointer_ = nullptr;
    }
    if (cursorText_) {
        SDL_DestroyCursor(cursorText_);
        cursorText_ = nullptr;
    }
    if (TTF_WasInit()) {
        TTF_Quit();
    }
    renderer_ = nullptr;
    window_ = nullptr;
}

TTF_Font *UI::font(int size, bool bold, bool mono)
{
    size = std::clamp(size, 8, 160);
    const auto key = std::make_tuple(size, bold, mono);
    auto it = fonts_.find(key);
    if (it != fonts_.end()) {
        return it->second;
    }
    const int pixelSize = std::max(1, static_cast<int>(std::lround(size * kTextOversample)));
    const std::string &path = mono ? monoFontPath_ : (bold ? boldFontPath_ : regularFontPath_);
    TTF_Font *opened = TTF_OpenFont(path.c_str(), static_cast<float>(pixelSize));
    if (!opened && mono && path != regularFontPath_) {
        opened = TTF_OpenFont(regularFontPath_.c_str(), static_cast<float>(pixelSize));
    }
    if (!opened) {
        opened = TTF_OpenFont(regularFontPath_.c_str(), static_cast<float>(pixelSize));
    }
    if (!opened) {
        return nullptr;
    }
    TTF_SetFontHinting(opened, TTF_HINTING_LIGHT);
    if (bold && (boldIsFaux_ || mono) && path == regularFontPath_) {
        TTF_SetFontStyle(opened, TTF_STYLE_BOLD);
    }
    fonts_[key] = opened;
    return opened;
}

// ---------------------------------------------------------------------------
// Frame and input
// ---------------------------------------------------------------------------

void UI::beginFrame(double time, double dt)
{
    time_ = time;
    dt_ = std::clamp(dt, 0.0, 0.1);
    ++frame_;
    mousePressed_ = false;
    mouseReleased_ = false;
    wheel_ = 0.0f;
    submitRequested_ = false;
    submitId_.clear();
    focus_.usedThisFrame = false;
    cursor_ = CursorKind::Default;
    if (!mouseDown_) {
        activeSlider_.clear();
    }
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
}

void UI::endFrame()
{
    if (focus_.active() && !focus_.usedThisFrame) {
        commitFocus();
    }
    if (focus_.active()) {
        updateTextInputArea();
    }
    if (appliedCursor_ != cursor_) {
        SDL_Cursor *cursor = cursorDefault_;
        if (cursor_ == CursorKind::Pointer) {
            cursor = cursorPointer_;
        } else if (cursor_ == CursorKind::Text) {
            cursor = cursorText_;
        }
        SDL_SetCursor(cursor);
        appliedCursor_ = cursor_;
    }
    if (!mouseDown_) {
        selectingFocus_ = false;
    }
    if (frame_ % 180 == 0) {
        evictCaches();
    }
}

void UI::processFocusClick()
{
    if (inputBlocked_) {
        return;
    }
    if (focus_.active() && mousePressed_ &&
        !focus_.rect.contains(mouseX_, mouseY_)) {
        commitFocus();
    }
}

void UI::onMouseMove(float x, float y)
{
    mouseX_ = x;
    mouseY_ = y;
}

void UI::onMouseDown(float x, float y)
{
    mouseX_ = x;
    mouseY_ = y;
    mouseDown_ = true;
    mousePressed_ = true;
}

void UI::onMouseUp(float x, float y)
{
    mouseX_ = x;
    mouseY_ = y;
    mouseDown_ = false;
    mouseReleased_ = true;
}

void UI::onWheel(float y)
{
    wheel_ += y;
}

bool UI::hovered(const Rect &rect) const
{
    return !inputBlocked_ && rect.contains(mouseX_, mouseY_);
}

bool UI::clicked(const Rect &rect)
{
    if (!hovered(rect) || !mousePressed_) {
        return false;
    }
    cursor_ = CursorKind::Pointer;
    return true;
}

bool UI::mouseDownIn(const Rect &rect) const
{
    return !inputBlocked_ && mouseDown_ && rect.contains(mouseX_, mouseY_);
}

float UI::hoverAmount(const std::string &id, bool hoveredNow, float speed)
{
    auto &value = hoverAnim_[id];
    const float target = hoveredNow && !inputBlocked_ ? 1.0f : 0.0f;
    const float t = std::clamp(static_cast<float>(dt_) * speed, 0.0f, 1.0f);
    value += (target - value) * t;
    if (value < 0.001f) {
        value = 0.0f;
    }
    return value;
}

void UI::clearFocus(bool commit)
{
    if (!focus_.active()) {
        return;
    }
    if (commit) {
        commitFocus();
        return;
    }
    focus_ = FocusState{};
    selectingFocus_ = false;
    if (window_) {
        SDL_StopTextInput(window_);
    }
}

void UI::requestFocus(const std::string &id)
{
    focusRequest_ = id;
}

// ---------------------------------------------------------------------------
// Texture caches and masks
// ---------------------------------------------------------------------------

SDL_Texture *UI::createTextureFromSurface(SDL_Surface *surface)
{
    if (!surface) {
        return nullptr;
    }
    SDL_Texture *texture = SDL_CreateTextureFromSurface(renderer_, surface);
    if (texture) {
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
    }
    return texture;
}

SDL_Texture *UI::roundMask(int width, int height, int radius)
{
    return getMask(0, width, height, radius, 0);
}

SDL_Texture *UI::ringMask(int width, int height, int radius, int thickness)
{
    return getMask(1, width, height, radius, thickness);
}

SDL_Texture *UI::shadowMask(int width, int height, int radius)
{
    return getMask(2, width, height, radius, 0);
}

SDL_Texture *UI::getMask(int kind, int width, int height, int radius, int thickness)
{
    width = std::clamp(width, 1, 4096);
    height = std::clamp(height, 1, 4096);
    radius = std::clamp(radius, 0, std::min(width, height) / 2);
    thickness = std::clamp(thickness, 1, std::min(width, height) / 2);
    const auto key = std::make_tuple(kind, width, height, radius, thickness);
    auto it = maskCache_.find(key);
    if (it != maskCache_.end()) {
        it->second.lastUse = frame_;
        return it->second.texture;
    }

    const int shadowPad = kind == 2 ? 30 : 0;
    const int textureWidth = width + shadowPad * 2;
    const int textureHeight = height + shadowPad * 2;
    SDL_Surface *surface = SDL_CreateSurface(textureWidth, textureHeight,
                                             SDL_PIXELFORMAT_ARGB8888);
    if (!surface) {
        return nullptr;
    }
    if (SDL_MUSTLOCK(surface)) {
        SDL_LockSurface(surface);
    }
    const SDL_PixelFormatDetails *details = SDL_GetPixelFormatDetails(surface->format);
    const int pitch = surface->pitch;
    auto *pixels = static_cast<Uint8 *>(surface->pixels);
    const float halfW = static_cast<float>(width) * 0.5f;
    const float halfH = static_cast<float>(height) * 0.5f;
    const float corner = static_cast<float>(radius);
    const float sigma = 11.0f;
    const float twoSigmaSquared = 2.0f * sigma * sigma;

    for (int y = 0; y < textureHeight; ++y) {
        const float py = static_cast<float>(y) + 0.5f -
                         static_cast<float>(shadowPad) - halfH;
        auto *row = reinterpret_cast<Uint32 *>(pixels + y * pitch);
        for (int x = 0; x < textureWidth; ++x) {
            const float px = static_cast<float>(x) + 0.5f -
                             static_cast<float>(shadowPad) - halfW;
            const float qx = std::fabs(px) - (halfW - corner);
            const float qy = std::fabs(py) - (halfH - corner);
            const float outsideX = std::max(qx, 0.0f);
            const float outsideY = std::max(qy, 0.0f);
            const float distance = std::sqrt(outsideX * outsideX + outsideY * outsideY) +
                                   std::min(std::max(qx, qy), 0.0f) - corner;

            float coverage = 0.0f;
            if (kind == 0) {
                coverage = std::clamp(0.5f - distance, 0.0f, 1.0f);
            } else if (kind == 1) {
                const float outer = std::clamp(0.5f - distance, 0.0f, 1.0f);
                const float inner = std::clamp(
                    0.5f - (distance + static_cast<float>(thickness)), 0.0f, 1.0f);
                coverage = std::clamp(outer - inner, 0.0f, 1.0f);
            } else {
                if (distance <= 0.0f) {
                    coverage = 1.0f;
                } else {
                    coverage = std::exp(-(distance * distance) / twoSigmaSquared);
                }
            }
            const auto alpha = static_cast<Uint8>(std::clamp(coverage, 0.0f, 1.0f) *
                                                  255.0f);
            row[x] = SDL_MapRGBA(details, nullptr, 255, 255, 255, alpha);
        }
    }
    if (SDL_MUSTLOCK(surface)) {
        SDL_UnlockSurface(surface);
    }
    SDL_Texture *texture = createTextureFromSurface(surface);
    SDL_DestroySurface(surface);
    if (!texture) {
        return nullptr;
    }
    maskCache_[key] = MaskTexture{texture, textureWidth, textureHeight, frame_};
    return texture;
}

UI::TextTexture &UI::getTextTexture(const std::string &content, TTF_Font *fontPtr)
{
    std::string key(reinterpret_cast<const char *>(&fontPtr), sizeof(fontPtr));
    key += content;
    auto it = textCache_.find(key);
    if (it != textCache_.end()) {
        it->second.lastUse = frame_;
        return it->second;
    }
    if (!fontPtr || content.empty()) {
        static TextTexture empty;
        return empty;
    }
    SDL_Color white{255, 255, 255, 255};
    SDL_Surface *surface =
        TTF_RenderText_Blended(fontPtr, content.c_str(), content.size(), white);
    TextTexture entry;
    if (surface) {
        entry.width = surface->w;
        entry.height = surface->h;
        entry.texture = createTextureFromSurface(surface);
        SDL_DestroySurface(surface);
    }
    entry.lastUse = frame_;
    auto result = textCache_.emplace(std::move(key), entry);
    return result.first->second;
}

void UI::evictCaches()
{
    if (textCache_.size() > 1800) {
        std::vector<std::string> erase;
        for (const auto &[key, entry] : textCache_) {
            if (entry.lastUse + 90 < frame_) {
                erase.push_back(key);
            }
        }
        for (const auto &key : erase) {
            auto it = textCache_.find(key);
            if (it != textCache_.end()) {
                if (it->second.texture) {
                    SDL_DestroyTexture(it->second.texture);
                }
                textCache_.erase(it);
            }
        }
        if (textCache_.size() > 2600) {
            for (auto &[key, entry] : textCache_) {
                if (entry.texture) {
                    SDL_DestroyTexture(entry.texture);
                }
            }
            textCache_.clear();
        }
    }
    if (maskCache_.size() > 220) {
        for (auto it = maskCache_.begin(); it != maskCache_.end();) {
            if (it->second.lastUse + 120 < frame_) {
                if (it->second.texture) {
                    SDL_DestroyTexture(it->second.texture);
                }
                it = maskCache_.erase(it);
            } else {
                ++it;
            }
        }
        if (maskCache_.size() > 380) {
            for (auto &[key, entry] : maskCache_) {
                if (entry.texture) {
                    SDL_DestroyTexture(entry.texture);
                }
            }
            maskCache_.clear();
        }
    }
}

// ---------------------------------------------------------------------------
// Drawing primitives
// ---------------------------------------------------------------------------

void UI::fill(const Rect &rect, SDL_Color color)
{
    if (rect.w <= 0.0f || rect.h <= 0.0f || color.a == 0) {
        return;
    }
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_FRect destination = rect.toSDLF();
    SDL_RenderFillRect(renderer_, &destination);
}

void UI::roundRect(const Rect &rect, float radius, SDL_Color color)
{
    if (rect.w <= 0.0f || rect.h <= 0.0f || color.a == 0) {
        return;
    }
    const int width = std::max(1, roundedToInt(rect.w));
    const int height = std::max(1, roundedToInt(rect.h));
    const int r = std::clamp(roundedToInt(radius), 0, std::min(width, height) / 2);
    SDL_Texture *texture = roundMask(width, height, r);
    if (!texture) {
        fill(rect, color);
        return;
    }
    SDL_SetTextureColorMod(texture, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(texture, color.a);
    SDL_FRect destination{std::round(rect.x), std::round(rect.y),
                          static_cast<float>(width), static_cast<float>(height)};
    SDL_RenderTexture(renderer_, texture, nullptr, &destination);
}

void UI::roundRectOutline(const Rect &rect, float radius, SDL_Color color,
                          float thickness)
{
    if (rect.w <= 0.0f || rect.h <= 0.0f || color.a == 0) {
        return;
    }
    const int width = std::max(1, roundedToInt(rect.w));
    const int height = std::max(1, roundedToInt(rect.h));
    const int r = std::clamp(roundedToInt(radius), 0, std::min(width, height) / 2);
    const int t = std::max(1, roundedToInt(thickness));
    SDL_Texture *texture = ringMask(width, height, r, t);
    if (!texture) {
        return;
    }
    SDL_SetTextureColorMod(texture, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(texture, color.a);
    SDL_FRect destination{std::round(rect.x), std::round(rect.y),
                          static_cast<float>(width), static_cast<float>(height)};
    SDL_RenderTexture(renderer_, texture, nullptr, &destination);
}

void UI::shadow(const Rect &rect, float radius, SDL_Color color, float offsetY)
{
    if (rect.w <= 1.0f || rect.h <= 1.0f || color.a == 0) {
        return;
    }
    const int width = std::max(1, roundedToInt(rect.w));
    const int height = std::max(1, roundedToInt(rect.h));
    const int r = std::clamp(roundedToInt(radius), 0, std::min(width, height) / 2);
    SDL_Texture *texture = shadowMask(width, height, r);
    if (!texture) {
        return;
    }
    SDL_SetTextureColorMod(texture, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(texture, color.a);
    const int pad = 30;
    SDL_FRect destination{std::round(rect.x) - pad,
                          std::round(rect.y) - pad + std::round(offsetY),
                          static_cast<float>(width + pad * 2),
                          static_cast<float>(height + pad * 2)};
    SDL_RenderTexture(renderer_, texture, nullptr, &destination);
}

void UI::circle(float centerX, float centerY, float diameter, SDL_Color color)
{
    if (diameter <= 0.0f || color.a == 0) {
        return;
    }
    const int size = std::max(1, roundedToInt(diameter));
    SDL_Texture *texture = roundMask(size, size, size / 2);
    if (!texture) {
        return;
    }
    SDL_SetTextureColorMod(texture, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(texture, color.a);
    SDL_FRect destination{std::round(centerX - diameter * 0.5f),
                          std::round(centerY - diameter * 0.5f), static_cast<float>(size),
                          static_cast<float>(size)};
    SDL_RenderTexture(renderer_, texture, nullptr, &destination);
}

void UI::line(float x1, float y1, float x2, float y2, float thickness, SDL_Color color)
{
    if (color.a == 0 || thickness <= 0.0f) {
        return;
    }
    const float dx = x2 - x1;
    const float dy = y2 - y1;
    const float length = std::sqrt(dx * dx + dy * dy);
    if (length < 0.001f) {
        circle(x1, y1, thickness, color);
        return;
    }
    const float nx = -dy / length * thickness * 0.5f;
    const float ny = dx / length * thickness * 0.5f;
    SDL_Vertex vertices[4]{};
    const SDL_FColor fc = fcolor(color);
    vertices[0].position = SDL_FPoint{x1 + nx, y1 + ny};
    vertices[1].position = SDL_FPoint{x1 - nx, y1 - ny};
    vertices[2].position = SDL_FPoint{x2 + nx, y2 + ny};
    vertices[3].position = SDL_FPoint{x2 - nx, y2 - ny};
    for (auto &vertex : vertices) {
        vertex.color = fc;
    }
    const int indices[6] = {0, 1, 2, 2, 1, 3};
    SDL_RenderGeometry(renderer_, nullptr, vertices, 4, indices, 6);
    circle(x1, y1, thickness, color);
    circle(x2, y2, thickness, color);
}

void UI::triangle(float x1, float y1, float x2, float y2, float x3, float y3,
                  SDL_Color color)
{
    if (color.a == 0) {
        return;
    }
    SDL_Vertex vertices[3]{};
    vertices[0].position = SDL_FPoint{x1, y1};
    vertices[1].position = SDL_FPoint{x2, y2};
    vertices[2].position = SDL_FPoint{x3, y3};
    const SDL_FColor fc = fcolor(color);
    for (auto &vertex : vertices) {
        vertex.color = fc;
    }
    const int indices[3] = {0, 1, 2};
    SDL_RenderGeometry(renderer_, nullptr, vertices, 3, indices, 3);
}

void UI::ring(float centerX, float centerY, float radius, float thickness,
              SDL_Color trackColor, SDL_Color progressColor, float progress)
{
    if (radius <= 0.0f || thickness <= 0.0f) {
        return;
    }
    const int segments = 96;
    const float outer = radius + thickness * 0.5f;
    const float inner = std::max(0.0f, radius - thickness * 0.5f);
    const SDL_FColor track = fcolor(trackColor);
    const SDL_FColor prog = fcolor(progressColor);

    auto drawArc = [&](float start, float sweep, SDL_FColor color) {
        if (sweep <= 0.0f) {
            return;
        }
        const int count = std::max(1, static_cast<int>(std::ceil(segments * sweep / 360.0f)));
        for (int i = 0; i < count; ++i) {
            const float a0 = (start + sweep * static_cast<float>(i) / count) *
                             std::numbers::pi_v<float> / 180.0f;
            const float a1 = (start + sweep * static_cast<float>(i + 1) / count) *
                             std::numbers::pi_v<float> / 180.0f;
            SDL_Vertex vertices[4]{};
            vertices[0].position = SDL_FPoint{centerX + std::cos(a0) * outer,
                                              centerY + std::sin(a0) * outer};
            vertices[1].position = SDL_FPoint{centerX + std::cos(a0) * inner,
                                              centerY + std::sin(a0) * inner};
            vertices[2].position = SDL_FPoint{centerX + std::cos(a1) * outer,
                                              centerY + std::sin(a1) * outer};
            vertices[3].position = SDL_FPoint{centerX + std::cos(a1) * inner,
                                              centerY + std::sin(a1) * inner};
            for (auto &vertex : vertices) {
                vertex.color = color;
            }
            const int indices[6] = {0, 1, 2, 2, 1, 3};
            SDL_RenderGeometry(renderer_, nullptr, vertices, 4, indices, 6);
        }
    };

    drawArc(-90.0f, 360.0f, track);
    progress = std::clamp(progress, 0.0f, 1.0f);
    if (progress > 0.0005f) {
        drawArc(-90.0f, progress * 360.0f, prog);
        const float angle = (-90.0f + progress * 360.0f) *
                            std::numbers::pi_v<float> / 180.0f;
        circle(centerX + std::cos(angle) * radius,
               centerY + std::sin(angle) * radius, thickness, progressColor);
        circle(centerX + std::cos(-std::numbers::pi_v<float> / 2.0f) * radius,
               centerY + std::sin(-std::numbers::pi_v<float> / 2.0f) * radius,
               thickness, progressColor);
    }
}

void UI::card(const Rect &rect, float radius, bool elevated, float alphaScale)
{
    SDL_Color panel = theme_.panel;
    panel.a = static_cast<Uint8>(std::clamp(static_cast<int>(panel.a * alphaScale), 0, 255));
    if (elevated) {
        SDL_Color shadowColor = theme_.shadow;
        shadowColor.a = static_cast<Uint8>(
            std::clamp(static_cast<int>(shadowColor.a * alphaScale), 0, 255));
        shadow(Rect{rect.x + 2.0f, rect.y + 3.0f, rect.w - 4.0f, rect.h - 3.0f},
               radius, shadowColor, 4.0f);
    }
    roundRect(rect, radius, panel);
    SDL_Color border = theme_.panelBorder;
    border.a = static_cast<Uint8>(
        std::clamp(static_cast<int>(border.a * alphaScale), 0, 255));
    roundRectOutline(rect, radius, border, 1.0f);
}

void UI::subCard(const Rect &rect, float radius, bool bordered)
{
    roundRect(rect, radius, theme_.input);
    if (bordered) {
        roundRectOutline(rect, radius, theme_.inputBorder, 1.0f);
    }
}

void UI::texture(SDL_Texture *texturePtr, const Rect &dst, SDL_Color tint, float alpha,
                 bool cover, const SDL_FRect *srcOverride)
{
    if (!texturePtr || dst.w <= 0.0f || dst.h <= 0.0f || alpha <= 0.0f) {
        return;
    }
    SDL_FRect source{0, 0, 1, 1};
    if (srcOverride) {
        source = *srcOverride;
    } else if (cover) {
        float texW = 1.0f;
        float texH = 1.0f;
        SDL_GetTextureSize(texturePtr, &texW, &texH);
        if (texW > 0.0f && texH > 0.0f) {
            const float dstRatio = dst.w / dst.h;
            const float srcRatio = texW / texH;
            if (srcRatio > dstRatio) {
                const float crop = texH * dstRatio;
                source = SDL_FRect{(texW - crop) * 0.5f, 0.0f, crop, texH};
            } else {
                const float crop = texW / dstRatio;
                source = SDL_FRect{0.0f, (texH - crop) * 0.5f, texW, crop};
            }
        }
    } else {
        float texW = 1.0f;
        float texH = 1.0f;
        SDL_GetTextureSize(texturePtr, &texW, &texH);
        source = SDL_FRect{0.0f, 0.0f, texW, texH};
    }
    SDL_SetTextureColorMod(texturePtr, tint.r, tint.g, tint.b);
    SDL_SetTextureAlphaMod(
        texturePtr, static_cast<Uint8>(std::clamp(static_cast<int>(tint.a * alpha), 0, 255)));
    const SDL_FRect destination{dst.x, dst.y, dst.w, dst.h};
    SDL_RenderTexture(renderer_, texturePtr, &source, &destination);
}

// ---------------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------------

TextMetrics UI::measure(const std::string &content, int fontSize, bool bold, bool mono)
{
    if (mono && !isAsciiOnly(content)) {
        mono = false;
    }
    TTF_Font *fontPtr = font(fontSize, bold, mono);
    if (!fontPtr || content.empty()) {
        return TextMetrics{0.0f, static_cast<float>(lineHeight(fontSize, bold, mono))};
    }
    int width = 0;
    int height = 0;
    if (!TTF_GetStringSize(fontPtr, content.c_str(), content.size(), &width, &height)) {
        return TextMetrics{};
    }
    return TextMetrics{static_cast<float>(width) / kTextOversample,
                       static_cast<float>(height) / kTextOversample};
}

float UI::lineHeight(int fontSize, bool bold, bool mono)
{
    TTF_Font *fontPtr = font(fontSize, bold, mono);
    return fontPtr ? static_cast<float>(TTF_GetFontLineSkip(fontPtr)) / kTextOversample
                   : static_cast<float>(fontSize) * 1.35f;
}

void UI::drawTextTexture(const std::string &content, TTF_Font *fontPtr, float x, float y,
                         SDL_Color color, float alpha)
{
    if (content.empty() || !fontPtr || alpha <= 0.0f || color.a == 0) {
        return;
    }
    TextTexture &entry = getTextTexture(content, fontPtr);
    if (!entry.texture) {
        return;
    }
    SDL_SetTextureColorMod(entry.texture, color.r, color.g, color.b);
    const int combinedAlpha = static_cast<int>(static_cast<float>(color.a) * alpha);
    SDL_SetTextureAlphaMod(entry.texture,
                           static_cast<Uint8>(std::clamp(combinedAlpha, 0, 255)));
    const SDL_FRect destination{std::round(x), std::round(y),
                                static_cast<float>(entry.width) / kTextOversample,
                                static_cast<float>(entry.height) / kTextOversample};
    SDL_RenderTexture(renderer_, entry.texture, nullptr, &destination);
}

std::string UI::ellipsize(const std::string &text, float maxWidth, int fontSize, bool bold,
                          bool mono)
{
    if (mono && !isAsciiOnly(text)) {
        mono = false;
    }
    if (text.empty() || maxWidth <= 0.0f) {
        return {};
    }
    TTF_Font *fontPtr = font(fontSize, bold, mono);
    if (!fontPtr) {
        return text;
    }
    const float targetWidth = maxWidth * kTextOversample;
    int width = 0;
    int height = 0;
    if (!TTF_GetStringSize(fontPtr, text.c_str(), text.size(), &width, &height) ||
        static_cast<float>(width) <= targetWidth) {
        return text;
    }
    const std::string dots = "…";
    int dotsWidth = 0;
    TTF_GetStringSize(fontPtr, dots.c_str(), dots.size(), &dotsWidth, &height);
    if (static_cast<float>(dotsWidth) >= targetWidth) {
        return dots;
    }
    const int total = utf8Length(text);
    int low = 0;
    int high = total;
    std::string best;
    while (low <= high) {
        const int mid = (low + high) / 2;
        std::string candidate = utf8Truncate(text, mid);
        int candidateWidth = 0;
        TTF_GetStringSize(fontPtr, candidate.c_str(), candidate.size(), &candidateWidth,
                          &height);
        if (static_cast<float>(candidateWidth + dotsWidth) <= targetWidth) {
            best = std::move(candidate) + dots;
            low = mid + 1;
        } else {
            high = mid - 1;
        }
    }
    return best.empty() ? dots : best;
}

void UI::text(const std::string &content, const Rect &box, int fontSize, SDL_Color color,
              TextAlign align, VAlign valign, bool bold, bool mono, float alpha,
              bool ellipsis)
{
    if (content.empty() || color.a == 0 || alpha <= 0.0f) {
        return;
    }
    if (mono && !isAsciiOnly(content)) {
        mono = false;
    }
    std::string display = ellipsis ? ellipsize(content, box.w, fontSize, bold, mono)
                                   : content;
    if (display.empty()) {
        return;
    }
    TTF_Font *fontPtr = font(fontSize, bold, mono);
    if (!fontPtr) {
        return;
    }
    const TextMetrics metrics = measure(display, fontSize, bold, mono);
    float x = box.x;
    if (align == TextAlign::Center) {
        x = box.x + (box.w - metrics.width) * 0.5f;
    } else if (align == TextAlign::Right) {
        x = box.x + box.w - metrics.width;
    }
    float y = box.y;
    if (valign == VAlign::Middle) {
        y = box.y + (box.h - metrics.height) * 0.5f;
    } else if (valign == VAlign::Bottom) {
        y = box.y + box.h - metrics.height;
    }
    drawTextTexture(display, fontPtr, x, y, color, alpha);
}

void UI::paragraph(const std::string &content, const Rect &box, int fontSize,
                   SDL_Color color, bool bold, bool mono, float alpha, float lineGap)
{
    if (content.empty() || color.a == 0) {
        return;
    }
    if (mono && !isAsciiOnly(content)) {
        mono = false;
    }
    TTF_Font *fontPtr = font(fontSize, bold, mono);
    if (!fontPtr) {
        return;
    }
    const float maxWidth = std::max(1.0f, box.w);
    const float lineSkip = lineHeight(fontSize, bold, mono) + lineGap;
    std::vector<std::string> lines;
    std::string current;
    for (size_t pos = 0; pos < content.size();) {
        if (content[pos] == '\n') {
            lines.push_back(current);
            current.clear();
            ++pos;
            continue;
        }
        const size_t next = utf8Next(content, pos);
        const std::string candidate = current + content.substr(pos, next - pos);
        if (!current.empty() && measure(candidate, fontSize, bold, mono).width > maxWidth) {
            lines.push_back(current);
            current = content.substr(pos, next - pos);
        } else {
            current = candidate;
        }
        pos = next;
    }
    if (!current.empty()) {
        lines.push_back(current);
    }
    float y = box.y;
    for (const auto &line : lines) {
        if (y + lineSkip > box.y + box.h + 0.5f) {
            break;
        }
        if (!line.empty()) {
            drawTextTexture(line, fontPtr, box.x, y, color, alpha);
        }
        y += lineSkip;
    }
}

void UI::pushClip(const Rect &rect)
{
    SDL_Rect requested{roundedToInt(std::floor(rect.x)), roundedToInt(std::floor(rect.y)),
                       std::max(0, roundedToInt(std::ceil(rect.w))),
                       std::max(0, roundedToInt(std::ceil(rect.h)))};
    SDL_Rect current{};
    if (hasClip_) {
        current = currentClip_;
    } else {
        int outputWidth = 0;
        int outputHeight = 0;
        SDL_GetRenderOutputSize(renderer_, &outputWidth, &outputHeight);
        current = SDL_Rect{0, 0, outputWidth, outputHeight};
    }
    SDL_Rect result = intersectClip(current, requested);
    clipStack_.push_back(hasClip_ ? currentClip_ : current);
    hasClip_ = true;
    currentClip_ = result;
    SDL_SetRenderClipRect(renderer_, &result);
}

void UI::popClip()
{
    if (clipStack_.empty()) {
        resetClip();
        return;
    }
    SDL_Rect previous = clipStack_.back();
    clipStack_.pop_back();
    if (clipStack_.empty()) {
        SDL_SetRenderClipRect(renderer_, nullptr);
        hasClip_ = false;
        currentClip_ = SDL_Rect{0, 0, 0, 0};
    } else {
        currentClip_ = previous;
        SDL_SetRenderClipRect(renderer_, &previous);
    }
}

void UI::resetClip()
{
    clipStack_.clear();
    hasClip_ = false;
    currentClip_ = SDL_Rect{0, 0, 0, 0};
    SDL_SetRenderClipRect(renderer_, nullptr);
}

SDL_Rect UI::intersectClip(const SDL_Rect &current, const SDL_Rect &requested)
{
    const int x1 = std::max(current.x, requested.x);
    const int y1 = std::max(current.y, requested.y);
    const int x2 = std::min(current.x + current.w, requested.x + requested.w);
    const int y2 = std::min(current.y + current.h, requested.y + requested.h);
    if (x2 <= x1 || y2 <= y1) {
        return SDL_Rect{0, 0, 0, 0};
    }
    return SDL_Rect{x1, y1, x2 - x1, y2 - y1};
}

void UI::scrollbar(const Rect &area, float scroll, float contentHeight, float viewHeight)
{
    if (contentHeight <= viewHeight + 0.5f || area.h <= 0.0f) {
        return;
    }
    const float ratio = std::clamp(viewHeight / contentHeight, 0.0f, 1.0f);
    const float thumbHeight = std::max(24.0f, area.h * ratio);
    const float maxScroll = std::max(0.0f, contentHeight - viewHeight);
    const float t = maxScroll > 0.0f ? std::clamp(scroll / maxScroll, 0.0f, 1.0f) : 0.0f;
    const float y = area.y + (area.h - thumbHeight) * t;
    roundRect(Rect{area.x, y, area.w, thumbHeight}, area.w * 0.5f,
              withAlpha(theme_.textMuted, 100));
}

// ---------------------------------------------------------------------------
// Icons
// ---------------------------------------------------------------------------

void UI::icon(Icon iconType, const Rect &rect, SDL_Color color, float thickness)
{
    if (iconType == Icon::None || color.a == 0) {
        return;
    }
    const float s = std::min(rect.w, rect.h);
    if (s <= 0.0f) {
        return;
    }
    const float ox = rect.x + (rect.w - s) * 0.5f;
    const float oy = rect.y + (rect.h - s) * 0.5f;
    const float t = std::max(1.0f, thickness * s / 20.0f);
    const auto X = [&](float value) { return ox + s * value; };
    const auto Y = [&](float value) { return oy + s * value; };
    const auto outlineCircle = [&](float cx, float cy, float radius) {
        const int segments = std::max(20, static_cast<int>(radius * 1.3f));
        for (int i = 0; i < segments; ++i) {
            const float a0 = static_cast<float>(i) / segments * 2.0f *
                             std::numbers::pi_v<float>;
            const float a1 = static_cast<float>(i + 1) / segments * 2.0f *
                             std::numbers::pi_v<float>;
            line(cx + std::cos(a0) * radius, cy + std::sin(a0) * radius,
                 cx + std::cos(a1) * radius, cy + std::sin(a1) * radius, t, color);
        }
    };
    const auto arcLine = [&](float cx, float cy, float radius, float startDeg,
                             float sweepDeg) {
        const int segments = std::max(8, static_cast<int>(std::fabs(sweepDeg) / 9.0f));
        for (int i = 0; i < segments; ++i) {
            const float a0 = (startDeg + sweepDeg * static_cast<float>(i) / segments) *
                             std::numbers::pi_v<float> / 180.0f;
            const float a1 =
                (startDeg + sweepDeg * static_cast<float>(i + 1) / segments) *
                std::numbers::pi_v<float> / 180.0f;
            line(cx + std::cos(a0) * radius, cy + std::sin(a0) * radius,
                 cx + std::cos(a1) * radius, cy + std::sin(a1) * radius, t, color);
        }
    };
    const auto dot = [&](float cx, float cy, float diameter) {
        circle(cx, cy, diameter, color);
    };
    const auto outlineRect = [&](float x, float y, float w, float h, float radius) {
        roundRectOutline(Rect{x, y, w, h}, radius, color, t);
    };

    switch (iconType) {
    case Icon::Dice: {
        outlineRect(X(0.1f), Y(0.1f), s * 0.8f, s * 0.8f, s * 0.18f);
        const float d = s * 0.115f;
        dot(X(0.33f), Y(0.33f), d);
        dot(X(0.67f), Y(0.33f), d);
        dot(X(0.5f), Y(0.5f), d);
        dot(X(0.33f), Y(0.67f), d);
        dot(X(0.67f), Y(0.67f), d);
        break;
    }
    case Icon::Table: {
        outlineRect(X(0.1f), Y(0.13f), s * 0.8f, s * 0.74f, s * 0.12f);
        line(X(0.1f), Y(0.43f), X(0.9f), Y(0.43f), t, color);
        line(X(0.1f), Y(0.63f), X(0.9f), Y(0.63f), t, color);
        line(X(0.43f), Y(0.13f), X(0.43f), Y(0.87f), t, color);
        line(X(0.68f), Y(0.13f), X(0.68f), Y(0.87f), t, color);
        break;
    }
    case Icon::Sigma: {
        const float left = X(0.24f);
        const float right = X(0.78f);
        line(left, Y(0.2f), right, Y(0.2f), t, color);
        line(left, Y(0.2f), X(0.52f), Y(0.5f), t, color);
        line(X(0.52f), Y(0.5f), left, Y(0.8f), t, color);
        line(left, Y(0.8f), right, Y(0.8f), t, color);
        break;
    }
    case Icon::History:
    case Icon::Clock: {
        const float radius = s * 0.32f;
        outlineCircle(X(0.5f), Y(0.5f), radius);
        line(X(0.5f), Y(0.5f), X(0.5f), Y(0.31f), t, color);
        line(X(0.5f), Y(0.5f), X(0.68f), Y(0.58f), t, color);
        if (iconType == Icon::History) {
            arcLine(X(0.5f), Y(0.5f), radius * 1.02f, 148.0f, 66.0f);
            triangle(X(0.14f), Y(0.42f), X(0.14f), Y(0.26f), X(0.25f), Y(0.34f), color);
        }
        break;
    }
    case Icon::Sliders: {
        line(X(0.16f), Y(0.27f), X(0.84f), Y(0.27f), t, color);
        line(X(0.16f), Y(0.5f), X(0.84f), Y(0.5f), t, color);
        line(X(0.16f), Y(0.73f), X(0.84f), Y(0.73f), t, color);
        circle(X(0.62f), Y(0.27f), s * 0.16f, color);
        circle(X(0.35f), Y(0.5f), s * 0.16f, color);
        circle(X(0.55f), Y(0.73f), s * 0.16f, color);
        break;
    }
    case Icon::Info: {
        outlineCircle(X(0.5f), Y(0.5f), s * 0.33f);
        dot(X(0.5f), Y(0.33f), s * 0.085f);
        line(X(0.5f), Y(0.47f), X(0.5f), Y(0.7f), t, color);
        break;
    }
    case Icon::Play:
        triangle(X(0.3f), Y(0.18f), X(0.3f), Y(0.82f), X(0.83f), Y(0.5f), color);
        break;
    case Icon::Stop:
        roundRect(Rect{X(0.24f), Y(0.24f), s * 0.52f, s * 0.52f}, s * 0.1f, color);
        break;
    case Icon::Refresh: {
        const float radius = s * 0.29f;
        arcLine(X(0.5f), Y(0.52f), radius, -55.0f, 280.0f);
        const float endAngle = 225.0f * std::numbers::pi_v<float> / 180.0f;
        const float ax = X(0.5f) + std::cos(endAngle) * radius;
        const float ay = Y(0.52f) + std::sin(endAngle) * radius;
        triangle(ax - s * 0.11f, ay - s * 0.015f, ax + s * 0.045f, ay - s * 0.12f,
                 ax + s * 0.02f, ay + s * 0.08f, color);
        break;
    }
    case Icon::Trash: {
        line(X(0.2f), Y(0.27f), X(0.8f), Y(0.27f), t, color);
        line(X(0.4f), Y(0.2f), X(0.6f), Y(0.2f), t, color);
        line(X(0.29f), Y(0.32f), X(0.34f), Y(0.82f), t, color);
        line(X(0.71f), Y(0.32f), X(0.66f), Y(0.82f), t, color);
        line(X(0.34f), Y(0.82f), X(0.66f), Y(0.82f), t, color);
        line(X(0.44f), Y(0.42f), X(0.46f), Y(0.7f), t, color);
        line(X(0.56f), Y(0.42f), X(0.54f), Y(0.7f), t, color);
        break;
    }
    case Icon::Plus:
        line(X(0.27f), Y(0.5f), X(0.73f), Y(0.5f), t, color);
        line(X(0.5f), Y(0.27f), X(0.5f), Y(0.73f), t, color);
        break;
    case Icon::Minus:
        line(X(0.27f), Y(0.5f), X(0.73f), Y(0.5f), t, color);
        break;
    case Icon::Check:
        line(X(0.22f), Y(0.52f), X(0.42f), Y(0.72f), t, color);
        line(X(0.42f), Y(0.72f), X(0.8f), Y(0.29f), t, color);
        break;
    case Icon::ChevronDown:
        line(X(0.24f), Y(0.38f), X(0.5f), Y(0.64f), t, color);
        line(X(0.5f), Y(0.64f), X(0.76f), Y(0.38f), t, color);
        break;
    case Icon::ChevronLeft:
        line(X(0.6f), Y(0.24f), X(0.36f), Y(0.5f), t, color);
        line(X(0.36f), Y(0.5f), X(0.6f), Y(0.76f), t, color);
        break;
    case Icon::ChevronRight:
        line(X(0.4f), Y(0.24f), X(0.64f), Y(0.5f), t, color);
        line(X(0.64f), Y(0.5f), X(0.4f), Y(0.76f), t, color);
        break;
    case Icon::Close:
        line(X(0.25f), Y(0.25f), X(0.75f), Y(0.75f), t, color);
        line(X(0.75f), Y(0.25f), X(0.25f), Y(0.75f), t, color);
        break;
    case Icon::Image: {
        outlineRect(X(0.12f), Y(0.18f), s * 0.76f, s * 0.64f, s * 0.11f);
        dot(X(0.34f), Y(0.38f), s * 0.1f);
        line(X(0.17f), Y(0.72f), X(0.42f), Y(0.5f), t, color);
        line(X(0.42f), Y(0.5f), X(0.56f), Y(0.63f), t, color);
        line(X(0.56f), Y(0.63f), X(0.69f), Y(0.48f), t, color);
        line(X(0.69f), Y(0.48f), X(0.84f), Y(0.7f), t, color);
        break;
    }
    case Icon::Folder:
        line(X(0.15f), Y(0.3f), X(0.42f), Y(0.3f), t, color);
        line(X(0.42f), Y(0.3f), X(0.49f), Y(0.4f), t, color);
        line(X(0.49f), Y(0.4f), X(0.84f), Y(0.4f), t, color);
        line(X(0.84f), Y(0.4f), X(0.84f), Y(0.78f), t, color);
        line(X(0.84f), Y(0.78f), X(0.15f), Y(0.78f), t, color);
        line(X(0.15f), Y(0.78f), X(0.15f), Y(0.3f), t, color);
        break;
    case Icon::Download:
    case Icon::Upload: {
        const bool down = iconType == Icon::Download;
        const float startY = down ? 0.16f : 0.56f;
        const float endY = down ? 0.56f : 0.16f;
        line(X(0.5f), Y(startY), X(0.5f), Y(endY), t, color);
        const float tipY = down ? 0.6f : 0.12f;
        const float wingY = down ? 0.42f : 0.3f;
        line(X(0.5f), Y(tipY), X(0.34f), Y(wingY), t, color);
        line(X(0.5f), Y(tipY), X(0.66f), Y(wingY), t, color);
        line(X(0.18f), Y(0.7f), X(0.18f), Y(0.84f), t, color);
        line(X(0.18f), Y(0.84f), X(0.82f), Y(0.84f), t, color);
        line(X(0.82f), Y(0.84f), X(0.82f), Y(0.7f), t, color);
        break;
    }
    case Icon::Keyboard: {
        outlineRect(X(0.1f), Y(0.28f), s * 0.8f, s * 0.46f, s * 0.1f);
        const float dotY = Y(0.65f);
        for (int i = 0; i < 3; ++i) {
            dot(X(0.27f + i * 0.16f), dotY, s * 0.07f);
            dot(X(0.27f + i * 0.16f), Y(0.47f), s * 0.07f);
        }
        break;
    }
    case Icon::Sparkles: {
        const float cx = X(0.48f);
        const float cy = Y(0.5f);
        triangle(cx, Y(0.12f), cx - s * 0.07f, cy, cx + s * 0.07f, cy, color);
        triangle(cx, Y(0.88f), cx - s * 0.07f, cy, cx + s * 0.07f, cy, color);
        triangle(X(0.1f), cy, cx, cy - s * 0.07f, cx, cy + s * 0.07f, color);
        triangle(X(0.86f), cy, cx, cy - s * 0.07f, cx, cy + s * 0.07f, color);
        dot(X(0.78f), Y(0.24f), s * 0.09f);
        break;
    }
    case Icon::Users: {
        outlineCircle(X(0.36f), Y(0.38f), s * 0.13f);
        outlineCircle(X(0.67f), Y(0.41f), s * 0.1f);
        arcLine(X(0.36f), Y(0.78f), s * 0.26f, 190.0f, 160.0f);
        arcLine(X(0.68f), Y(0.78f), s * 0.2f, 200.0f, 140.0f);
        break;
    }
    case Icon::Target:
        outlineCircle(X(0.5f), Y(0.5f), s * 0.34f);
        outlineCircle(X(0.5f), Y(0.5f), s * 0.22f);
        dot(X(0.5f), Y(0.5f), s * 0.16f);
        break;
    case Icon::Calendar:
        outlineRect(X(0.14f), Y(0.2f), s * 0.72f, s * 0.66f, s * 0.11f);
        line(X(0.14f), Y(0.37f), X(0.86f), Y(0.37f), t, color);
        line(X(0.33f), Y(0.13f), X(0.33f), Y(0.27f), t, color);
        line(X(0.67f), Y(0.13f), X(0.67f), Y(0.27f), t, color);
        dot(X(0.35f), Y(0.56f), s * 0.07f);
        dot(X(0.55f), Y(0.56f), s * 0.07f);
        dot(X(0.35f), Y(0.72f), s * 0.07f);
        break;
    case Icon::Wand: {
        line(X(0.25f), Y(0.75f), X(0.67f), Y(0.33f), t * 1.2f, color);
        triangle(X(0.72f), Y(0.15f), X(0.65f), Y(0.3f), X(0.85f), Y(0.28f), color);
        dot(X(0.8f), Y(0.52f), s * 0.09f);
        dot(X(0.52f), Y(0.18f), s * 0.07f);
        break;
    }
    case Icon::Lock:
        roundRect(Rect{X(0.2f), Y(0.45f), s * 0.6f, s * 0.4f}, s * 0.1f, color);
        arcLine(X(0.5f), Y(0.45f), s * 0.22f, 180.0f, 180.0f);
        break;
    case Icon::Save:
        outlineRect(X(0.15f), Y(0.15f), s * 0.7f, s * 0.7f, s * 0.08f);
        line(X(0.33f), Y(0.15f), X(0.33f), Y(0.38f), t, color);
        line(X(0.33f), Y(0.38f), X(0.65f), Y(0.38f), t, color);
        line(X(0.65f), Y(0.38f), X(0.65f), Y(0.15f), t, color);
        outlineRect(X(0.33f), Y(0.58f), s * 0.34f, s * 0.27f, s * 0.03f);
        break;
    case Icon::Search:
        outlineCircle(X(0.43f), Y(0.43f), s * 0.24f);
        line(X(0.61f), Y(0.61f), X(0.82f), Y(0.82f), t * 1.2f, color);
        break;
    case Icon::Home:
        line(X(0.15f), Y(0.47f), X(0.5f), Y(0.17f), t, color);
        line(X(0.5f), Y(0.17f), X(0.85f), Y(0.47f), t, color);
        line(X(0.24f), Y(0.43f), X(0.24f), Y(0.82f), t, color);
        line(X(0.76f), Y(0.43f), X(0.76f), Y(0.82f), t, color);
        line(X(0.24f), Y(0.82f), X(0.76f), Y(0.82f), t, color);
        break;
    case Icon::ArrowUpRight:
        line(X(0.28f), Y(0.72f), X(0.72f), Y(0.28f), t, color);
        line(X(0.42f), Y(0.28f), X(0.72f), Y(0.28f), t, color);
        line(X(0.72f), Y(0.28f), X(0.72f), Y(0.58f), t, color);
        break;
    case Icon::Infinity:
        outlineCircle(X(0.33f), Y(0.5f), s * 0.18f);
        outlineCircle(X(0.67f), Y(0.5f), s * 0.18f);
        break;
    case Icon::Palette: {
        outlineCircle(X(0.5f), Y(0.5f), s * 0.34f);
        dot(X(0.35f), Y(0.38f), s * 0.1f);
        dot(X(0.61f), Y(0.33f), s * 0.09f);
        dot(X(0.69f), Y(0.55f), s * 0.08f);
        dot(X(0.45f), Y(0.68f), s * 0.07f);
        break;
    }
    case Icon::Link:
        line(X(0.25f), Y(0.62f), X(0.45f), Y(0.42f), t, color);
        line(X(0.55f), Y(0.58f), X(0.75f), Y(0.38f), t, color);
        line(X(0.22f), Y(0.53f), X(0.34f), Y(0.65f), t, color);
        line(X(0.66f), Y(0.35f), X(0.78f), Y(0.47f), t, color);
        break;
    case Icon::Copy:
        outlineRect(X(0.18f), Y(0.22f), s * 0.48f, s * 0.56f, s * 0.07f);
        outlineRect(X(0.34f), Y(0.34f), s * 0.48f, s * 0.56f, s * 0.07f);
        break;
    case Icon::Monitor:
        outlineRect(X(0.12f), Y(0.16f), s * 0.76f, s * 0.48f, s * 0.07f);
        line(X(0.5f), Y(0.64f), X(0.5f), Y(0.78f), t, color);
        line(X(0.34f), Y(0.82f), X(0.66f), Y(0.82f), t, color);
        break;
    case Icon::None:
    default:
        break;
    }
}

// ---------------------------------------------------------------------------
// Widgets
// ---------------------------------------------------------------------------

bool UI::button(const std::string &id, const Rect &rect, const std::string &label,
                const ButtonOptions &options)
{
    const bool enabled = options.enabled;
    const bool hover = enabled && hovered(rect);
    const float hoverValue = hoverAmount("button:" + id, hover);
    const bool down = enabled && mouseDownIn(rect);
    if (enabled) {
        cursor_ = CursorKind::Pointer;
    }
    const float radius = rect.h <= 32.0f ? 7.0f : 9.0f;

    SDL_Color fillColor = rgba(0, 0, 0, 0);
    SDL_Color borderColor = rgba(0, 0, 0, 0);
    SDL_Color textColor = theme_.text;
    bool drawFill = false;
    bool drawBorder = false;
    SDL_Color iconColor = textColor;
    const float disabledFactor = enabled ? 1.0f : 0.42f;

    switch (options.style) {
    case ButtonStyle::Primary:
        fillColor = mixColor(theme_.accent, lighten(theme_.accent, 0.08f), hoverValue);
        if (down) {
            fillColor = darken(fillColor, 0.06f);
        }
        textColor = theme_.accentText;
        iconColor = textColor;
        drawFill = true;
        break;
    case ButtonStyle::Secondary:
        fillColor = mixColor(theme_.panelStrong, theme_.accentSoft, hoverValue * 0.55f);
        borderColor = mixColor(theme_.inputBorder, theme_.accent, 0.45f * hoverValue);
        textColor = theme_.text;
        iconColor = theme_.textSecondary;
        drawFill = true;
        drawBorder = true;
        break;
    case ButtonStyle::Ghost:
        fillColor = withAlpha(theme_.hover, static_cast<int>(hoverValue * 255.0f));
        textColor = mixColor(theme_.textSecondary, theme_.text, hoverValue);
        iconColor = textColor;
        drawFill = fillColor.a > 0;
        break;
    case ButtonStyle::Soft:
        fillColor = withAlpha(theme_.accent, static_cast<int>(26.0f + hoverValue * 18.0f));
        textColor = theme_.accent;
        iconColor = theme_.accent;
        drawFill = true;
        break;
    case ButtonStyle::Danger:
        fillColor = mixColor(theme_.danger, lighten(theme_.danger, 0.08f), hoverValue);
        if (down) {
            fillColor = darken(fillColor, 0.06f);
        }
        textColor = rgba(255, 255, 255);
        iconColor = textColor;
        drawFill = true;
        break;
    case ButtonStyle::Link:
        textColor = mixColor(theme_.accent, lighten(theme_.accent, 0.15f), hoverValue);
        iconColor = textColor;
        break;
    }

    if (!enabled) {
        fillColor.a = static_cast<Uint8>(fillColor.a * disabledFactor);
        borderColor.a = static_cast<Uint8>(borderColor.a * disabledFactor);
        textColor.a = static_cast<Uint8>(textColor.a * disabledFactor);
        iconColor.a = static_cast<Uint8>(iconColor.a * disabledFactor);
    }

    if (drawFill && fillColor.a > 0) {
        roundRect(rect, radius, fillColor);
    }
    if (drawBorder && borderColor.a > 0) {
        roundRectOutline(rect, radius, borderColor, 1.0f);
    }
    if (options.style == ButtonStyle::Secondary && !drawBorder) {
        roundRectOutline(rect, radius, theme_.inputBorder, 1.0f);
    }

    const float iconSize = rect.h <= 32.0f ? 14.0f : 16.0f;
    const float gap = label.empty() ? 0.0f : 7.0f;
    const bool boldText = options.bold || options.style == ButtonStyle::Primary;
    TextMetrics textMetrics = measure(label, options.fontSize, boldText, false);
    float totalWidth = textMetrics.width;
    if (options.icon != Icon::None) {
        totalWidth += iconSize + gap;
    }
    if (options.rightIcon != Icon::None) {
        totalWidth += iconSize + gap;
    }
    float contentX = rect.x + (rect.w - totalWidth) * 0.5f;
    float contentY = rect.y + (rect.h - textMetrics.height) * 0.5f;
    if (down) {
        contentY += 1.0f;
    }
    if (options.icon != Icon::None) {
        icon(options.icon, Rect{contentX, rect.y + (rect.h - iconSize) * 0.5f + (down ? 1.0f : 0.0f),
                               iconSize, iconSize},
             iconColor);
        contentX += iconSize + gap;
    }
    if (!label.empty()) {
        text(label, Rect{contentX, contentY, textMetrics.width, textMetrics.height},
             options.fontSize, textColor, TextAlign::Left, VAlign::Top, boldText, false,
             1.0f, false);
        contentX += textMetrics.width;
    }
    if (options.rightIcon != Icon::None) {
        if (!label.empty()) {
            contentX += gap;
        }
        icon(options.rightIcon,
             Rect{contentX, rect.y + (rect.h - iconSize) * 0.5f + (down ? 1.0f : 0.0f),
                  iconSize, iconSize},
             iconColor);
    }

    return enabled && hover && mousePressed_;
}

int UI::segmented(const std::string &id, const Rect &rect,
                  const std::vector<std::string> &labels, const std::vector<Icon> &icons,
                  int selected, bool enabled, int fontSize)
{
    if (labels.empty()) {
        return selected;
    }
    roundRect(rect, 9.0f, theme_.input);
    const float inset = 3.0f;
    const float segmentWidth =
        (rect.w - inset * 2.0f) / static_cast<float>(labels.size());
    int result = selected;
    for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
        const Rect segment{rect.x + inset + segmentWidth * static_cast<float>(i),
                           rect.y + inset, segmentWidth, rect.h - inset * 2.0f};
        const bool hover = enabled && hovered(segment);
        const float hoverValue =
            hoverAmount("segment:" + id + ":" + std::to_string(i), hover);
        const bool active = i == selected;
        if (active) {
            shadow(segment, 7.0f, withAlpha(theme_.shadow, 24), 2.0f);
            roundRect(segment, 7.0f, theme_.panelStrong);
            roundRectOutline(segment, 7.0f,
                             withAlpha(theme_.accent, 55), 1.0f);
        } else if (hoverValue > 0.0f) {
            roundRect(segment, 7.0f,
                      withAlpha(theme_.hover,
                                static_cast<int>(hoverValue * 150.0f)));
        }
        SDL_Color textColor = active ? theme_.accent
                                     : mixColor(theme_.textSecondary, theme_.text,
                                                hoverValue);
        if (!enabled) {
            textColor.a = 100;
        }
        const Icon iconType = i < static_cast<int>(icons.size()) ? icons[i] : Icon::None;
        const float iconSize = 15.0f;
        const TextMetrics metrics =
            measure(labels[i], fontSize, active, false);
        const float gap = iconType != Icon::None ? 6.0f : 0.0f;
        const float totalWidth = metrics.width + (iconType != Icon::None ? iconSize + gap : 0.0f);
        float startX = segment.cx() - totalWidth * 0.5f;
        const float centerY = segment.cy();
        if (iconType != Icon::None) {
            icon(iconType, Rect{startX, centerY - iconSize * 0.5f, iconSize, iconSize},
                 textColor);
            startX += iconSize + gap;
        }
        text(labels[i], Rect{startX, segment.y, metrics.width, segment.h}, fontSize,
             textColor, TextAlign::Left, VAlign::Middle, active, false, 1.0f, false);
        if (hover) {
            cursor_ = CursorKind::Pointer;
            if (mousePressed_) {
                result = i;
            }
        }
    }
    return result;
}

bool UI::checkbox(const std::string &id, const Rect &rect, const std::string &label,
                  bool value, bool enabled)
{
    const bool hover = enabled && hovered(rect);
    const float hoverValue = hoverAmount("checkbox:" + id, hover);
    if (enabled) {
        cursor_ = CursorKind::Pointer;
    }
    const float boxSize = 18.0f;
    const float boxY = rect.y + (rect.h - boxSize) * 0.5f;
    const Rect box{rect.x, boxY, boxSize, boxSize};
    SDL_Color boxFill = value ? theme_.accent : theme_.input;
    if (value) {
        boxFill = mixColor(boxFill, lighten(boxFill, 0.08f), hoverValue * 0.4f);
    } else {
        boxFill = mixColor(boxFill, theme_.hover, hoverValue * 0.8f);
    }
    SDL_Color border = value ? theme_.accent
                             : mixColor(theme_.inputBorder, theme_.accent,
                                        0.55f * hoverValue + 0.12f);
    if (!enabled) {
        boxFill.a = 90;
        border.a = 80;
    }
    roundRect(box, 5.0f, boxFill);
    roundRectOutline(box, 5.0f, border, 1.0f);
    if (value) {
        SDL_Color checkColor = enabled ? rgba(255, 255, 255) : rgba(255, 255, 255, 150);
        line(box.x + 4.5f, box.y + 9.0f, box.x + 7.5f, box.y + 12.5f, 1.8f, checkColor);
        line(box.x + 7.5f, box.y + 12.5f, box.x + 13.5f, box.y + 5.5f, 1.8f, checkColor);
    }
    SDL_Color textColor = enabled ? theme_.text : theme_.textMuted;
    if (!value && enabled) {
        textColor = mixColor(theme_.textSecondary, theme_.text, hoverValue * 0.7f);
    }
    if (!label.empty()) {
        text(label, Rect{rect.x + boxSize + 9.0f, rect.y, rect.w - boxSize - 9.0f, rect.h},
             13, textColor, TextAlign::Left, VAlign::Middle, false, false, 1.0f, true);
    }
    return enabled && hover && mousePressed_;
}

bool UI::toggleSwitch(const std::string &id, const Rect &rect, bool value, bool enabled)
{
    const bool hover = enabled && hovered(rect);
    if (enabled) {
        cursor_ = CursorKind::Pointer;
    }
    const float t = hoverAmount("switch:" + id, value ? 1.0f : 0.0f, 18.0f);
    const float knobSize = rect.h - 6.0f;
    SDL_Color track = mixColor(theme_.inputBorder, theme_.accent, t);
    if (!enabled) {
        track.a = 110;
    }
    roundRect(rect, rect.h * 0.5f, track);
    if (hover) {
        roundRectOutline(rect.inset(-1.0f, -1.0f), rect.h * 0.5f + 1.0f,
                         withAlpha(theme_.accent, 70), 1.5f);
    }
    const float knobX = rect.x + 3.0f + t * (rect.w - knobSize - 6.0f);
    const float knobY = rect.y + 3.0f;
    circle(knobX + knobSize * 0.5f, knobY + knobSize * 0.5f + 1.5f, knobSize,
           withAlpha(theme_.shadow, 55));
    circle(knobX + knobSize * 0.5f, knobY + knobSize * 0.5f, knobSize,
           enabled ? theme_.panelStrong : withAlpha(theme_.panelStrong, 150));
    return enabled && hover && mousePressed_;
}

bool UI::slider(const std::string &id, const Rect &rect, int &value, int minValue,
                int maxValue, int step)
{
    if (maxValue <= minValue) {
        return false;
    }
    step = std::max(1, step);
    const bool hover = hovered(rect);
    const float hoverValue = hoverAmount("slider:" + id, hover || activeSlider_ == id);
    const float radius = 8.0f + hoverValue;
    const float centerY = rect.cy();
    const float usable = rect.w - radius * 2.0f;
    const float fraction = std::clamp(
        static_cast<float>(value - minValue) / static_cast<float>(maxValue - minValue),
        0.0f, 1.0f);
    const float knobX = rect.x + radius + usable * fraction;
    bool changed = false;

    if (hover || activeSlider_ == id) {
        cursor_ = CursorKind::Pointer;
    }

    if (mousePressed_ && hovered(rect)) {
        activeSlider_ = id;
    }
    if (activeSlider_ == id && mouseDown_) {
        const float t = std::clamp((mouseX_ - rect.x - radius) / std::max(1.0f, usable),
                                   0.0f, 1.0f);
        const int raw = minValue + static_cast<int>(
                                       std::lround(t * static_cast<float>(maxValue - minValue)));
        int snapped = minValue + ((raw - minValue) / step) * step;
        snapped = std::clamp(snapped, minValue, maxValue);
        if (snapped != value) {
            value = snapped;
            changed = true;
        }
    }
    const float newFraction = std::clamp(
        static_cast<float>(value - minValue) / static_cast<float>(maxValue - minValue),
        0.0f, 1.0f);
    const float currentKnobX = rect.x + radius + usable * newFraction;

    const Rect track{rect.x + radius, centerY - 3.0f,
                     std::max(1.0f, rect.w - radius * 2.0f), 6.0f};
    roundRect(track, 3.0f, theme_.inputBorder);
    if (newFraction > 0.0f) {
        roundRect(Rect{track.x, track.y, std::max(6.0f, track.w * newFraction), track.h},
                  3.0f, theme_.accent);
    }
    if (hoverValue > 0.0f) {
        circle(currentKnobX, centerY, radius * 2.0f + 6.0f,
               withAlpha(theme_.accent, static_cast<int>(hoverValue * 24.0f)));
    }
    circle(currentKnobX + 1.0f, centerY + 2.0f, radius * 2.0f,
           withAlpha(theme_.shadow, 55));
    circle(currentKnobX, centerY, radius * 2.0f, theme_.panelStrong);
    circle(currentKnobX, centerY, radius * 2.0f - 4.0f, theme_.accent);
    circle(currentKnobX, centerY, radius * 2.0f - 9.0f, theme_.panelStrong);
    (void)knobX;
    if (mouseReleased_) {
        activeSlider_.clear();
    }
    (void)knobX;
    return changed;
}

// ---------------------------------------------------------------------------
// Text focus and fields
// ---------------------------------------------------------------------------

std::string *UI::focusText()
{
    if (!focus_.active()) {
        return nullptr;
    }
    if (focus_.kind == FocusKind::Integer) {
        return &focus_.intBuffer;
    }
    return focus_.text;
}

void UI::startTextFocus(const std::string &id, std::string *value, const Rect &rect,
                        int maxCodepoints, bool numeric)
{
    if (focus_.active()) {
        commitFocus();
    }
    if (!value) {
        return;
    }
    focus_ = FocusState{};
    focus_.kind = FocusKind::Text;
    focus_.id = id;
    focus_.text = value;
    focus_.rect = rect;
    focus_.cursor = static_cast<int>(value->size());
    focus_.anchor = focus_.cursor;
    focus_.maxCodepoints = std::max(1, maxCodepoints);
    focus_.numeric = numeric;
    focus_.usedThisFrame = true;
    if (window_) {
        SDL_StartTextInput(window_);
        updateTextInputArea();
    }
}

void UI::startIntFocus(const std::string &id, int *value, const Rect &rect, int minValue,
                       int maxValue)
{
    if (focus_.active()) {
        commitFocus();
    }
    if (!value) {
        return;
    }
    focus_ = FocusState{};
    focus_.kind = FocusKind::Integer;
    focus_.id = id;
    focus_.intTarget = value;
    focus_.intMin = minValue;
    focus_.intMax = maxValue;
    focus_.intBuffer = std::to_string(*value);
    focus_.rect = rect;
    focus_.cursor = static_cast<int>(focus_.intBuffer.size());
    focus_.anchor = focus_.cursor;
    focus_.maxCodepoints = 9;
    focus_.numeric = true;
    focus_.usedThisFrame = true;
    if (window_) {
        SDL_StartTextInput(window_);
        updateTextInputArea();
    }
}

void UI::commitFocus()
{
    if (!focus_.active()) {
        return;
    }
    if (focus_.kind == FocusKind::Integer && focus_.intTarget) {
        const std::string trimmed = trim(focus_.intBuffer);
        if (!trimmed.empty()) {
            char *end = nullptr;
            errno = 0;
            const long long parsed = std::strtoll(trimmed.c_str(), &end, 10);
            if (end != trimmed.c_str() && errno != ERANGE) {
                int value = static_cast<int>(
                    std::clamp<long long>(parsed, focus_.intMin, focus_.intMax));
                if (*focus_.intTarget != value) {
                    *focus_.intTarget = value;
                    valueCommitted_ = true;
                }
            }
        }
    }
    focus_ = FocusState{};
    selectingFocus_ = false;
    if (window_) {
        SDL_StopTextInput(window_);
    }
}

void UI::insertFocusText(std::string_view raw)
{
    std::string *target = focusText();
    if (!target) {
        return;
    }
    std::string filtered;
    filtered.reserve(raw.size());
    for (char c : raw) {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (c == '\r') {
            continue;
        }
        if (c == '\n' || c == '\t') {
            if (focus_.numeric) {
                continue;
            }
            filtered.push_back(' ');
            continue;
        }
        if (uc < 0x20) {
            continue;
        }
        if (focus_.numeric && !isAsciiDigit(c)) {
            continue;
        }
        filtered.push_back(c);
    }
    if (filtered.empty()) {
        return;
    }
    if (focus_.anchor != focus_.cursor) {
        eraseSelection();
    }
    const int cursor = std::clamp(focus_.cursor, 0, static_cast<int>(target->size()));
    std::string next = target->substr(0, static_cast<std::size_t>(cursor)) + filtered +
                       target->substr(static_cast<std::size_t>(cursor));
    if (utf8Length(next) > focus_.maxCodepoints) {
        next = utf8Truncate(next, focus_.maxCodepoints);
    }
    *target = std::move(next);
    focus_.cursor = std::min(static_cast<int>(target->size()),
                             cursor + static_cast<int>(filtered.size()));
    focus_.anchor = focus_.cursor;
    focus_.composition.clear();
}

void UI::eraseSelection()
{
    std::string *target = focusText();
    if (!target || focus_.anchor == focus_.cursor) {
        return;
    }
    int first = std::min(focus_.anchor, focus_.cursor);
    int last = std::max(focus_.anchor, focus_.cursor);
    first = std::clamp(first, 0, static_cast<int>(target->size()));
    last = std::clamp(last, 0, static_cast<int>(target->size()));
    target->erase(static_cast<std::size_t>(first), static_cast<std::size_t>(last - first));
    focus_.cursor = first;
    focus_.anchor = first;
}

std::string UI::selectedFocusText() const
{
    if (!focus_.active()) {
        return {};
    }
    const std::string *target = focus_.kind == FocusKind::Integer
                                    ? &focus_.intBuffer
                                    : focus_.text;
    if (!target || focus_.anchor == focus_.cursor) {
        return {};
    }
    int first = std::min(focus_.anchor, focus_.cursor);
    int last = std::max(focus_.anchor, focus_.cursor);
    first = std::clamp(first, 0, static_cast<int>(target->size()));
    last = std::clamp(last, 0, static_cast<int>(target->size()));
    return target->substr(static_cast<std::size_t>(first),
                          static_cast<std::size_t>(last - first));
}

void UI::handleTextInput(const char *text)
{
    if (!focus_.active() || !text) {
        return;
    }
    insertFocusText(text);
}

void UI::handleTextEditing(const char *text)
{
    if (!focus_.active()) {
        return;
    }
    focus_.composition = text ? text : "";
    if (focus_.numeric) {
        focus_.composition.clear();
    }
}

bool UI::handleKeyDown(const SDL_KeyboardEvent &event)
{
    if (!focus_.active()) {
        return false;
    }
    const SDL_Keycode key = event.key;
    const SDL_Keymod mod = event.mod;
    const bool ctrl = (mod & SDL_KMOD_CTRL) != 0;
    const bool shift = (mod & SDL_KMOD_SHIFT) != 0;
    const bool repeat = event.repeat;

    if (ctrl) {
        if (key == SDLK_A) {
            focus_.anchor = 0;
            focus_.cursor = static_cast<int>(focusText()->size());
            return true;
        }
        if (key == SDLK_C || key == SDLK_X) {
            const std::string selected = selectedFocusText();
            if (!selected.empty()) {
                SDL_SetClipboardText(selected.c_str());
                if (key == SDLK_X) {
                    eraseSelection();
                }
            }
            return true;
        }
        if (key == SDLK_V) {
            char *clipboard = SDL_GetClipboardText();
            if (clipboard) {
                insertFocusText(clipboard);
                SDL_free(clipboard);
            }
            return true;
        }
    }

    std::string *target = focus_.kind == FocusKind::Integer ? &focus_.intBuffer
                                                           : focus_.text;
    if (!target) {
        return false;
    }
    const int length = static_cast<int>(target->size());
    focus_.cursor = std::clamp(focus_.cursor, 0, length);
    focus_.anchor = std::clamp(focus_.anchor, 0, length);

    switch (key) {
    case SDLK_ESCAPE:
        if (!repeat) {
            clearFocus(false);
        }
        return true;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        if (!repeat) {
            if (focus_.kind == FocusKind::Integer) {
                commitFocus();
            } else {
                submitId_ = focus_.id;
                submitRequested_ = true;
            }
        }
        return true;
    case SDLK_TAB:
        if (!repeat) {
            commitFocus();
        }
        return true;
    case SDLK_BACKSPACE:
        if (focus_.anchor != focus_.cursor) {
            eraseSelection();
        } else if (focus_.cursor > 0) {
            const int prev = static_cast<int>(utf8Prev(*target, focus_.cursor));
            target->erase(static_cast<std::size_t>(prev),
                          static_cast<std::size_t>(focus_.cursor - prev));
            focus_.cursor = prev;
            focus_.anchor = prev;
        }
        focus_.composition.clear();
        return true;
    case SDLK_DELETE:
        if (focus_.anchor != focus_.cursor) {
            eraseSelection();
        } else if (focus_.cursor < length) {
            const int next = static_cast<int>(utf8Next(*target, focus_.cursor));
            target->erase(static_cast<std::size_t>(focus_.cursor),
                          static_cast<std::size_t>(next - focus_.cursor));
        }
        focus_.composition.clear();
        return true;
    case SDLK_LEFT: {
        if (!shift) {
            if (focus_.anchor != focus_.cursor) {
                focus_.cursor = std::min(focus_.anchor, focus_.cursor);
                focus_.anchor = focus_.cursor;
                return true;
            }
        }
        const int next = static_cast<int>(utf8Prev(*target, focus_.cursor));
        focus_.cursor = next;
        if (!shift) {
            focus_.anchor = next;
        }
        return true;
    }
    case SDLK_RIGHT: {
        if (!shift) {
            if (focus_.anchor != focus_.cursor) {
                focus_.cursor = std::max(focus_.anchor, focus_.cursor);
                focus_.anchor = focus_.cursor;
                return true;
            }
        }
        const int next = static_cast<int>(utf8Next(*target, focus_.cursor));
        focus_.cursor = next;
        if (!shift) {
            focus_.anchor = next;
        }
        return true;
    }
    case SDLK_HOME:
        focus_.cursor = 0;
        if (!shift) {
            focus_.anchor = 0;
        }
        return true;
    case SDLK_END:
        focus_.cursor = length;
        if (!shift) {
            focus_.anchor = length;
        }
        return true;
    default:
        break;
    }
    return false;
}

void UI::setCursorFromMouse(const Rect &textRect, int fontSize, bool mono, bool integer)
{
    std::string *target = focusText();
    if (!target) {
        return;
    }
    (void)integer;
    TTF_Font *fontPtr = font(fontSize, false, mono);
    if (!fontPtr) {
        return;
    }
    const float targetX = mouseX_ - textRect.x + static_cast<float>(focus_.scrollX);
    int best = 0;
    float bestDistance = std::fabs(targetX);
    int cursor = 0;
    while (true) {
        const int width = static_cast<int>(measure(target->substr(0, cursor), fontSize,
                                                   false, mono)
                                               .width);
        const float distance = std::fabs(static_cast<float>(width) - targetX);
        if (distance < bestDistance) {
            bestDistance = distance;
            best = cursor;
        }
        if (cursor >= static_cast<int>(target->size())) {
            break;
        }
        cursor = static_cast<int>(utf8Next(*target, cursor));
    }
    focus_.cursor = best;
}

void UI::drawCaretAndSelection(const Rect &textRect, const std::string &text,
                               int fontSize, bool mono, int fontPad, bool integer)
{
    (void)fontPad;
    (void)integer;
    TTF_Font *fontPtr = font(fontSize, false, mono);
    if (!fontPtr) {
        return;
    }
    const float textY = textRect.y + (textRect.h - lineHeight(fontSize, false, mono)) * 0.5f;
    (void)textY;
    if (focus_.anchor != focus_.cursor) {
        const int first = std::clamp(std::min(focus_.anchor, focus_.cursor), 0,
                                     static_cast<int>(text.size()));
        const int last = std::clamp(std::max(focus_.anchor, focus_.cursor), 0,
                                    static_cast<int>(text.size()));
        const float x1 = textRect.x +
                         measure(text.substr(0, first), fontSize, false, mono).width -
                         static_cast<float>(focus_.scrollX);
        const float x2 = textRect.x +
                         measure(text.substr(0, last), fontSize, false, mono).width -
                         static_cast<float>(focus_.scrollX);
        roundRect(Rect{x1, textRect.y + 4.0f, std::max(1.0f, x2 - x1),
                       textRect.h - 8.0f},
                  3.0f, withAlpha(theme_.accent, 48));
    }
}

void UI::drawFocusText(const Rect &textRect, std::string &text, int fontSize, bool mono,
                       bool numeric, bool integer)
{
    (void)numeric;
    TTF_Font *fontPtr = font(fontSize, false, mono);
    if (!fontPtr) {
        return;
    }
    focus_.cursor = std::clamp(focus_.cursor, 0, static_cast<int>(text.size()));
    focus_.anchor = std::clamp(focus_.anchor, 0, static_cast<int>(text.size()));
    while (focus_.cursor > 0 &&
           (static_cast<unsigned char>(text[static_cast<std::size_t>(focus_.cursor)]) &
            0xC0) == 0x80) {
        --focus_.cursor;
    }
    while (focus_.anchor > 0 &&
           (static_cast<unsigned char>(text[static_cast<std::size_t>(focus_.anchor)]) &
            0xC0) == 0x80) {
        --focus_.anchor;
    }

    const TextMetrics fullMetrics = measure(text, fontSize, false, mono);
    const float cursorWidth =
        measure(text.substr(0, static_cast<std::size_t>(focus_.cursor)), fontSize, false,
                mono)
            .width;
    const float viewWidth = std::max(1.0f, textRect.w);
    const float maxScroll = std::max(0.0f, fullMetrics.width - viewWidth);
    if (cursorWidth - static_cast<float>(focus_.scrollX) > viewWidth - 2.0f) {
        focus_.scrollX = static_cast<int>(std::ceil(cursorWidth - viewWidth + 2.0f));
    }
    if (cursorWidth - static_cast<float>(focus_.scrollX) < 0.0f) {
        focus_.scrollX = static_cast<int>(std::floor(cursorWidth));
    }
    focus_.scrollX = std::clamp(focus_.scrollX, 0, static_cast<int>(std::ceil(maxScroll)));
    const float metricsHeight = fullMetrics.height > 0.0f
                                    ? fullMetrics.height
                                    : lineHeight(fontSize, false, mono);
    const float textY = textRect.y + (textRect.h - metricsHeight) * 0.5f;

    pushClip(textRect);
    drawCaretAndSelection(textRect, text, fontSize, mono, 0, integer);
    drawTextTexture(text, fontPtr, textRect.x - static_cast<float>(focus_.scrollX), textY,
                    theme_.text, 1.0f);

    float caretX = textRect.x + cursorWidth - static_cast<float>(focus_.scrollX);
    if (!focus_.composition.empty()) {
        drawTextTexture(focus_.composition, fontPtr, caretX, textY, theme_.accent, 0.95f);
        const float compositionWidth =
            measure(focus_.composition, fontSize, false, mono).width;
        line(caretX, textY + metricsHeight - 2.0f, caretX + compositionWidth,
             textY + metricsHeight - 2.0f, 1.2f, withAlpha(theme_.accent, 170));
        caretX += compositionWidth;
    }
    const bool showCaret = !focus_.composition.empty() ||
                           std::fmod(time_, 1.1) < 0.65;
    if (showCaret) {
        roundRect(Rect{caretX, textY + 2.0f, 1.6f,
                       std::max(10.0f, metricsHeight - 4.0f)},
                  0.8f, theme_.accent);
    }
    popClip();
}

TextFieldResult UI::textField(const std::string &id, const Rect &rect, std::string &value,
                              const TextFieldOptions &options)
{
    TextFieldResult result;
    bool focused = focus_.active() && focus_.id == id && focus_.kind == FocusKind::Text;
    if (!focus_.active() && focusRequest_ == id) {
        startTextFocus(id, &value, rect, options.maxCodepoints, options.numeric);
        focusRequest_.clear();
        focused = true;
    }

    const bool hover = hovered(rect);
    const float hoverValue = hoverAmount("field:" + id, hover || focused);
    SDL_Color background = theme_.input;
    SDL_Color border = focused ? theme_.accent
                               : mixColor(theme_.inputBorder, theme_.accent,
                                          0.35f * hoverValue);
    if (focused) {
        border = theme_.accent;
    }
    roundRect(rect, 8.0f, background);
    roundRectOutline(rect, 8.0f, border, focused ? 1.6f : 1.0f);
    if (hover || focused) {
        cursor_ = CursorKind::Text;
    }

    float leftPad = 12.0f;
    if (options.icon != Icon::None) {
        const float iconSize = 17.0f;
        icon(options.icon, Rect{rect.x + 11.0f, rect.y + (rect.h - iconSize) * 0.5f,
                                iconSize, iconSize},
             focused ? theme_.accent : theme_.textMuted);
        leftPad = 36.0f;
    }
    const float rightPad = 12.0f;
    const Rect textRect{rect.x + leftPad, rect.y + 5.0f,
                        std::max(4.0f, rect.w - leftPad - rightPad), rect.h - 10.0f};

    if (!inputBlocked_ && mousePressed_ && rect.contains(mouseX_, mouseY_)) {
        if (!focused) {
            startTextFocus(id, &value, rect, options.maxCodepoints, options.numeric);
            focused = true;
        }
        focus_.usedThisFrame = true;
        setCursorFromMouse(textRect, options.fontSize, false, false);
        focus_.anchor = focus_.cursor;
        selectingFocus_ = true;
        focus_.dragSelecting = true;
    } else if (focused) {
        focus_.usedThisFrame = true;
        focus_.rect = rect;
        if (mouseDown_ && selectingFocus_ && rect.contains(mouseX_, mouseY_)) {
            setCursorFromMouse(textRect, options.fontSize, false, false);
        }
    }
    if (focused && !mouseDown_) {
        focus_.dragSelecting = false;
    }

    if (focused) {
        drawFocusText(textRect, value, options.fontSize, false, options.numeric, false);
    } else if (value.empty()) {
        if (!options.placeholder.empty()) {
            text(options.placeholder, textRect, options.fontSize, theme_.textMuted,
                 TextAlign::Left, VAlign::Middle, false, false, 0.9f, true);
        }
    } else {
        text(value, textRect, options.fontSize, theme_.text, TextAlign::Left,
             VAlign::Middle, false, false, 1.0f, true);
    }

    result.focused = focused;
    result.submitted = submitRequested_ && submitId_ == id;
    return result;
}

bool UI::intField(const std::string &id, const Rect &rect, int &value, int minValue,
                  int maxValue, int step, int fontSize, bool steppers)
{
    if (maxValue < minValue) {
        std::swap(minValue, maxValue);
    }
    step = std::max(1, step);
    bool focused = focus_.active() && focus_.id == id && focus_.kind == FocusKind::Integer;
    bool changed = false;

    const float stepperWidth = steppers ? 31.0f : 0.0f;
    const Rect textRect{rect.x + 12.0f, rect.y + 5.0f,
                        std::max(10.0f, rect.w - 24.0f - stepperWidth * 2.0f), rect.h - 10.0f};
    const Rect minusRect{rect.right() - stepperWidth * 2.0f, rect.y + 4.0f, stepperWidth,
                         rect.h - 8.0f};
    const Rect plusRect{rect.right() - stepperWidth, rect.y + 4.0f, stepperWidth,
                        rect.h - 8.0f};

    const bool hover = hovered(rect);
    const float hoverValue = hoverAmount("int:" + id, hover || focused);
    const SDL_Color border = focused ? theme_.accent
                                     : mixColor(theme_.inputBorder, theme_.accent,
                                                0.32f * hoverValue);
    roundRect(rect, 8.0f, theme_.input);
    roundRectOutline(rect, 8.0f, border, focused ? 1.6f : 1.0f);
    if (hover || focused) {
        cursor_ = CursorKind::Text;
    }

    if (steppers) {
        line(minusRect.x, rect.y + 10.0f, minusRect.x, rect.bottom() - 10.0f, 1.0f,
             theme_.divider);
        line(plusRect.x, rect.y + 10.0f, plusRect.x, rect.bottom() - 10.0f, 1.0f,
             theme_.divider);
        const bool minusHover = hovered(minusRect);
        const bool plusHover = hovered(plusRect);
        const float minusHoverValue = hoverAmount("intminus:" + id, minusHover);
        const float plusHoverValue = hoverAmount("intplus:" + id, plusHover);
        if (minusHoverValue > 0.0f) {
            roundRect(minusRect.inset(3.0f, 3.0f), 6.0f,
                      withAlpha(theme_.hover,
                                static_cast<int>(minusHoverValue * 180.0f)));
        }
        if (plusHoverValue > 0.0f) {
            roundRect(plusRect.inset(3.0f, 3.0f), 6.0f,
                      withAlpha(theme_.hover,
                                static_cast<int>(plusHoverValue * 180.0f)));
        }
        icon(Icon::Minus, Rect{minusRect.cx() - 8.0f, minusRect.cy() - 8.0f, 16.0f, 16.0f},
             minusHover ? theme_.accent : theme_.textSecondary, 1.7f);
        icon(Icon::Plus, Rect{plusRect.cx() - 8.0f, plusRect.cy() - 8.0f, 16.0f, 16.0f},
             plusHover ? theme_.accent : theme_.textSecondary, 1.7f);
        if (!inputBlocked_ && minusHover && mousePressed_) {
            if (focus_.active()) {
                commitFocus();
            }
            const int next = std::clamp(value - step, minValue, maxValue);
            changed = changed || next != value;
            value = next;
            focused = false;
            cursor_ = CursorKind::Pointer;
        }
        if (!inputBlocked_ && plusHover && mousePressed_) {
            if (focus_.active()) {
                commitFocus();
            }
            const int next = std::clamp(value + step, minValue, maxValue);
            changed = changed || next != value;
            value = next;
            focused = false;
            cursor_ = CursorKind::Pointer;
        }
    }

    if (!inputBlocked_ && mousePressed_ && textRect.contains(mouseX_, mouseY_)) {
        if (!focused) {
            startIntFocus(id, &value, textRect, minValue, maxValue);
            focused = true;
        }
        focus_.usedThisFrame = true;
        setCursorFromMouse(textRect, fontSize, true, true);
        focus_.anchor = focus_.cursor;
        selectingFocus_ = true;
        focus_.dragSelecting = true;
    } else if (focused) {
        focus_.usedThisFrame = true;
        focus_.rect = textRect;
        if (mouseDown_ && selectingFocus_ && textRect.contains(mouseX_, mouseY_)) {
            setCursorFromMouse(textRect, fontSize, true, true);
        }
    }

    if (focused) {
        drawFocusText(textRect, focus_.intBuffer, fontSize, true, true, true);
    } else {
        text(std::to_string(value), textRect, fontSize, theme_.text, TextAlign::Left,
             VAlign::Middle, false, true, 1.0f, true);
    }
    return changed;
}

void UI::updateTextInputArea()
{
    if (!focus_.active() || !window_ || !renderer_) {
        return;
    }
    SDL_FRect outer = focus_.rect.toSDLF();
    float windowX = 0.0f;
    float windowY = 0.0f;
    float windowRight = 0.0f;
    float windowBottom = 0.0f;
    SDL_RenderCoordinatesToWindow(renderer_, outer.x, outer.y, &windowX, &windowY);
    SDL_RenderCoordinatesToWindow(renderer_, outer.x + outer.w, outer.y + outer.h,
                                  &windowRight, &windowBottom);
    SDL_Rect area{static_cast<int>(std::lround(windowX)),
                  static_cast<int>(std::lround(windowY)),
                  std::max(1, static_cast<int>(std::lround(windowRight - windowX))),
                  std::max(1, static_cast<int>(std::lround(windowBottom - windowY)))};
    SDL_SetTextInputArea(window_, &area, 0);
}

} // namespace cp

