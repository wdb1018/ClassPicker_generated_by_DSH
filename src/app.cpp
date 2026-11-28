#include "app.h"

#include "json.h"
#include "util.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_version.h>
#include <SDL3_image/SDL_image.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <numbers>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace cp {

namespace {

constexpr float kCanvasHeight = 800.0f;
constexpr float kSidebarX = 14.0f;
constexpr float kSidebarY = 14.0f;
constexpr float kSidebarWidth = 198.0f;
constexpr float kSidebarHeight = 772.0f;
constexpr float kContentX = 226.0f;

struct WindowPreset {
    int width = 0;
    int height = 0;
};

// 0 is automatic (largest stable preset that fits the desktop). The fixed
// presets cover both 16:10 and 16:9 without changing the 800-unit design
// height; the extra width is used by the responsive layout.
constexpr WindowPreset kWindowPresets[] = {
    {0, 0},
    {1280, 720},
    {1366, 768},
    {1600, 900},
    {1920, 1080},
    {1280, 800},
    {1440, 900},
    {1680, 1050},
    {1920, 1200},
    {2560, 1440},
};
constexpr int kWindowPresetCount =
    static_cast<int>(sizeof(kWindowPresets) / sizeof(kWindowPresets[0]));
static_assert(kWindowPresetCount == kMaxWindowPreset + 1,
              "window preset table and model limit must stay in sync");
constexpr int kWindowSideMargin = 16;
constexpr int kWindowTitleMargin = 48;
constexpr int kAutoMaxWidth = 2560;
constexpr int kAutoMaxHeight = 1440;

std::string windowPresetLabel(int index)
{
    if (index <= 0 || index >= kWindowPresetCount) {
        return "自动适配";
    }
    return std::to_string(kWindowPresets[index].width) + " × " +
           std::to_string(kWindowPresets[index].height);
}

std::string windowPresetAspectLabel(int index)
{
    if (index <= 0 || index >= kWindowPresetCount) {
        return "按屏幕";
    }
    const WindowPreset &preset = kWindowPresets[index];
    const int lhs = preset.width * 10;
    const int rhs = preset.height * 16;
    if (std::abs(lhs - rhs) <= 16) {
        return "16:10";
    }
    return "16:9";
}

std::string displayFileName(const std::string &path)
{
    const std::filesystem::path file = pathFromUtf8(path);
    std::string name = pathToUtf8(file.filename());
    if (name.empty()) {
        name = path;
    }
    if (utf8Length(name) > 48) {
        name = utf8Truncate(name, 45) + "...";
    }
    return name;
}

constexpr int kToneInfo = 0;
constexpr int kToneSuccess = 1;
constexpr int kToneWarning = 2;
constexpr int kToneError = 3;

void SDLCALL logOutput(void *userdata, int, SDL_LogPriority, const char *message)
{
    FILE *file = static_cast<FILE *>(userdata);
    if (file) {
        std::fprintf(file, "%s\n", message ? message : "");
        std::fflush(file);
    }
}

std::uint64_t splitMix64(std::uint64_t &state)
{
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

float easeOutCubic(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    const float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

float easeOutBack(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    const float c1 = 1.70158f;
    const float c3 = c1 + 1.0f;
    return 1.0f + c3 * std::pow(t - 1.0f, 3.0f) + c1 * std::pow(t - 1.0f, 2.0f);
}

SDL_Color accentColorFor(int index, bool dark)
{
    static const SDL_Color palette[] = {
        rgba(43, 124, 211), rgba(14, 159, 138), rgba(123, 97, 255),
        rgba(224, 133, 55), rgba(219, 90, 125),
    };
    SDL_Color color = palette[std::clamp(index, 0, 4)];
    if (dark) {
        color = lighten(color, 0.12f);
    }
    return color;
}

const char *accentName(int index)
{
    static const char *names[] = {"PCL 蓝", "青绿", "紫罗兰", "琥珀", "玫红"};
    return names[std::clamp(index, 0, 4)];
}

UITheme makeTheme(const Settings &settings)
{
    const bool dark = settings.theme == 1;
    const int panelAlpha =
        std::clamp(static_cast<int>(std::lround(settings.panelOpacity * 2.55f)), 120, 255);
    UITheme theme;
    theme.dark = dark;
    const SDL_Color accent = accentColorFor(settings.accent, dark);
    theme.accent = accent;
    theme.accentSoft = withAlpha(accent, dark ? 38 : 28);
    theme.accentText = rgba(255, 255, 255);
    theme.hover = dark ? rgba(255, 255, 255, 14) : rgba(15, 23, 42, 12);
    theme.divider = dark ? rgba(255, 255, 255, 14) : rgba(15, 23, 42, 16);
    theme.shadow = dark ? rgba(0, 0, 0, 110) : rgba(15, 23, 42, 38);
    theme.success = dark ? rgba(52, 211, 153) : rgba(22, 163, 74);
    theme.warning = dark ? rgba(251, 191, 36) : rgba(217, 119, 6);
    theme.danger = dark ? rgba(248, 113, 113) : rgba(225, 70, 78);
    if (dark) {
        theme.background = rgba(11, 15, 21);
        theme.panel = rgba(23, 28, 36, panelAlpha);
        theme.panelStrong = rgba(30, 37, 48, std::min(255, panelAlpha + 15));
        theme.panelBorder = rgba(55, 66, 82, 190);
        theme.text = rgba(232, 238, 246);
        theme.textSecondary = rgba(161, 174, 191);
        theme.textMuted = rgba(108, 122, 140);
        theme.input = rgba(17, 22, 29, std::min(255, panelAlpha + 18));
        theme.inputBorder = rgba(48, 59, 74, 220);
        theme.wallScrim = rgba(4, 7, 11, 78);
    } else {
        theme.background = rgba(238, 242, 247);
        theme.panel = rgba(255, 255, 255, panelAlpha);
        theme.panelStrong = rgba(255, 255, 255, std::min(255, panelAlpha + 15));
        theme.panelBorder = rgba(220, 228, 238, 235);
        theme.text = rgba(27, 38, 55);
        theme.textSecondary = rgba(93, 110, 132);
        theme.textMuted = rgba(139, 152, 170);
        theme.input = rgba(246, 248, 252, std::min(255, panelAlpha + 18));
        theme.inputBorder = rgba(222, 229, 238, 240);
        theme.wallScrim = rgba(255, 255, 255, 36);
    }
    return theme;
}

std::string currentTimestampForFile()
{
    const std::int64_t seconds = nowSeconds();
    std::string text = formatFullDateTime(seconds);
    for (char &c : text) {
        if (c == ':' || c == ' ') {
            c = '-';
        }
    }
    return text;
}

bool pathHasExtension(const std::string &path, std::initializer_list<const char *> extensions)
{
    std::string lower = toLowerAscii(path);
    for (const char *extension : extensions) {
        if (endsWith(lower, extension)) {
            return true;
        }
    }
    return false;
}

std::string withCsvExtension(std::string path)
{
    if (!pathHasExtension(path, {".csv"})) {
        path += ".csv";
    }
    return path;
}

std::string withTxtExtension(std::string path)
{
    if (!pathHasExtension(path, {".txt"})) {
        path += ".txt";
    }
    return path;
}

std::string normalizeMultilineText(std::string_view raw)
{
    std::string out;
    out.reserve(raw.size());
    size_t pos = 0;
    if (raw.size() >= 3 && static_cast<unsigned char>(raw[0]) == 0xEF &&
        static_cast<unsigned char>(raw[1]) == 0xBB &&
        static_cast<unsigned char>(raw[2]) == 0xBF) {
        pos = 3;
    }
    while (pos < raw.size()) {
        const unsigned char c = static_cast<unsigned char>(raw[pos++]);
        if (c == '\r') {
            if (pos < raw.size() && raw[pos] == '\n') {
                ++pos;
            }
            out.push_back('\n');
        } else if (c == '\0') {
            continue;
        } else if (c < 0x20 && c != '\n' && c != '\t') {
            continue;
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

bool isRosterHeaderToken(const std::string &name)
{
    const std::string lowered = toLowerAscii(trim(name));
    return lowered == "姓名" || lowered == "名字" || lowered == "name" ||
           lowered == "names";
}

bool isDisabledToken(const std::string &value)
{
    const std::string lowered = toLowerAscii(trim(value));
    return lowered == "否" || lowered == "0" || lowered == "false" ||
           lowered == "disabled" || lowered == "停用" || lowered == "禁用" ||
           lowered == "off";
}

std::vector<std::vector<std::string>> parseCsvRows(std::string_view text)
{
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> row;
    std::string field;
    bool inQuotes = false;
    std::size_t i = 0;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        i = 3;
    }
    while (i <= text.size()) {
        const bool atEnd = i == text.size();
        const char c = atEnd ? '\n' : text[i];
        if (inQuotes) {
            if (c == '"') {
                if (i + 1 < text.size() && text[i + 1] == '"') {
                    field.push_back('"');
                    i += 2;
                    continue;
                }
                inQuotes = false;
                ++i;
                continue;
            }
            if (!atEnd) {
                field.push_back(c);
                ++i;
                continue;
            }
        }
        if (!atEnd && c == '"' && trim(field).empty()) {
            inQuotes = true;
            ++i;
            continue;
        }
        if (atEnd || c == ',' || c == ';' || c == '\t' || c == '\n' || c == '\r') {
            row.push_back(trim(field));
            field.clear();
            if (atEnd || c == '\n' || c == '\r') {
                if (!row.empty() &&
                    !(row.size() == 1 && row.front().empty())) {
                    rows.push_back(row);
                }
                row.clear();
            }
            if (atEnd) {
                break;
            }
            if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') {
                i += 2;
            } else {
                ++i;
            }
            continue;
        }
        field.push_back(c);
        ++i;
    }
    return rows;
}

void drawVerticalGradient(SDL_Renderer *renderer, const Rect &rect, SDL_Color top,
                          SDL_Color bottom)
{
    if (!renderer || rect.w <= 0.0f || rect.h <= 0.0f) {
        return;
    }
    SDL_Vertex vertices[4]{};
    const SDL_FColor topColor{static_cast<float>(top.r) / 255.0f,
                              static_cast<float>(top.g) / 255.0f,
                              static_cast<float>(top.b) / 255.0f,
                              static_cast<float>(top.a) / 255.0f};
    const SDL_FColor bottomColor{static_cast<float>(bottom.r) / 255.0f,
                                 static_cast<float>(bottom.g) / 255.0f,
                                 static_cast<float>(bottom.b) / 255.0f,
                                 static_cast<float>(bottom.a) / 255.0f};
    vertices[0].position = SDL_FPoint{rect.x, rect.y};
    vertices[1].position = SDL_FPoint{rect.right(), rect.y};
    vertices[2].position = SDL_FPoint{rect.x, rect.bottom()};
    vertices[3].position = SDL_FPoint{rect.right(), rect.bottom()};
    vertices[0].color = topColor;
    vertices[1].color = topColor;
    vertices[2].color = bottomColor;
    vertices[3].color = bottomColor;
    const int indices[6] = {0, 1, 2, 2, 1, 3};
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(renderer, nullptr, vertices, 4, indices, 6);
}

} // namespace

// ---------------------------------------------------------------------------
// Entry point and launch options
// ---------------------------------------------------------------------------

LaunchOptions parseLaunchOptions(int argc, char **argv)
{
    LaunchOptions options;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i] ? argv[i] : "";
        auto takeValue = [&](std::string &target) {
            if (i + 1 < argc) {
                target = argv[++i] ? argv[i] : "";
            }
        };
        if (arg == "--data") {
            takeValue(options.dataDir);
        } else if (arg == "--capture") {
            takeValue(options.capturePath);
        } else if (arg == "--offscreen" || arg == "--headless") {
            options.offscreen = true;
        } else if (arg == "--demo") {
            options.demo = true;
        } else if (arg == "--page") {
            std::string value;
            takeValue(value);
            if (value == "draw") {
                options.page = 0;
            } else if (value == "records") {
                options.page = 1;
            } else if (value == "settings") {
                options.page = 2;
            }
        } else if (arg == "--tab") {
            std::string value;
            takeValue(value);
            if (value == "roster") {
                options.settingsTab = 0;
            } else if (value == "rules") {
                options.settingsTab = 1;
            } else if (value == "appearance") {
                options.settingsTab = 2;
            } else if (value == "about") {
                options.settingsTab = 3;
            } else if (value == "window") {
                options.settingsTab = 4;
            }
        } else if (arg == "--mode") {
            std::string value;
            takeValue(value);
            if (value == "simple") {
                options.mode = 0;
            } else if (value == "table") {
                options.mode = 1;
            } else if (value == "formula") {
                options.mode = 2;
            }
        } else if (arg == "--modal") {
            std::string value;
            takeValue(value);
            if (value == "table") {
                options.modal = 1;
            } else if (value == "formula") {
                options.modal = 2;
            } else if (value == "confirm") {
                options.modal = 3;
            } else if (value == "batch") {
                options.modal = 4;
            }
        } else if (arg == "--draw-selftest") {
            options.drawSelfTest = true;
        } else if (arg == "--window-size") {
            std::string value;
            takeValue(value);
            const auto x = value.find('x');
            if (x != std::string::npos) {
                try {
                    options.windowWidth = std::stoi(value.substr(0, x));
                    options.windowHeight = std::stoi(value.substr(x + 1));
                } catch (...) {
                    options.windowWidth = 0;
                    options.windowHeight = 0;
                }
            }
        } else if (arg == "--window-preset") {
            std::string value;
            takeValue(value);
            try {
                options.applyWindowPreset = std::stoi(value);
            } catch (...) {
                options.applyWindowPreset = -1;
            }
        } else if (arg == "--click") {
            std::string value;
            takeValue(value);
            const auto comma = value.find(',');
            if (comma != std::string::npos) {
                try {
                    options.clickX = std::stoi(value.substr(0, comma));
                    options.clickY = std::stoi(value.substr(comma + 1));
                } catch (...) {
                    options.clickX = -1;
                    options.clickY = -1;
                }
            }
        } else if (arg == "--drag") {
            std::string value;
            takeValue(value);
            int values[4] = {-1, -1, -1, -1};
            std::size_t start = 0;
            for (int i = 0; i < 4; ++i) {
                const std::size_t comma = value.find(',', start);
                const std::string part =
                    value.substr(start, comma == std::string::npos ? std::string::npos
                                                                   : comma - start);
                try {
                    values[i] = std::stoi(part);
                } catch (...) {
                    values[i] = -1;
                }
                if (comma == std::string::npos) {
                    break;
                }
                start = comma + 1;
            }
            options.dragX1 = values[0];
            options.dragY1 = values[1];
            options.dragX2 = values[2];
            options.dragY2 = values[3];
        }
    }
    return options;
}

int runApplication(const LaunchOptions &options)
{
    if (options.offscreen) {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    }
    SDL_SetHint(SDL_HINT_APP_NAME, "ClassPicker");
    SDL_SetHint(SDL_HINT_RENDER_VSYNC, "1");
    // Classroom touchscreens and interactive whiteboards: map touch/pen input
    // to the mouse path used by the UI, but do not synthesize touch from mouse.
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
#ifdef SDL_HINT_PEN_MOUSE_EVENTS
    SDL_SetHint(SDL_HINT_PEN_MOUSE_EVENTS, "1");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        const std::string message = std::string("SDL 初始化失败：\n") + SDL_GetError();
        std::fprintf(stderr, "%s\n", message.c_str());
        if (!options.offscreen) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "点名器", message.c_str(),
                                     nullptr);
        }
        return 1;
    }
    std::fprintf(stderr, "[init] SDL ready, video driver: %s\n",
                 SDL_GetCurrentVideoDriver());
    int result = 1;
    {
        App app;
        result = app.run(options);
    }
    SDL_Quit();
    return result;
}

// ---------------------------------------------------------------------------
// App lifecycle
// ---------------------------------------------------------------------------

App::App() = default;

App::~App()
{
    shutdown();
}

int App::run(const LaunchOptions &options)
{
    options_ = options;
    if (!initialize(options)) {
        const std::string message =
            startupError_.empty() ? "应用初始化失败。" : startupError_;
        std::fprintf(stderr, "[fatal] %s\n", message.c_str());
        if (!options.offscreen && options.capturePath.empty()) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "点名器", message.c_str(),
                                     nullptr);
        }
        shutdown();
        return 1;
    }

    if (options_.drawSelfTest) {
        const bool passed = runDrawSelfTest();
        dirty_ = false;
        shutdown();
        return passed ? 0 : 2;
    }

    lastTicks_ = SDL_GetTicksNS();
    startTime_ = static_cast<double>(lastTicks_) / 1.0e9;
    now_ = startTime_;
    while (running_) {
        const std::uint64_t ticks = SDL_GetTicksNS();
        now_ = static_cast<double>(ticks) / 1.0e9;
        double dt = static_cast<double>(ticks - lastTicks_) / 1.0e9;
        lastTicks_ = ticks;
        if (dt <= 0.0 || dt > 0.1) {
            dt = 1.0 / 60.0;
        }

        ui_.beginFrame(now_, dt);
        pollEvents();
        ++eventFrameCounter_;
        if (options_.clickX >= 0 && options_.clickY >= 0) {
            if (eventFrameCounter_ == 3) {
                ui_.onMouseMove(static_cast<float>(options_.clickX),
                                static_cast<float>(options_.clickY));
                ui_.onMouseDown(static_cast<float>(options_.clickX),
                                static_cast<float>(options_.clickY));
            } else if (eventFrameCounter_ == 4) {
                ui_.onMouseUp(static_cast<float>(options_.clickX),
                              static_cast<float>(options_.clickY));
            }
        }
        if (options_.dragX1 >= 0 && options_.dragY1 >= 0 &&
            options_.dragX2 >= 0 && options_.dragY2 >= 0) {
            if (eventFrameCounter_ == 3) {
                ui_.onMouseMove(static_cast<float>(options_.dragX1),
                                static_cast<float>(options_.dragY1));
                ui_.onMouseDown(static_cast<float>(options_.dragX1),
                                static_cast<float>(options_.dragY1));
            } else if (eventFrameCounter_ > 3 && eventFrameCounter_ <= 12) {
                const float t = static_cast<float>(eventFrameCounter_ - 3) / 9.0f;
                const float x = static_cast<float>(options_.dragX1) +
                                (static_cast<float>(options_.dragX2) -
                                 static_cast<float>(options_.dragX1)) *
                                    t;
                const float y = static_cast<float>(options_.dragY1) +
                                (static_cast<float>(options_.dragY2) -
                                 static_cast<float>(options_.dragY1)) *
                                    t;
                ui_.onMouseMove(x, y);
            } else if (eventFrameCounter_ == 13) {
                ui_.onMouseUp(static_cast<float>(options_.dragX2),
                              static_cast<float>(options_.dragY2));
            }
        }
        ui_.processFocusClick();
        update(dt);
        draw();

        if (!pendingScreenshotPath_.empty()) {
            const std::string path = pendingScreenshotPath_;
            pendingScreenshotPath_.clear();
            if (saveScreenshotTo(path)) {
                toast("截图已保存到 data/screenshots", kToneSuccess);
            } else {
                toast("截图保存失败：请检查数据目录写入权限或磁盘空间", kToneError);
            }
        }

        if (captureRequested_) {
            ++captureFrame_;
            if (captureFrame_ >= captureWaitFrames_) {
                if (!saveScreenshotTo(options_.capturePath)) {
                    SDL_Log("Failed to save capture: %s", SDL_GetError());
                }
                running_ = false;
            }
        }

        ui_.endFrame();
        if (ui_.takeValueCommitted()) {
            markDirty();
        }
        SDL_RenderPresent(renderer_);
        if (captureRequested_) {
            SDL_Delay(12);
        }
    }
    saveNow(false);
    return 0;
}

bool App::initialize(const LaunchOptions &options)
{
    const char *basePath = SDL_GetBasePath();
    const std::string baseDir = basePath ? basePath : "";
    assetDir_ = baseDir + "assets";

    std::filesystem::path dataDir;
    if (!options.dataDir.empty()) {
        dataDir = std::filesystem::absolute(pathFromUtf8(options.dataDir));
        std::string dirError;
        if (!ensureDirectory(dataDir, dirError) ||
            !directoryWritable(dataDir, dirError)) {
            startupError_ = "数据目录不可用（需要写入权限）：" + dirError + "\n" +
                            pathToUtf8(dataDir);
            return false;
        }
    } else {
        const std::filesystem::path portableDir = pathFromUtf8(baseDir + "data");
        std::string portableError;
        bool portableReady = ensureDirectory(portableDir, portableError);
        if (portableReady) {
            portableReady = directoryWritable(portableDir, portableError);
        }
        if (portableReady) {
            dataDir = portableDir;
        } else {
            std::fprintf(stderr, "[init] portable data dir unusable: %s (%s)\n",
                         pathToUtf8(portableDir).c_str(), portableError.c_str());
            std::vector<std::filesystem::path> fallbackCandidates;
            char *pref = SDL_GetPrefPath("ClassPicker", "ClassPicker");
            if (pref) {
                fallbackCandidates.push_back(pathFromUtf8(pref));
                SDL_free(pref);
            }
            if (const char *roaming = std::getenv("APPDATA")) {
                fallbackCandidates.push_back(pathFromUtf8(roaming) / "ClassPicker" /
                                             "ClassPicker");
            }
            if (const char *local = std::getenv("LOCALAPPDATA")) {
                fallbackCandidates.push_back(pathFromUtf8(local) / "ClassPicker" /
                                             "ClassPicker");
            }
            if (const char *profile = std::getenv("USERPROFILE")) {
                fallbackCandidates.push_back(pathFromUtf8(profile) / "ClassPickerData");
            }

            std::string fallbackError;
            for (const auto &candidate : fallbackCandidates) {
                std::string candidateError;
                std::fprintf(stderr, "[init] trying data fallback: %s\n",
                             pathToUtf8(candidate).c_str());
                if (ensureDirectory(candidate, candidateError) &&
                    directoryWritable(candidate, candidateError)) {
                    dataDir = candidate;
                    break;
                }
                fallbackError = candidateError;
                std::fprintf(stderr, "[init] data fallback failed: %s\n",
                             candidateError.c_str());
            }
            if (dataDir.empty()) {
                startupError_ = "无法创建可写的数据目录。\n程序目录：" +
                                pathToUtf8(portableDir) + "（" + portableError +
                                "）\n用户目录：" + fallbackError;
                return false;
            }
            startupNotice_ =
                "程序目录不可写，数据已自动保存到用户目录（设置 → 关于 可查看）";
            std::fprintf(stderr, "[init] fallback data dir: %s\n",
                         pathToUtf8(dataDir).c_str());

            // Preserve an existing portable roster/history when the program
            // folder itself is read-only (for example after installing under
            // Program Files). The source config is only read, never modified.
            std::error_code copyError;
            const std::filesystem::path portableConfig = portableDir / "config.json";
            const std::filesystem::path fallbackConfig = dataDir / "config.json";
            if (std::filesystem::exists(portableConfig, copyError) &&
                !std::filesystem::exists(fallbackConfig, copyError)) {
                std::filesystem::copy_file(portableConfig, fallbackConfig,
                                           std::filesystem::copy_options::none,
                                           copyError);
                if (copyError) {
                    std::fprintf(stderr, "[init] config migration failed: %s\n",
                                 copyError.message().c_str());
                    startupNotice_ += "；原配置无法迁移，已使用默认设置";
                    copyError.clear();
                } else {
                    // A read-only portable config must not make the migrated
                    // copy read-only as well, otherwise future saves fail.
                    std::filesystem::permissions(
                        fallbackConfig, std::filesystem::perms::owner_write,
                        std::filesystem::perm_options::add, copyError);
                    if (copyError) {
                        std::fprintf(stderr,
                                     "[init] cannot clear migrated config read-only flag: %s\n",
                                     copyError.message().c_str());
                        copyError.clear();
                    }
                    startupNotice_ += "，原名单和设置已迁移";
                }
            }
        }
    }
    dataDir_ = pathToUtf8(dataDir);
    configPath_ = pathToUtf8(dataDir / "config.json");
    logPath_ = pathToUtf8(dataDir / "app.log");
    std::string screenshotDirError;
    if (!ensureDirectory(dataDir / "screenshots", screenshotDirError)) {
        SDL_Log("Cannot create screenshots directory: %s", screenshotDirError.c_str());
    } else if (!directoryWritable(dataDir / "screenshots", screenshotDirError)) {
        SDL_Log("Screenshots directory is not writable: %s", screenshotDirError.c_str());
    }

    logFile_ = nullptr;
    FILE *logHandle = nullptr;
    const std::wstring logWide = pathFromUtf8(logPath_).wstring();
    _wfopen_s(&logHandle, logWide.c_str(), L"w");
    logFile_ = logHandle;
    if (logFile_) {
        SDL_SetLogOutputFunction(logOutput, logFile_);
        std::fprintf(logFile_, "ClassPicker starting\n");
        std::fprintf(logFile_, "Data directory: %s\n", dataDir_.c_str());
        std::fflush(logFile_);
    }
    std::fprintf(stderr, "[init] data dir: %s\n", dataDir_.c_str());

    loadOrCreateData();
    std::fprintf(stderr, "[init] data loaded: roster=%zu history=%zu\n",
                 data_.roster.size(), data_.history.size());
    try {
        createWindowAndRenderer();
    } catch (const std::exception &ex) {
        startupError_ = ex.what();
        return false;
    }
    std::fprintf(stderr, "[init] window/renderer ready\n");
    if (!window_ || !renderer_) {
        return false;
    }

    if (!ui_.init(window_, renderer_, assetDir_, startupError_)) {
        std::fprintf(stderr, "[init] UI init failed: %s\n", startupError_.c_str());
        return false;
    }
    std::fprintf(stderr, "[init] UI ready\n");

    data_.settings.windowW = std::max(1, data_.settings.windowW);
    data_.settings.windowH = std::max(1, data_.settings.windowH);
    applyLaunchOverrides();
    ensureFormulaValid();
    if (numberTable_.values.empty() || numberTable_.factor != data_.settings.randomFactor) {
        generateNumberTable(false);
    }
    ensureWallpaperReady();
    if (options_.applyWindowPreset >= 0) {
        // Development aid used by the screenshot automation to exercise the same
        // runtime resize path as Settings > Window.
        applyWindowResolution(options_.applyWindowPreset, true);
    }

    if (!options.capturePath.empty()) {
        captureRequested_ = true;
        captureFrame_ = 0;
        captureWaitFrames_ = (options.dragX1 >= 0 && options.dragY1 >= 0 &&
                              options.dragX2 >= 0 && options.dragY2 >= 0)
                                 ? 18
                                 : 6;
    }
    if (options.demo) {
        populateDemo();
    }
    if (!options.capturePath.empty() && options.modal != 0) {
        if (options.modal == 1) {
            page_ = 0;
            mode_ = 1;
            openTableModal();
        } else if (options.modal == 2) {
            page_ = 0;
            mode_ = 2;
            data_.settings.mode = 2;
            ensureFormulaValid();
            openFormulaEditor();
        } else if (options.modal == 3) {
            page_ = 2;
            settingsTab_ = 0;
            data_.settings.page = page_;
            data_.settings.settingsTab = settingsTab_;
            openConfirm(ConfirmAction::ClearHistory, "清空全部记录？",
                        "这会删除本地的所有抽取历史，但不会影响当前轮次的抽中状态。",
                        "清空记录", true);
        } else if (options.modal == 4) {
            page_ = 2;
            settingsTab_ = 0;
            data_.settings.page = page_;
            data_.settings.settingsTab = settingsTab_;
            openBatchPaste();
        }
    }

    if (options.capturePath.empty()) {
        if (!startupError_.empty()) {
            toast(startupError_, kToneError);
        }
        if (!startupNotice_.empty()) {
            toast(startupNotice_, kToneInfo);
        }
    }
    markDirty();
    saveNow(false);
    return true;
}

void App::loadOrCreateData()
{
    const std::filesystem::path configPath = pathFromUtf8(configPath_);
    std::error_code ec;
    const bool exists = std::filesystem::exists(configPath, ec);
    if (!exists) {
        data_ = makeDefaultData();
        firstRun_ = true;
        const std::string sampleNotice =
            "已载入示例名单，可在「设置 · 名单管理」中编辑";
        if (!startupNotice_.empty()) {
            startupNotice_ += "；";
        }
        startupNotice_ += sampleNotice;
        sanitizeData(data_);
        markDirty();
        return;
    }

    std::string error;
    if (loadData(configPath, data_, error)) {
        sanitizeData(data_);
        return;
    }

    data_ = makeDefaultData();
    startupError_ = "配置文件读取失败，已恢复默认设置：" + error;
    const std::string backup =
        configPath_ + ".bad-" + std::to_string(nowSeconds()) + ".json";
    std::filesystem::copy_file(configPath, pathFromUtf8(backup), ec);
    sanitizeData(data_);
    markDirty();
}

bool App::displayUsableBounds(SDL_Rect &usable) const
{
    SDL_DisplayID display = window_ ? SDL_GetDisplayForWindow(window_) : 0;
    if (display == 0) {
        display = SDL_GetPrimaryDisplay();
    }
    if (display == 0) {
        return false;
    }
    usable = SDL_Rect{0, 0, 0, 0};
    return SDL_GetDisplayUsableBounds(display, &usable) && usable.w > 0 && usable.h > 0;
}

bool App::windowPresetFits(int presetIndex, const SDL_Rect &usable) const
{
    if (presetIndex <= 0 || presetIndex >= kWindowPresetCount) {
        return false;
    }
    const WindowPreset &preset = kWindowPresets[presetIndex];
    return preset.width + kWindowSideMargin <= usable.w &&
           preset.height + kWindowTitleMargin <= usable.h;
}

int App::chooseAutoWindowPreset(const SDL_Rect &usable) const
{
    int best = 0;
    long long bestArea = 0;
    for (int i = 1; i < kWindowPresetCount; ++i) {
        const WindowPreset &preset = kWindowPresets[i];
        if (!windowPresetFits(i, usable)) {
            continue;
        }
        if (preset.width > kAutoMaxWidth || preset.height > kAutoMaxHeight) {
            continue;
        }
        const long long area =
            static_cast<long long>(preset.width) * static_cast<long long>(preset.height);
        if (area > bestArea) {
            bestArea = area;
            best = i;
        }
    }
    return best;
}

void App::resolveWindowSize(int presetIndex, int &width, int &height) const
{
    SDL_Rect usable{0, 0, 0, 0};
    const bool hasUsable = displayUsableBounds(usable);
    const int index = std::clamp(presetIndex, 0, kWindowPresetCount - 1);
    if (index > 0 && hasUsable && windowPresetFits(index, usable)) {
        width = kWindowPresets[index].width;
        height = kWindowPresets[index].height;
        return;
    }

    if (hasUsable) {
        const int autoPreset = chooseAutoWindowPreset(usable);
        if (autoPreset > 0) {
            width = kWindowPresets[autoPreset].width;
            height = kWindowPresets[autoPreset].height;
            return;
        }

        // No standard preset fits (for example a 1366x768 laptop with a visible
        // taskbar). Fall back to a fixed 16:10 window that leaves room for the
        // native title bar, so the window never ends up partly off-screen.
        const int maxW = std::max(640, usable.w - 48);
        const int maxH = std::max(400, usable.h - 64);
        width = std::min(maxW, static_cast<int>(std::lround(maxH * 1.6f)));
        height = static_cast<int>(std::lround(width / 1.6f));
        if (height > maxH) {
            height = maxH;
            width = static_cast<int>(std::lround(height * 1.6f));
        }
        width = std::clamp(width, 640, 3840);
        height = std::clamp(height, 400, 2400);
        return;
    }

    width = 1280;
    height = 800;
}

void App::updateLogicalPresentation()
{
    if (!renderer_ || !window_) {
        return;
    }
    int width = 0;
    int height = 0;
    SDL_GetWindowSize(window_, &width, &height);
    if (width <= 0 || height <= 0) {
        return;
    }
    const int logicalWidth = std::clamp(
        static_cast<int>(std::lround(800.0 * static_cast<double>(width) / height)),
        1100, 1700);
    canvasWidth_ = static_cast<float>(logicalWidth);
    if (!SDL_SetRenderLogicalPresentation(renderer_, logicalWidth,
                                          static_cast<int>(kCanvasHeight),
                                          SDL_LOGICAL_PRESENTATION_LETTERBOX)) {
        SDL_Log("Failed to set logical presentation: %s", SDL_GetError());
    }
    SDL_Log("Window %dx%d, logical canvas %dx800, preset=%d", width, height,
            logicalWidth, data_.settings.windowPreset);
}

void App::centerWindow()
{
    if (window_ && !options_.offscreen && options_.capturePath.empty()) {
        SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED,
                              SDL_WINDOWPOS_CENTERED);
    }
}

void App::createWindowAndRenderer()
{
    int width = 1280;
    int height = 800;
    const bool debugSize = options_.windowWidth >= 640 && options_.windowHeight >= 400;
    if (debugSize) {
        width = options_.windowWidth;
        height = options_.windowHeight;
    } else if (options_.offscreen) {
        width = 1280;
        height = 800;
    } else {
        int preset = std::clamp(data_.settings.windowPreset, 0, kWindowPresetCount - 1);
        SDL_Rect usable{0, 0, 0, 0};
        const bool hasUsable = displayUsableBounds(usable);
        if (preset > 0 && (!hasUsable || !windowPresetFits(preset, usable))) {
            preset = 0;
            const std::string notice = "原窗口分辨率超出当前屏幕，已改为自动适配";
            if (!startupNotice_.empty()) {
                startupNotice_ += "；";
            }
            startupNotice_ += notice;
        }
        data_.settings.windowPreset = preset;
        resolveWindowSize(preset, width, height);
    }

    width = std::clamp(width, 640, 3840);
    height = std::clamp(height, 400, 2400);

    SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (!options_.capturePath.empty() || options_.offscreen) {
        flags |= SDL_WINDOW_HIDDEN;
    }
    window_ = SDL_CreateWindow("点名器 · Class Picker", width, height, flags);
    if (!window_) {
        throw std::runtime_error(std::string("创建窗口失败：") + SDL_GetError());
    }
    // The window is intentionally fixed. Resolution changes are done through
    // Settings > Window and are applied programmatically.
    SDL_SetWindowResizable(window_, false);
    centerWindow();

    renderer_ = SDL_CreateRenderer(window_, nullptr);
    if (!renderer_) {
        renderer_ = SDL_CreateRenderer(window_, "software");
    }
    if (!renderer_) {
        throw std::runtime_error(std::string("创建渲染器失败：") + SDL_GetError());
    }
    SDL_SetRenderVSync(renderer_, 1);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);

    int actualW = 0;
    int actualH = 0;
    SDL_GetWindowSize(window_, &actualW, &actualH);
    if (!debugSize) {
        data_.settings.windowW = actualW;
        data_.settings.windowH = actualH;
    }
    updateLogicalPresentation();
    SDL_Log("Window fixed size: %dx%d, resizable=%d", actualW, actualH,
            (SDL_GetWindowFlags(window_) & SDL_WINDOW_RESIZABLE) != 0);
    SDL_Log("Renderer: %s", SDL_GetRendererName(renderer_));

    // A tiny generated icon keeps the application recognizable in the taskbar.
    SDL_Surface *icon = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_ARGB8888);
    if (icon) {
        const SDL_PixelFormatDetails *details = SDL_GetPixelFormatDetails(icon->format);
        const SDL_Color accent = accentColorFor(data_.settings.accent, false);
        for (int y = 0; y < 64; ++y) {
            auto *row = static_cast<Uint32 *>(static_cast<void *>(
                static_cast<Uint8 *>(icon->pixels) + y * icon->pitch));
            for (int x = 0; x < 64; ++x) {
                const int dx = x - 32;
                const int dy = y - 32;
                const bool inCircle = dx * dx + dy * dy <= 15 * 15;
                const SDL_Color color = inCircle ? rgba(255, 255, 255)
                                                 : withAlpha(accent, 255);
                row[x] = SDL_MapRGBA(details, nullptr, color.r, color.g, color.b, 255);
            }
        }
        SDL_SetWindowIcon(window_, icon);
        SDL_DestroySurface(icon);
    }
}

void App::applyWindowResolution(int presetIndex, bool startup)
{
    if (!window_ || !renderer_) {
        return;
    }
    int target = std::clamp(presetIndex, 0, kWindowPresetCount - 1);
    SDL_Rect usable{0, 0, 0, 0};
    const bool hasUsable = displayUsableBounds(usable);
    if (target > 0 && (!hasUsable || !windowPresetFits(target, usable))) {
        if (!startup) {
            toast("该分辨率超出当前屏幕可用区域，已保持自动适配", kToneWarning);
        }
        target = 0;
    }

    int width = 0;
    int height = 0;
    resolveWindowSize(target, width, height);
    width = std::clamp(width, 640, 3840);
    height = std::clamp(height, 400, 2400);

    ui_.clearFocus(true);
    if (ui_.takeValueCommitted()) {
        markDirty();
    }
    if (!SDL_SetWindowSize(window_, width, height)) {
        if (!startup) {
            toast(std::string("无法切换窗口分辨率：") + SDL_GetError(), kToneError);
        }
        return;
    }
    centerWindow();

    int actualW = 0;
    int actualH = 0;
    SDL_GetWindowSize(window_, &actualW, &actualH);
    data_.settings.windowPreset = target;
    data_.settings.windowW = actualW;
    data_.settings.windowH = actualH;
    updateLogicalPresentation();
    if (!startup) {
        markDirty();
        saveNow(false);
        const std::string label =
            target > 0 ? windowPresetLabel(target) : "自动适配";
        toast("窗口已固定为 " + std::to_string(actualW) + " × " +
                  std::to_string(actualH) + "（" + label + "）",
              kToneSuccess);
    }
}

float App::contentRight() const
{
    return canvasWidth_ - 14.0f;
}

float App::contentWidth() const
{
    return contentRight() - kContentX;
}

float App::rightColumnWidth() const
{
    return std::clamp(contentWidth() * 0.305f, 300.0f, 380.0f);
}

Rect App::drawHeroRect() const
{
    const float leftWidth = contentWidth() - rightColumnWidth() - 12.0f;
    return Rect{kContentX, 100.0f, leftWidth, 432.0f};
}

Rect App::drawStageRect() const
{
    const Rect hero = drawHeroRect();
    return Rect{hero.x + 18.0f, hero.y + 68.0f, hero.w - 36.0f, 276.0f};
}

void App::applyLaunchOverrides()
{
    page_ = std::clamp(data_.settings.page, 0, 2);
    settingsTab_ = std::clamp(data_.settings.settingsTab, 0, 4);
    mode_ = std::clamp(data_.settings.mode, 0, 2);
    if (options_.page >= 0) {
        page_ = std::clamp(options_.page, 0, 2);
    }
    if (options_.settingsTab >= 0) {
        settingsTab_ = std::clamp(options_.settingsTab, 0, 4);
    }
    if (options_.mode >= 0) {
        mode_ = std::clamp(options_.mode, 0, 2);
    }
    data_.settings.page = page_;
    data_.settings.settingsTab = settingsTab_;
    data_.settings.mode = mode_;
    page_ = std::clamp(page_, 0, 2);
    mode_ = std::clamp(mode_, 0, 2);
    modal_ = ModalState{};
}

void App::populateDemo()
{
    if (data_.roster.empty()) {
        return;
    }
    auto addSynthetic = [&](int mode, int count, double ago, int deltaMinutes) {
        HistoryEntry entry;
        entry.time = nowSeconds() - static_cast<std::int64_t>(ago);
        entry.round = data_.round.number;
        entry.mode = mode;
        for (int i = 0; i < count && i < static_cast<int>(data_.roster.size()); ++i) {
            const int index = (deltaMinutes + i * 3) % static_cast<int>(data_.roster.size());
            const std::string &name = data_.roster[static_cast<std::size_t>(index)].name;
            if (std::find(entry.names.begin(), entry.names.end(), name) == entry.names.end()) {
                entry.names.push_back(name);
            }
        }
        if (mode == 1) {
            entry.detail = "号码 " + std::to_string(12 + deltaMinutes % 70) + " · " +
                           std::to_string(34 + deltaMinutes % 50);
        } else if (mode == 2) {
            entry.detail = "公式种子 " + std::to_string(182901 + deltaMinutes);
        } else {
            entry.detail = "手动暂停";
        }
        if (!entry.names.empty()) {
            appendHistory(data_, entry);
        }
    };

    if (page_ == 1) {
        addSynthetic(0, 1, 300.0, 2);
        addSynthetic(1, 4, 900.0, 5);
        addSynthetic(2, 3, 1800.0, 8);
        addSynthetic(1, 2, 4000.0, 11);
        addSynthetic(0, 1, 8000.0, 14);
        dirty_ = true;
        return;
    }
    if (page_ != 0) {
        return;
    }

    data_.round.picked.clear();
    addSynthetic(mode_, mode_ == 0 ? 1 : 3, 600.0, 3);
    addSynthetic((mode_ + 1) % 3, 3, 1500.0, 7);

    int count = mode_ == 0 ? 1 : std::clamp(data_.settings.drawCount, 1, 6);
    DrawResult result;
    result.valid = true;
    result.mode = mode_;
    result.round = data_.round.number;
    result.revealTime = now_ - 20.0;
    for (const auto &person : data_.roster) {
        if (static_cast<int>(result.names.size()) >= count) {
            break;
        }
        if (data_.round.picked.count(person.id) != 0) {
            continue;
        }
        result.personIds.push_back(person.id);
        result.names.push_back(person.name);
    }
    if (!result.names.empty()) {
        if (data_.settings.roundLimitEnabled) {
            for (int id : result.personIds) {
                data_.round.picked.insert(id);
            }
        }
        HistoryEntry entry;
        entry.time = nowSeconds();
        entry.round = data_.round.number;
        entry.mode = mode_;
        entry.names = result.names;
        entry.detail = mode_ == 0 ? "手动暂停" : (mode_ == 1 ? "号码表演示" : "公式演示");
        appendHistory(data_, entry);
        lastResult_ = result;
    }
    dirty_ = true;
}

void App::shutdown()
{
    if (renderer_ && window_) {
        if (modal_.kind == ModalKind::BatchPaste) {
            closeBatchPaste();
        }
        ui_.clearFocus(true);
        if (ui_.takeValueCommitted()) {
            dirty_ = true;
        }
        saveNow(false);
    }
    destroyWallpapers();
    ui_.shutdown();
    if (renderer_) {
        SDL_DestroyRenderer(renderer_);
        renderer_ = nullptr;
    }
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    if (logFile_) {
        SDL_Log("ClassPicker shutdown");
        SDL_SetLogOutputFunction(nullptr, nullptr);
        std::fclose(logFile_);
        logFile_ = nullptr;
    }
}

bool App::runDrawSelfTest()
{
    int failures = 0;
    const auto check = [&](bool condition, const std::string &label) {
        std::fprintf(stderr, "[draw-test] %s %s\n", condition ? "ok" : "FAIL",
                     label.c_str());
        if (!condition) {
            ++failures;
        }
    };

    const AppData original = data_;
    const auto reset = [&](int count, bool limit, int maxPicks, int drawCount,
                           bool allowRepeat) {
        data_ = makeDefaultData();
        data_.roster.clear();
        static const char *testNames[] = {"甲同学", "乙同学", "丙同学", "丁同学",
                                          "戊同学", "己同学", "庚同学", "辛同学"};
        for (int i = 0; i < count; ++i) {
            data_.roster.push_back(Person{i + 1, testNames[i], true});
        }
        data_.nextPersonId = count + 1;
        data_.settings.roundLimitEnabled = limit;
        data_.settings.maxPicksPerRound = maxPicks;
        data_.settings.drawCount = drawCount;
        data_.settings.allowRepeat = allowRepeat;
        data_.history.clear();
        data_.round = RoundState{};
        data_.round.number = 1;
        data_.round.startedAt = nowSeconds();
        lastResult_ = DrawResult{};
        confetti_.clear();
        numberTable_.values.clear();
        generateNumberTable(false);
        ensureFormulaValid();
    };
    const auto uniqueNames = [&](const DrawResult &result) {
        std::set<std::string> unique(result.names.begin(), result.names.end());
        return unique.size() == result.names.size();
    };

    // Round limit + count cap: 5 active people, max 2 this round, request 4.
    reset(5, true, 2, 4, true);
    mode_ = 1;
    performMultiDraw();
    check(lastResult_.valid && lastResult_.names.size() == 2,
          "table draw caps at remaining round slots");
    check(uniqueNames(lastResult_), "table draw is unique while round limit is on");
    check(data_.round.picked.size() == 2 && isRoundComplete(data_),
          "table draw records two unique picks and completes the round");
    const int firstRound = data_.round.number;
    performMultiDraw();
    check(data_.round.number == firstRound + 1,
          "subsequent table draw starts a fresh round");
    check(lastResult_.valid && lastResult_.names.size() == 2,
          "fresh round table draw uses the full cap");

    // Formula mode.
    reset(6, true, 3, 3, false);
    mode_ = 2;
    data_.settings.formulaPreset = 0;
    ensureFormulaValid();
    performMultiDraw();
    check(lastResult_.valid && lastResult_.names.size() == 3,
          "formula draw returns the requested three people");
    check(uniqueNames(lastResult_), "formula draw is unique without repeat");
    check(data_.round.picked.size() == 3 && isRoundComplete(data_),
          "formula draw respects the round limit");

    // Disabled members are excluded and the round goal follows active members.
    reset(5, true, 10, 5, false);
    data_.roster[2].enabled = false;
    mode_ = 1;
    performMultiDraw();
    check(lastResult_.valid && lastResult_.names.size() == 4,
          "disabled members are excluded from a draw");
    check(std::find(lastResult_.names.begin(), lastResult_.names.end(),
                    "丙同学") == lastResult_.names.end(),
          "disabled member is never selected");
    check(isRoundComplete(data_), "round completes after all enabled members are drawn");

    // All members disabled: no crash, no result.
    reset(4, true, 3, 2, false);
    for (auto &person : data_.roster) {
        person.enabled = false;
    }
    mode_ = 2;
    ensureFormulaValid();
    performMultiDraw();
    check(!lastResult_.valid, "all-disabled roster refuses to draw");

    // No round limit, repeat allowed: count is not clamped by roster size.
    reset(3, false, 2, 7, true);
    mode_ = 1;
    performMultiDraw();
    check(lastResult_.valid && lastResult_.names.size() == 7,
          "repeat mode returns the requested count beyond roster size");
    check(data_.round.picked.empty(),
          "round picks are not tracked when round limit is off");

    // Simple mode: manual stop records one person and advances rounds correctly.
    reset(5, true, 2, 1, false);
    mode_ = 0;
    startRolling();
    check(rolling_.rolling && !rolling_.currentName.empty(),
          "simple mode starts rolling with a current name");
    stopRolling();
    check(lastResult_.valid && lastResult_.names.size() == 1,
          "simple mode stop records one person");
    check(data_.round.picked.size() == 1, "simple mode adds the pick to the round");
    startRolling();
    stopRolling();
    check(data_.round.picked.size() == 2 && isRoundComplete(data_),
          "simple mode completes the round at the configured cap");
    const int simpleRound = data_.round.number;
    startRolling();
    check(data_.round.number == simpleRound + 1,
          "simple mode starts a new round when the previous round is complete");
    cancelRolling();

    // Roster imports: plain text, CSV with enabled state, and batch modal names.
    data_.roster.clear();
    data_.nextPersonId = 1;
    data_.round.picked.clear();
    importNamesFromText("姓名\n张三\n李四\n王五");
    check(data_.roster.size() == 3, "TXT import adds three names");
    importNamesFromText("序号,姓名,启用\n1,赵六,是\n2,钱七,否");
    check(data_.roster.size() == 5, "CSV import adds two more names");
    const Person *disabled = findPersonByName(data_, "钱七");
    check(disabled != nullptr && !disabled->enabled,
          "CSV import preserves disabled state");
    batchPasteBuffer_ = "孙八\n周九\n吴十\n";
    importBatchPaste();
    check(data_.roster.size() == 8, "batch paste import adds three names");
    check(enabledRosterCount(data_) == 7, "batch paste import defaults to enabled");

    data_ = original;
    lastResult_ = DrawResult{};
    confetti_.clear();
    return failures == 0;
}

// ---------------------------------------------------------------------------
// Events and update
// ---------------------------------------------------------------------------

void App::pollEvents()
{
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
        case SDL_EVENT_QUIT:
            running_ = false;
            break;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            running_ = false;
            break;
        case SDL_EVENT_MOUSE_MOTION:
            SDL_ConvertEventToRenderCoordinates(renderer_, &event);
            ui_.onMouseMove(event.motion.x, event.motion.y);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            SDL_ConvertEventToRenderCoordinates(renderer_, &event);
            if (event.button.button == SDL_BUTTON_LEFT) {
                ui_.onMouseDown(event.button.x, event.button.y);
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            SDL_ConvertEventToRenderCoordinates(renderer_, &event);
            if (event.button.button == SDL_BUTTON_LEFT) {
                ui_.onMouseUp(event.button.x, event.button.y);
            }
            break;
        case SDL_EVENT_MOUSE_WHEEL: {
            float x = event.wheel.mouse_x;
            float y = event.wheel.mouse_y;
            SDL_RenderCoordinatesFromWindow(renderer_, x, y, &x, &y);
            ui_.onMouseMove(x, y);
            ui_.onWheel(event.wheel.y);
            break;
        }
        case SDL_EVENT_KEY_DOWN:
            if (modal_.kind == ModalKind::BatchPaste) {
                if (event.key.key == SDLK_ESCAPE) {
                    closeBatchPaste();
                } else {
                    handleBatchPasteKey(event.key);
                }
                break;
            }
            if (event.key.repeat && event.key.key == SDLK_SPACE) {
                break;
            }
            if (modal_.kind != ModalKind::None && event.key.key == SDLK_ESCAPE) {
                ui_.clearFocus(false);
                modal_ = ModalState{};
                break;
            }
            if (modal_.kind == ModalKind::Confirm &&
                (event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER)) {
                performConfirmAction();
                break;
            }
            if (ui_.handleKeyDown(event.key)) {
                break;
            }
            if (event.key.key == SDLK_F12) {
                pendingScreenshotPath_ =
                    dataDir_ + "/screenshots/点名_" + currentTimestampForFile() + ".png";
                break;
            }
            if (event.key.key == SDLK_F1 && !ui_.hasTextFocus() &&
                modal_.kind == ModalKind::None) {
                page_ = 2;
                settingsTab_ = 3;
                data_.settings.page = page_;
                data_.settings.settingsTab = settingsTab_;
                markDirty();
                break;
            }
            if (ui_.hasTextFocus() || modal_.kind != ModalKind::None) {
                break;
            }
            if (event.key.key == SDLK_SPACE) {
                if (page_ == 0) {
                    if (mode_ == 0) {
                        if (rolling_.rolling) {
                            stopRolling();
                        } else {
                            startRolling();
                        }
                    } else {
                        performMultiDraw();
                    }
                }
            } else if (event.key.key == SDLK_1 || event.key.key == SDLK_2 ||
                       event.key.key == SDLK_3) {
                if (page_ == 0) {
                    switchMode(event.key.key == SDLK_1 ? 0
                                                       : (event.key.key == SDLK_2 ? 1 : 2));
                }
            } else if (event.key.key == SDLK_ESCAPE) {
                if (rolling_.rolling) {
                    cancelRolling();
                    toast("已取消本次滚动", kToneInfo);
                }
            }
            break;
        case SDL_EVENT_TEXT_INPUT:
            if (modal_.kind == ModalKind::BatchPaste) {
                insertBatchPasteText(event.text.text);
            } else if (ui_.hasTextFocus()) {
                ui_.handleTextInput(event.text.text);
            }
            break;
        case SDL_EVENT_TEXT_EDITING:
            if (modal_.kind == ModalKind::BatchPaste) {
                batchPasteComposition_ = event.edit.text ? event.edit.text : "";
            } else if (ui_.hasTextFocus()) {
                ui_.handleTextEditing(event.edit.text);
            }
            break;
        case SDL_EVENT_DROP_FILE:
            if (modal_.kind != ModalKind::None) {
                break;
            }
            if (event.drop.data) {
                const std::string path = event.drop.data;
                if (isImagePath(path)) {
                    setCustomWallpaper(path, true);
                } else if (pathHasExtension(path, {".txt", ".csv", ".md"})) {
                    std::string text;
                    std::string error;
                    if (readTextFile(pathFromUtf8(path), text, error)) {
                        std::string decoded;
                        if (decodeTextBytes(text, decoded)) {
                            text = std::move(decoded);
                        }
                        importNamesFromText(text);
                    } else {
                        SDL_Log("Dropped roster file failed: %s (%s)", path.c_str(),
                                error.c_str());
                        toast("无法读取「" + displayFileName(path) +
                                  "」：没有读取权限或文件正被占用。请关闭占用程序，或先复制到「文档」再试",
                              kToneError);
                    }
                } else {
                    toast("不支持这种文件，请拖入图片或 TXT / CSV 名单", kToneWarning);
                }
            }
            break;
        case SDL_EVENT_WINDOW_RESIZED: {
            int width = 0;
            int height = 0;
            SDL_GetWindowSize(window_, &width, &height);
            if (width > 0 && height > 0) {
                data_.settings.windowW = width;
                data_.settings.windowH = height;
                updateLogicalPresentation();
                if (!options_.offscreen && options_.capturePath.empty()) {
                    markDirty();
                }
            }
            break;
        }
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            break;
        default:
            break;
        }
    }
}

void App::update(double dt)
{
    if (rolling_.rolling) {
        if (rolling_.ids.empty()) {
            cancelRolling();
        } else if (now_ >= rolling_.nextTick) {
            rolling_.previousName = rolling_.currentName;
            rolling_.index = (rolling_.index + 1) % static_cast<int>(rolling_.ids.size());
            rolling_.animStart = now_;
            const Person *person =
                findPersonById(data_, rolling_.ids[static_cast<std::size_t>(rolling_.index)]);
            rolling_.currentName = person ? person->name : "";
            const double base = drawIntervalMs() / 1000.0;
            std::uint64_t state = rngState_ ^ static_cast<std::uint64_t>(now_ * 1000.0);
            const std::uint64_t mix = splitMix64(state);
            const double variance = 0.85 + static_cast<double>(mix % 30) / 100.0;
            rolling_.nextTick = now_ + base * variance;
            rngState_ = state;
        }
    }
    updateConfetti(dt);

    for (auto it = toasts_.begin(); it != toasts_.end();) {
        if (now_ - it->createdAt > it->duration + 0.35) {
            it = toasts_.erase(it);
        } else {
            ++it;
        }
    }

    processFileResults();
    if (dirty_ && now_ >= saveAt_) {
        saveNow(true);
    }
    if (!options_.capturePath.empty()) {
        // Keep animations deterministic while screenshots are collected.
    }
}

std::string App::currentFormulaExpression() const
{
    if (data_.settings.formulaPreset >= 0 && data_.settings.formulaPreset <= 2) {
        return Formula::presetExpression(data_.settings.formulaPreset);
    }
    return data_.settings.customFormula;
}

bool App::ensureFormulaValid()
{
    const std::string expression = currentFormulaExpression();
    if (expression == compiledFormulaExpression_ && activeFormula_.valid()) {
        return true;
    }
    std::string error;
    if (!activeFormula_.compile(expression, error)) {
        formulaError_ = error;
        compiledFormulaExpression_ = expression;
        return false;
    }
    formulaError_.clear();
    compiledFormulaExpression_ = expression;
    return true;
}

int App::drawIntervalMs() const
{
    static const int intervals[] = {160, 85, 45};
    return intervals[std::clamp(data_.settings.simpleSpeed, 0, 2)];
}

void App::markDirty()
{
    dirty_ = true;
    saveAt_ = now_ + 0.7;
}

void App::saveNow(bool notifyOnError)
{
    if (!dirty_) {
        return;
    }
    std::string error;
    if (!saveData(pathFromUtf8(configPath_), data_, error)) {
        if (notifyOnError && !saveErrorShown_) {
            saveErrorShown_ = true;
            toast("保存设置失败：" + error + "。请检查数据目录写入权限。", kToneError);
        }
        SDL_Log("Save failed: %s", error.c_str());
        return;
    }
    dirty_ = false;
    saveErrorShown_ = false;
}

void App::toast(std::string text, int tone)
{
    if (text.empty()) {
        return;
    }
    Toast item;
    item.text = std::move(text);
    item.tone = tone;
    item.createdAt = now_;
    item.duration = tone == kToneError ? 4.0 : 3.0;
    toasts_.push_back(std::move(item));
    if (toasts_.size() > 3) {
        toasts_.erase(toasts_.begin());
    }
}

float App::scrollValue(const std::string &key) const
{
    auto it = scrolls_.find(key);
    return it == scrolls_.end() ? 0.0f : it->second;
}

void App::setScrollValue(const std::string &key, float value)
{
    scrolls_[key] = value;
}

void App::clampScroll(const std::string &key, float contentHeight, float viewHeight)
{
    const float maxScroll = std::max(0.0f, contentHeight - viewHeight);
    scrolls_[key] = std::clamp(scrolls_[key], 0.0f, maxScroll);
}

void App::handleListDragScroll(const std::string &key, const Rect &viewport,
                               float contentHeight, float excludeRight)
{
    if (modal_.kind != ModalKind::None || contentHeight <= viewport.h + 1.0f) {
        if (dragScroll_.active && dragScroll_.key == key) {
            dragScroll_ = DragScrollState{};
        }
        return;
    }

    const float mx = ui_.mouseX();
    const float my = ui_.mouseY();
    if (!dragScroll_.active && ui_.mousePressed() && viewport.contains(mx, my) &&
        mx <= viewport.right() - excludeRight) {
        dragScroll_.active = true;
        dragScroll_.scrolling = false;
        dragScroll_.key = key;
        dragScroll_.startX = mx;
        dragScroll_.startY = my;
        dragScroll_.lastY = my;
        dragScroll_.total = 0.0f;
    }

    if (!dragScroll_.active || dragScroll_.key != key) {
        return;
    }
    if (!ui_.mouseDown()) {
        dragScroll_ = DragScrollState{};
        return;
    }

    const float dy = my - dragScroll_.lastY;
    dragScroll_.lastY = my;
    dragScroll_.total += dy;
    if (!dragScroll_.scrolling && std::fabs(dragScroll_.total) > 7.0f) {
        dragScroll_.scrolling = true;
    }
    if (dragScroll_.scrolling) {
        // Natural touch direction: dragging up moves further down the list.
        scrolls_[key] -= dy;
        clampScroll(key, contentHeight, viewport.h);
    }
}

std::vector<const HistoryEntry *> App::filteredHistory() const
{
    std::vector<const HistoryEntry *> entries;
    entries.reserve(data_.history.size());
    for (auto it = data_.history.rbegin(); it != data_.history.rend(); ++it) {
        if (historyFilter_ >= 0 && it->mode != historyFilter_) {
            continue;
        }
        entries.push_back(&*it);
    }
    return entries;
}

std::string App::currentPageTitle() const
{
    switch (page_) {
    case 1:
        return "抽取记录";
    case 2:
        return "设置";
    default:
        return "课堂点名";
    }
}

std::string App::currentPageSubtitle() const
{
    switch (page_) {
    case 1:
        return "每一次结果都会保存在本地";
    case 2:
        return "名单、轮次与外观都可以在这里调整";
    default:
        return "把每一次被点到的机会，都交给随机";
    }
}

std::string App::dataPathText() const
{
    return dataDir_;
}

bool App::isImagePath(const std::string &path) const
{
    return pathHasExtension(path, {".png", ".jpg", ".jpeg", ".bmp", ".webp", ".gif"});
}

// ---------------------------------------------------------------------------
// Scrolling helpers
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Drawing: background, sidebar, header
// ---------------------------------------------------------------------------

void App::draw()
{
    modalOpenedThisFrame_ = false;
    const UITheme theme = makeTheme(data_.settings);
    ui_.setTheme(theme);
    SDL_SetRenderDrawColor(renderer_, theme.background.r, theme.background.g,
                           theme.background.b, theme.background.a);
    SDL_RenderClear(renderer_);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    ensureWallpaperReady();
    drawBackground();

    const bool modalOpen = modal_.kind != ModalKind::None;
    ui_.setInputBlocked(modalOpen);
    drawSidebar();
    drawHeader();
    switch (page_) {
    case 1:
        drawRecordsPage();
        break;
    case 2:
        drawSettingsPage();
        break;
    default:
        drawDrawPage();
        break;
    }

    ui_.setInputBlocked(false);
    if (modal_.kind != ModalKind::None) {
        drawModal();
    }
    drawToasts();
    ui_.setInputBlocked(false);
}

void App::drawBackground()
{
    const SDL_Color base = ui_.theme().background;
    (void)base;
    SDL_Texture *wallpaper = nullptr;
    float opacity = 1.0f;
    if (data_.settings.wallpaper >= 0 && data_.settings.wallpaper <= 3) {
        wallpaper = getBuiltinWallpaper(data_.settings.wallpaper);
    } else if (data_.settings.wallpaper == 4) {
        wallpaper = customWallpaperTexture_;
    }
    if (wallpaper) {
        opacity = static_cast<float>(std::clamp(data_.settings.wallpaperOpacity, 20, 100)) /
                  100.0f;
        ui_.texture(wallpaper, Rect{0.0f, 0.0f, canvasWidth_, kCanvasHeight},
                    rgba(255, 255, 255), opacity, true);
    }
    ui_.fill(Rect{0.0f, 0.0f, canvasWidth_, kCanvasHeight}, ui_.theme().wallScrim);

    // A soft top veil keeps the page title readable on any custom wallpaper.
    const SDL_Color veil = ui_.theme().dark ? rgba(5, 8, 12) : rgba(255, 255, 255);
    drawVerticalGradient(ui_.renderer(), Rect{0.0f, 0.0f, canvasWidth_, 150.0f},
                         withAlpha(veil, ui_.theme().dark ? 218 : 205),
                         withAlpha(veil, 0));
}

void App::drawSidebar()
{
    const UITheme &theme = ui_.theme();
    const Rect sidebar{kSidebarX, kSidebarY, kSidebarWidth, kSidebarHeight};
    ui_.card(sidebar, 16.0f, true, 0.98f);

    const Rect logoRect{30.0f, 28.0f, 42.0f, 42.0f};
    ui_.roundRect(logoRect, 12.0f, theme.accent);
    ui_.circle(logoRect.x + 12.0f, logoRect.y + 11.0f, 26.0f,
               withAlpha(rgba(255, 255, 255), 20));
    ui_.roundRectOutline(logoRect, 12.0f, withAlpha(rgba(255, 255, 255), 45), 1.0f);
    ui_.text("点", logoRect, 22, rgba(255, 255, 255), TextAlign::Center,
             VAlign::Middle, true, false, 1.0f, false);
    ui_.text("点名器", Rect{82.0f, 33.0f, 116.0f, 22.0f}, 17, theme.text,
             TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    ui_.text("CLASS PICKER", Rect{82.0f, 55.0f, 116.0f, 14.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, true, 1.0f, false);
    ui_.fill(Rect{30.0f, 92.0f, 166.0f, 1.0f}, theme.divider);

    ui_.text("工作区", Rect{32.0f, 108.0f, 160.0f, 16.0f}, 10, theme.textMuted,
             TextAlign::Left, VAlign::Middle, false, false, 1.0f, false);

    static const char *navLabels[] = {"抽取", "记录", "设置"};
    static const Icon navIcons[] = {Icon::Dice, Icon::History, Icon::Sliders};
    for (int i = 0; i < 3; ++i) {
        const Rect item{24.0f, 128.0f + static_cast<float>(i) * 52.0f, 178.0f, 44.0f};
        const bool active = page_ == i;
        const bool hover = ui_.hovered(item);
        const float hoverValue = ui_.hoverAmount("nav:" + std::to_string(i), hover);
        if (active) {
            ui_.roundRect(item, 9.0f, withAlpha(theme.accent, theme.dark ? 34 : 22));
            ui_.roundRect(Rect{item.x + 5.0f, item.cy() - 9.0f, 3.0f, 18.0f}, 1.5f,
                          theme.accent);
        } else if (hoverValue > 0.0f) {
            ui_.roundRect(item, 9.0f,
                          withAlpha(theme.hover,
                                    static_cast<int>(hoverValue * 180.0f)));
        }
        const Icon icon = navIcons[i];
        ui_.icon(icon, Rect{item.x + 19.0f, item.cy() - 10.0f, 20.0f, 20.0f},
                 active ? theme.accent : theme.textSecondary, 1.6f);
        ui_.text(navLabels[i], Rect{item.x + 49.0f, item.y, 110.0f, item.h}, 13,
                 active ? theme.accent : theme.textSecondary, TextAlign::Left,
                 VAlign::Middle, active, false, 1.0f, false);
        if (hover) {
            ui_.setPointerCursor();
            if (ui_.mousePressed()) {
                switchPage(i);
            }
        }
    }

    const Rect tipCard{24.0f, 302.0f, 178.0f, 138.0f};
    ui_.subCard(tipCard, 11.0f, true);
    ui_.text("快捷操作", Rect{38.0f, 314.0f, 146.0f, 16.0f}, 10, theme.textSecondary,
             TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    const auto keycap = [&](const Rect &rect, const std::string &label) {
        ui_.roundRect(rect, 5.0f, ui_.theme().panelStrong);
        ui_.roundRectOutline(rect, 5.0f, ui_.theme().inputBorder, 1.0f);
        ui_.text(label, rect, 8, ui_.theme().textSecondary, TextAlign::Center,
                 VAlign::Middle, false, true, 1.0f, false);
    };
    const float rowY = 338.0f;
    keycap(Rect{38.0f, rowY, 44.0f, 20.0f}, "Space");
    ui_.text("开始 / 暂停", Rect{90.0f, rowY, 98.0f, 20.0f}, 10, theme.textSecondary,
             TextAlign::Left, VAlign::Middle, false, false, 1.0f, false);
    keycap(Rect{38.0f, rowY + 28.0f, 44.0f, 20.0f}, "1 2 3");
    ui_.text("切换抽取方式", Rect{90.0f, rowY + 28.0f, 102.0f, 20.0f}, 10,
             theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    keycap(Rect{38.0f, rowY + 56.0f, 44.0f, 20.0f}, "F12");
    ui_.text("保存截图", Rect{90.0f, rowY + 56.0f, 98.0f, 20.0f}, 10,
             theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);

    const Rect roundCard{24.0f, 452.0f, 178.0f, 290.0f};
    const bool roundHover = ui_.hovered(roundCard);
    const float roundHoverValue = ui_.hoverAmount("sidebar_round", roundHover);
    ui_.subCard(roundCard, 12.0f, true);
    if (roundHoverValue > 0.0f) {
        ui_.roundRectOutline(roundCard, 12.0f,
                             withAlpha(theme.accent,
                                       static_cast<int>(roundHoverValue * 120.0f)),
                             1.3f);
    }
    ui_.text("本轮状态", Rect{roundCard.x + 14.0f, roundCard.y + 14.0f, 105.0f, 18.0f}, 11,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    if (data_.settings.roundLimitEnabled) {
        ui_.roundRect(Rect{roundCard.right() - 46.0f, roundCard.y + 13.0f, 32.0f, 20.0f},
                      6.0f, theme.accentSoft);
        ui_.text("R" + std::to_string(data_.round.number),
                 Rect{roundCard.right() - 46.0f, roundCard.y + 13.0f, 32.0f, 20.0f}, 8,
                 theme.accent, TextAlign::Center, VAlign::Middle, true, true, 1.0f,
                 false);
        const int active = enabledRosterCount(data_);
        if (active <= 0) {
            ui_.icon(Icon::Users,
                     Rect{roundCard.cx() - 23.0f, roundCard.y + 54.0f, 46.0f, 46.0f},
                     withAlpha(theme.textMuted, 170), 1.5f);
            ui_.text("暂无启用成员", Rect{roundCard.x + 14.0f, roundCard.y + 112.0f,
                                         roundCard.w - 28.0f, 22.0f},
                     13, theme.textSecondary, TextAlign::Center, VAlign::Middle, true,
                     false, 1.0f, false);
            ui_.text("在名单管理中启用成员", Rect{roundCard.x + 14.0f,
                                               roundCard.y + 138.0f,
                                               roundCard.w - 28.0f, 32.0f},
                     8, theme.textMuted, TextAlign::Center, VAlign::Top, false, false,
                     1.0f, true);
            ui_.text("查看本轮设置", Rect{roundCard.x + 14.0f, roundCard.y + 210.0f,
                                         roundCard.w - 28.0f, 20.0f},
                     9, theme.accent, TextAlign::Center, VAlign::Middle, false, false,
                     1.0f, false);
        } else {
            const int goal = std::max(1, roundGoal(data_));
            const int picked = countPickedInRound(data_);
            const float progress =
                std::clamp(static_cast<float>(picked) / goal, 0.0f, 1.0f);
            const float ringY = roundCard.y + 76.0f;
            ui_.ring(roundCard.cx(), ringY, 35.0f, 7.0f,
                     withAlpha(theme.inputBorder, 190),
                     progress >= 0.999f ? theme.success : theme.accent, progress);
            ui_.text(std::to_string(std::min(picked, goal)) + "/" +
                         std::to_string(goal),
                     Rect{roundCard.x + 34.0f, ringY - 14.0f, roundCard.w - 68.0f, 18.0f},
                     15, theme.text, TextAlign::Center, VAlign::Middle, true, true, 1.0f,
                     false);
            ui_.text("已抽 / 上限", Rect{roundCard.x + 34.0f, ringY + 4.0f,
                                         roundCard.w - 68.0f, 14.0f},
                     8, theme.textMuted, TextAlign::Center, VAlign::Middle, false,
                     false, 1.0f, false);
            const int remaining = remainingPickedSlots(data_);
            const int notPicked = std::max(0, active - picked);
            ui_.text(isRoundComplete(data_) ? "本轮已完成"
                                            : "还可抽取 " + std::to_string(remaining) +
                                                  " 次",
                     Rect{roundCard.x + 14.0f, roundCard.y + 134.0f,
                          roundCard.w - 28.0f, 18.0f},
                     10, isRoundComplete(data_) ? theme.success : theme.textSecondary,
                     TextAlign::Center, VAlign::Middle, false, false, 1.0f, false);
            ui_.text("尚未抽中 " + std::to_string(notPicked) + " 人",
                     Rect{roundCard.x + 14.0f, roundCard.y + 154.0f,
                          roundCard.w - 28.0f, 16.0f},
                     9, theme.textMuted, TextAlign::Center, VAlign::Middle, false, false,
                     1.0f, false);
            const float barY = roundCard.y + 184.0f;
            ui_.roundRect(Rect{roundCard.x + 14.0f, barY, roundCard.w - 28.0f, 5.0f},
                          2.5f, withAlpha(theme.inputBorder, 190));
            ui_.roundRect(Rect{roundCard.x + 14.0f, barY,
                               (roundCard.w - 28.0f) * progress, 5.0f},
                          2.5f, progress >= 0.999f ? theme.success : theme.accent);
            ui_.text("查看本轮设置", Rect{roundCard.x + 14.0f, roundCard.y + 208.0f,
                                         roundCard.w - 28.0f, 20.0f},
                     9, theme.accent, TextAlign::Center, VAlign::Middle, false, false,
                     1.0f, false);
        }
    } else {
        ui_.icon(Icon::Infinity,
                 Rect{roundCard.cx() - 25.0f, roundCard.y + 54.0f, 50.0f, 50.0f},
                 theme.accent, 1.8f);
        ui_.text("自由抽取", Rect{roundCard.x + 14.0f, roundCard.y + 110.0f,
                                 roundCard.w - 28.0f, 22.0f},
                 15, theme.text, TextAlign::Center, VAlign::Middle, true, false, 1.0f,
                 false);
        ui_.text("轮次限制已关闭", Rect{roundCard.x + 14.0f, roundCard.y + 138.0f,
                                       roundCard.w - 28.0f, 18.0f},
                 9, theme.textSecondary, TextAlign::Center, VAlign::Middle, false, false,
                 1.0f, false);
        ui_.text("不会记录抽中状态", Rect{roundCard.x + 14.0f, roundCard.y + 158.0f,
                                         roundCard.w - 28.0f, 18.0f},
                 9, theme.textMuted, TextAlign::Center, VAlign::Middle, false, false,
                 1.0f, false);
        ui_.text("开启轮次限制", Rect{roundCard.x + 14.0f, roundCard.y + 210.0f,
                                     roundCard.w - 28.0f, 20.0f},
                 9, theme.accent, TextAlign::Center, VAlign::Middle, false, false, 1.0f,
                 false);
    }
    if (roundHover) {
        ui_.setPointerCursor();
        if (ui_.mousePressed()) {
            page_ = 2;
            settingsTab_ = 1;
            data_.settings.page = page_;
            data_.settings.settingsTab = settingsTab_;
            markDirty();
        }
    }

    ui_.text("v1.2.0  ·  SDL3", Rect{24.0f, 758.0f, 178.0f, 16.0f}, 9,
             theme.textMuted, TextAlign::Center, VAlign::Middle, false, true, 1.0f,
             false);
}

void App::drawHeader()
{
    const UITheme &theme = ui_.theme();
    ui_.text(currentPageTitle(), Rect{kContentX + 2.0f, 22.0f, 620.0f, 34.0f}, 25,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    ui_.text(currentPageSubtitle(), Rect{kContentX + 3.0f, 56.0f, 620.0f, 20.0f}, 11,
             theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);

    const auto pill = [&](const Rect &rect, Icon icon, const std::string &label,
                          bool accent) {
        ui_.roundRect(rect, rect.h * 0.5f,
                      accent ? withAlpha(theme.accent, 20)
                             : withAlpha(theme.panel, 180));
        ui_.roundRectOutline(rect, rect.h * 0.5f,
                             accent ? withAlpha(theme.accent, 45)
                                    : withAlpha(theme.panelBorder, 170),
                             1.0f);
        const float iconSize = 14.0f;
        ui_.icon(icon, Rect{rect.x + 10.0f, rect.cy() - iconSize * 0.5f, iconSize,
                            iconSize},
                 accent ? theme.accent : theme.textSecondary, 1.4f);
        ui_.text(label, Rect{rect.x + 29.0f, rect.y, rect.w - 38.0f, rect.h}, 10,
                 accent ? theme.accent : theme.textSecondary, TextAlign::Left,
                 VAlign::Middle, accent, false, 1.0f, true);
    };

    float right = contentRight();
    const std::string dateText =
        formatDateShortCN(nowSeconds()) + " · " + formatWeekdayCN(nowSeconds());
    const float dateWidth = 152.0f;
    pill(Rect{right - dateWidth, 32.0f, dateWidth, 28.0f}, Icon::Calendar, dateText, false);
    right -= dateWidth + 8.0f;

    if (page_ == 0) {
        std::string roundText;
        if (data_.settings.roundLimitEnabled) {
            roundText = "第 " + std::to_string(data_.round.number) + " 轮";
            if (isRoundComplete(data_)) {
                roundText += " · 完成";
            }
        } else {
            roundText = "自由模式";
        }
        pill(Rect{right - 132.0f, 32.0f, 132.0f, 28.0f}, Icon::Target, roundText, true);
    } else if (page_ == 1) {
        const std::string count = "共 " + std::to_string(data_.history.size()) + " 条";
        pill(Rect{right - 112.0f, 32.0f, 112.0f, 28.0f}, Icon::History, count, true);
    } else {
        pill(Rect{right - 122.0f, 32.0f, 122.0f, 28.0f}, Icon::Info,
             "C++ · SDL3", true);
    }
}

// ---------------------------------------------------------------------------
// Draw page
// ---------------------------------------------------------------------------

namespace {
SDL_Color modeColor(const UITheme &theme, int mode)
{
    if (mode == 1) {
        return theme.success;
    }
    if (mode == 2) {
        return theme.warning;
    }
    return theme.accent;
}
} // namespace

void App::drawDrawPage()
{
    const Rect hero = drawHeroRect();
    const float rightWidth = rightColumnWidth();
    const float rightX = contentRight() - rightWidth;
    const Rect progress{rightX, 100.0f, rightWidth, 322.0f};
    const Rect config{hero.x, 544.0f, hero.w, 240.0f};
    const Rect recent{rightX, 434.0f, rightWidth, 350.0f};
    drawHeroCard(hero);
    drawProgressCard(progress);
    drawModeConfigCard(config);
    drawRecentCard(recent);
}

void App::drawHeroCard(const Rect &rect)
{
    const UITheme &theme = ui_.theme();
    ui_.card(rect, 14.0f, true);

    const Rect tabs{rect.x + 18.0f, rect.y + 16.0f, 468.0f, 40.0f};
    const int newMode = ui_.segmented(
        "draw.mode", tabs, {"简单抽取", "随机数表", "公式随机"},
        {Icon::Dice, Icon::Table, Icon::Sigma}, mode_, true, 12);
    if (newMode != mode_) {
        switchMode(newMode);
    }

    const Rect stage = Rect{rect.x + 18.0f, rect.y + 68.0f, rect.w - 36.0f, 276.0f};
    ui_.roundRect(stage, 12.0f, theme.input);
    ui_.roundRectOutline(stage, 12.0f, withAlpha(theme.inputBorder, 210), 1.0f);
    ui_.pushClip(stage);
    ui_.circle(stage.right() - 55.0f, stage.y + 22.0f, 230.0f,
               withAlpha(theme.accent, theme.dark ? 14 : 9));
    ui_.circle(stage.x + 40.0f, stage.bottom() + 20.0f, 200.0f,
               withAlpha(theme.accent, theme.dark ? 10 : 6));
    ui_.circle(stage.cx(), stage.cy() + 12.0f, 190.0f,
               withAlpha(theme.accent, theme.dark ? 10 : 5));
    ui_.popClip();

    const std::string leftTag =
        mode_ == 0 ? (rolling_.rolling ? "滚动中" : "手动暂停") :
        (mode_ == 1 ? "随机数表" : "公式随机");
    const SDL_Color modeAccent = modeColor(theme, mode_);
    ui_.circle(stage.x + 24.0f, stage.y + 24.0f, 6.0f, modeAccent);
    ui_.text(leftTag, Rect{stage.x + 34.0f, stage.y + 14.0f, 180.0f, 20.0f}, 10,
             modeAccent, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    std::string rightTag;
    if (data_.settings.roundLimitEnabled) {
        rightTag = "第 " + std::to_string(data_.round.number) + " 轮";
        if (isRoundComplete(data_)) {
            rightTag += " · 已完成";
        } else {
            rightTag += " · 剩余 " + std::to_string(remainingPickedSlots(data_)) + " 次";
        }
    } else {
        rightTag = "自由抽取";
    }
    ui_.text(rightTag, Rect{stage.right() - 250.0f, stage.y + 14.0f, 228.0f, 20.0f}, 10,
             theme.textSecondary, TextAlign::Right, VAlign::Middle, false, false, 1.0f,
             false);

    if (mode_ == 0) {
        drawSimpleStage(stage);
    } else {
        drawResultStage(stage);
    }

    const Rect primary{rect.x + 18.0f, rect.bottom() - 64.0f, 222.0f, 46.0f};
    const Rect secondary{primary.right() + 10.0f, primary.y, 148.0f, 46.0f};
    const bool hasEnabled = enabledRosterCount(data_) > 0;
    const bool formulaReady = mode_ != 2 || ensureFormulaValid();
    const bool canDraw = hasEnabled && formulaReady;

    std::string primaryLabel;
    Icon primaryIcon = Icon::Play;
    if (mode_ == 0) {
        if (rolling_.rolling) {
            primaryLabel = "停止抽取";
            primaryIcon = Icon::Stop;
        } else if (isRoundComplete(data_)) {
            primaryLabel = "开始新一轮";
        } else if (lastResult_.valid && lastResult_.mode == 0) {
            primaryLabel = "再抽一次";
        } else {
            primaryLabel = "开始抽取";
        }
    } else {
        const int shownCount =
            std::clamp(data_.settings.drawCount, kMinDrawCount, kMaxDrawCount);
        int actualCount = shownCount;
        if (data_.settings.roundLimitEnabled) {
            if (isRoundComplete(data_)) {
                actualCount = std::min(actualCount, roundGoal(data_));
            } else {
                actualCount = std::min(actualCount, remainingPickedSlots(data_));
            }
        }
        if (!(data_.settings.allowRepeat && !data_.settings.roundLimitEnabled)) {
            const int available =
                data_.settings.roundLimitEnabled && isRoundComplete(data_)
                    ? enabledRosterCount(data_)
                    : static_cast<int>(eligiblePersonIds(data_).size());
            actualCount = std::min(actualCount, available);
        }
        actualCount = std::max(1, actualCount);
        primaryLabel = "抽取 " + std::to_string(actualCount) + " 人";
        primaryIcon = Icon::Sparkles;
    }
    ButtonOptions primaryOptions;
    primaryOptions.style = ButtonStyle::Primary;
    primaryOptions.icon = primaryIcon;
    primaryOptions.enabled = canDraw;
    primaryOptions.fontSize = 14;
    primaryOptions.bold = true;
    if (ui_.button("draw.primary", primary, primaryLabel, primaryOptions)) {
        if (mode_ == 0) {
            if (rolling_.rolling) {
                stopRolling();
            } else {
                startRolling();
            }
        } else {
            performMultiDraw();
        }
    }

    std::string secondaryLabel;
    Icon secondaryIcon = Icon::Refresh;
    bool showSecondary = true;
    if (mode_ == 0) {
        if (rolling_.rolling) {
            secondaryLabel = "取消滚动";
            secondaryIcon = Icon::Close;
        } else if (lastResult_.valid && lastResult_.mode == 0) {
            secondaryLabel = "清空展示";
            secondaryIcon = Icon::Close;
        } else {
            secondaryLabel = "轮次设置";
            secondaryIcon = Icon::Target;
        }
    } else if (mode_ == 1) {
        secondaryLabel = "完整号码表";
        secondaryIcon = Icon::Table;
    } else {
        secondaryLabel = "编辑公式";
        secondaryIcon = Icon::Wand;
    }
    ButtonOptions secondaryOptions;
    secondaryOptions.style = ButtonStyle::Secondary;
    secondaryOptions.icon = secondaryIcon;
    secondaryOptions.fontSize = 12;
    if (showSecondary &&
        ui_.button("draw.secondary", secondary, secondaryLabel, secondaryOptions)) {
        if (mode_ == 0 && rolling_.rolling) {
            cancelRolling();
            toast("已取消本次滚动", kToneInfo);
        } else if (mode_ == 0 && lastResult_.valid && lastResult_.mode == 0) {
            lastResult_ = DrawResult{};
            confetti_.clear();
        } else if (mode_ == 0) {
            page_ = 2;
            settingsTab_ = 1;
            data_.settings.page = page_;
            data_.settings.settingsTab = settingsTab_;
            markDirty();
        } else if (mode_ == 1) {
            openTableModal();
        } else {
            openFormulaEditor();
        }
    }

    const float hintRight = rect.right() - 18.0f;
    if (!hasEnabled) {
        ui_.text(data_.roster.empty() ? "请先在设置中添加名单"
                                      : "请先在名单管理中启用成员",
                 Rect{hintRight - 240.0f, primary.y, 240.0f, 46.0f},
                 10, theme.warning, TextAlign::Right, VAlign::Middle, false, false,
                 1.0f, true);
    } else if (mode_ == 2 && !formulaReady) {
        ui_.text("公式存在错误，请先编辑公式", Rect{hintRight - 230.0f, primary.y, 230.0f,
                                                    46.0f},
                 10, theme.danger, TextAlign::Right, VAlign::Middle, false, false, 1.0f,
                 true);
    } else {
        const float keyY = primary.y + 13.0f;
        ui_.roundRect(Rect{hintRight - 152.0f, keyY, 50.0f, 20.0f}, 5.0f,
                      theme.panelStrong);
        ui_.roundRectOutline(Rect{hintRight - 152.0f, keyY, 50.0f, 20.0f}, 5.0f,
                             theme.inputBorder, 1.0f);
        ui_.text("Space", Rect{hintRight - 152.0f, keyY, 50.0f, 20.0f}, 8,
                 theme.textMuted, TextAlign::Center, VAlign::Middle, false, true, 1.0f,
                 false);
        ui_.text(mode_ == 0 ? "开始 / 暂停" : "快速抽取",
                 Rect{hintRight - 94.0f, primary.y, 94.0f, 46.0f}, 9, theme.textMuted,
                 TextAlign::Right, VAlign::Middle, false, false, 1.0f, true);
    }
}

void App::drawSimpleStage(const Rect &stage)
{
    const UITheme &theme = ui_.theme();
    const float centerX = stage.cx();
    const float centerY = stage.cy() + 18.0f;

    if (data_.roster.empty() || enabledRosterCount(data_) <= 0) {
        const bool rosterEmpty = data_.roster.empty();
        ui_.roundRect(Rect{centerX - 34.0f, stage.y + 58.0f, 68.0f, 68.0f}, 20.0f,
                      theme.accentSoft);
        ui_.icon(Icon::Users, Rect{centerX - 18.0f, stage.y + 74.0f, 36.0f, 36.0f},
                 theme.accent, 1.7f);
        ui_.text(rosterEmpty ? "名单还是空的" : "没有启用的成员",
                 Rect{stage.x + 40.0f, stage.y + 140.0f, stage.w - 80.0f, 34.0f},
                 20, theme.text, TextAlign::Center, VAlign::Middle, true, false, 1.0f,
                 false);
        ui_.text(rosterEmpty ? "先添加几位同学，再回来开始抽取吧"
                             : "在名单管理中启用成员后，就可以开始抽取。",
                 Rect{stage.x + 40.0f, stage.y + 174.0f, stage.w - 80.0f, 22.0f},
                 10, theme.textSecondary, TextAlign::Center, VAlign::Middle, false,
                 false, 1.0f, false);
        const Rect action{centerX - 71.0f, stage.y + 206.0f, 142.0f, 34.0f};
        ButtonOptions options;
        options.style = ButtonStyle::Soft;
        options.icon = rosterEmpty ? Icon::Plus : Icon::Users;
        options.fontSize = 11;
        if (ui_.button("empty.add", action, rosterEmpty ? "去设置名单" : "去启用成员",
                       options)) {
            page_ = 2;
            settingsTab_ = 0;
            data_.settings.page = page_;
            data_.settings.settingsTab = settingsTab_;
            markDirty();
        }
        return;
    }

    if (rolling_.rolling) {
        const std::string current = rolling_.currentName;
        const float t = easeOutCubic(
            static_cast<float>((now_ - rolling_.animStart) / 0.08));
        const float slide = (1.0f - t) * 18.0f;
        int size = 64;
        while (size > 20 && ui_.measure(current, size, true, false).width >
                               stage.w - 120.0f) {
            size -= 4;
        }
        if (!rolling_.previousName.empty()) {
            ui_.text(rolling_.previousName,
                     Rect{stage.x + 60.0f, centerY - 96.0f - slide, stage.w - 120.0f,
                          42.0f},
                     26, theme.textMuted, TextAlign::Center, VAlign::Middle, true,
                     false, 0.22f, true);
        }
        ui_.text(current,
                 Rect{stage.x + 50.0f, centerY - 52.0f + slide, stage.w - 100.0f, 104.0f},
                 size, theme.text, TextAlign::Center, VAlign::Middle, true, false, 1.0f,
                 false);
        const std::string &nextName = [&]() -> const std::string & {
            static const std::string empty;
            if (rolling_.ids.size() <= 1) {
                return empty;
            }
            const int nextIndex =
                (rolling_.index + 1) % static_cast<int>(rolling_.ids.size());
            const Person *next =
                findPersonById(data_, rolling_.ids[static_cast<std::size_t>(nextIndex)]);
            return next ? next->name : empty;
        }();
        if (!nextName.empty()) {
            ui_.text(nextName,
                     Rect{stage.x + 60.0f, centerY + 58.0f + slide, stage.w - 120.0f,
                          42.0f},
                     26, theme.textMuted, TextAlign::Center, VAlign::Middle, true,
                     false, 0.2f, true);
        }
        const float pulse = static_cast<float>(
            0.5 + 0.5 * std::sin((now_ - startTime_) * 5.0));
        ui_.roundRect(Rect{centerX - 41.0f, stage.bottom() - 54.0f, 82.0f, 24.0f},
                      12.0f, withAlpha(theme.accent, 24));
        ui_.circle(centerX - 28.0f, stage.bottom() - 42.0f, 5.0f,
                   withAlpha(theme.accent, 140 + static_cast<int>(pulse * 115.0f)));
        ui_.text("滚动中", Rect{centerX - 18.0f, stage.bottom() - 54.0f, 48.0f, 24.0f},
                 9, theme.accent, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
                 false);
        return;
    }

    if (lastResult_.valid && lastResult_.mode == 0 && !lastResult_.names.empty()) {
        const std::string &name = lastResult_.names.front();
        const double elapsed = now_ - lastResult_.revealTime;
        const float reveal =
            easeOutBack(static_cast<float>(std::clamp(elapsed / 0.42, 0.0, 1.0)));
        const float alpha = static_cast<float>(std::clamp(elapsed / 0.18, 0.0, 1.0));
        int size = 62;
        while (size > 20 && ui_.measure(name, size, true, false).width >
                               stage.w - 120.0f) {
            size -= 4;
        }
        const float pulse = static_cast<float>(std::clamp(1.0 - elapsed / 1.3, 0.0, 1.0));
        if (pulse > 0.0f) {
            ui_.circle(centerX, centerY + 4.0f, 160.0f + 80.0f * (1.0f - pulse),
                       withAlpha(theme.accent, static_cast<int>(pulse * 24.0f)));
        }
        ui_.text("本次抽中", Rect{stage.x + 40.0f, stage.y + 58.0f, stage.w - 80.0f,
                                  22.0f},
                 10, theme.accent, TextAlign::Center, VAlign::Middle, true, false,
                 alpha, false);
        ui_.text(name,
                 Rect{stage.x + 50.0f, centerY - 58.0f + (1.0f - reveal) * 18.0f,
                      stage.w - 100.0f, 112.0f},
                 size, theme.text, TextAlign::Center, VAlign::Middle, true, false,
                 alpha, false);
        const std::string sub =
            isRoundComplete(data_)
                ? "本轮已完成 · 下次抽取自动开启新一轮"
                : (data_.settings.roundLimitEnabled
                       ? "第 " + std::to_string(data_.round.number) + " 轮 · 剩余 " +
                             std::to_string(remainingPickedSlots(data_)) + " 次"
                       : "自由模式 · 可以重复抽中同一位同学");
        ui_.text(sub, Rect{stage.x + 40.0f, centerY + 66.0f, stage.w - 80.0f, 24.0f}, 10,
                 isRoundComplete(data_) ? theme.success : theme.textSecondary,
                 TextAlign::Center, VAlign::Middle, false, false, alpha, true);
        return;
    }

    ui_.roundRect(Rect{centerX - 34.0f, stage.y + 54.0f, 68.0f, 68.0f}, 20.0f,
                  theme.accentSoft);
    ui_.icon(Icon::Dice, Rect{centerX - 20.0f, stage.y + 68.0f, 40.0f, 40.0f},
             theme.accent, 1.6f);
    ui_.text("准备好了吗？", Rect{stage.x + 40.0f, stage.y + 138.0f, stage.w - 80.0f,
                                 34.0f},
             20, theme.text, TextAlign::Center, VAlign::Middle, true, false, 1.0f,
             false);
    ui_.text("点击下方按钮，名字就会开始滚动；再按一次暂停定格。",
             Rect{stage.x + 40.0f, stage.y + 172.0f, stage.w - 80.0f, 22.0f}, 10,
             theme.textSecondary, TextAlign::Center, VAlign::Middle, false, false, 1.0f,
             false);
    const int available = static_cast<int>(eligiblePersonIds(data_).size());
    ui_.roundRect(Rect{centerX - 66.0f, stage.y + 210.0f, 132.0f, 26.0f}, 13.0f,
                  withAlpha(theme.accent, 18));
    ui_.text("本轮候选 " + std::to_string(available) + " 人",
             Rect{centerX - 66.0f, stage.y + 210.0f, 132.0f, 26.0f}, 9, theme.accent,
             TextAlign::Center, VAlign::Middle, false, true, 1.0f, true);
}

void App::drawResultStage(const Rect &stage)
{
    const UITheme &theme = ui_.theme();
    const bool hasResult = lastResult_.valid && lastResult_.mode == mode_ &&
                           !lastResult_.names.empty();
    if (!hasResult) {
        if (enabledRosterCount(data_) <= 0) {
            const bool rosterEmpty = data_.roster.empty();
            ui_.roundRect(Rect{stage.cx() - 34.0f, stage.y + 62.0f, 68.0f, 68.0f},
                          20.0f, theme.accentSoft);
            ui_.icon(Icon::Users, Rect{stage.cx() - 18.0f, stage.y + 78.0f, 36.0f,
                                       36.0f},
                     theme.accent, 1.6f);
            ui_.text(rosterEmpty ? "名单还是空的" : "没有启用的成员",
                     Rect{stage.x + 40.0f, stage.y + 142.0f, stage.w - 80.0f, 34.0f},
                     20, theme.text, TextAlign::Center, VAlign::Middle, true, false,
                     1.0f, false);
            ui_.text(rosterEmpty ? "先添加几位同学，再回来开始抽取吧"
                                 : "在名单管理中启用成员后，就可以开始抽取。",
                     Rect{stage.x + 40.0f, stage.y + 174.0f, stage.w - 80.0f, 22.0f},
                     10, theme.textSecondary, TextAlign::Center, VAlign::Middle, false,
                     false, 1.0f, false);
            const Rect action{stage.cx() - 71.0f, stage.y + 210.0f, 142.0f, 32.0f};
            ButtonOptions options;
            options.style = ButtonStyle::Soft;
            options.icon = rosterEmpty ? Icon::Plus : Icon::Users;
            options.fontSize = 10;
            if (ui_.button("stage.add", action,
                           rosterEmpty ? "去设置名单" : "去启用成员", options)) {
                page_ = 2;
                settingsTab_ = 0;
                data_.settings.page = page_;
                data_.settings.settingsTab = settingsTab_;
                markDirty();
            }
            return;
        }
        const bool formulaInvalid = mode_ == 2 && !formulaError_.empty();
        const Icon icon = mode_ == 1 ? Icon::Table : Icon::Sigma;
        const SDL_Color tint = modeColor(theme, mode_);
        ui_.roundRect(Rect{stage.cx() - 34.0f, stage.y + 62.0f, 68.0f, 68.0f}, 20.0f,
                      withAlpha(tint, 24));
        ui_.icon(icon, Rect{stage.cx() - 20.0f, stage.y + 76.0f, 40.0f, 40.0f}, tint,
                 1.6f);
        ui_.text(formulaInvalid ? "公式暂时不可用" : "等待抽取", 
                 Rect{stage.x + 40.0f, stage.y + 142.0f, stage.w - 80.0f, 34.0f}, 20,
                 theme.text, TextAlign::Center, VAlign::Middle, true, false, 1.0f,
                 false);
        const std::string hint =
            formulaInvalid ? ui_.ellipsize(formulaError_, stage.w - 120.0f, 10)
                           : (mode_ == 1
                                  ? "号码表已就绪，在下方设置人数与因子后开始抽取。"
                                  : "公式已就绪，在下方设置人数后开始抽取。");
        ui_.text(hint, Rect{stage.x + 50.0f, stage.y + 174.0f, stage.w - 100.0f, 22.0f},
                 10, formulaInvalid ? theme.danger : theme.textSecondary,
                 TextAlign::Center, VAlign::Middle, false, false, 1.0f, true);
        if (formulaInvalid) {
            const Rect edit{stage.cx() - 66.0f, stage.y + 210.0f, 132.0f, 32.0f};
            ButtonOptions options;
            options.style = ButtonStyle::Soft;
            options.icon = Icon::Wand;
            options.fontSize = 10;
            if (ui_.button("invalid.formula.edit", edit, "编辑公式", options)) {
                openFormulaEditor();
            }
        } else if (mode_ == 1) {
            const int previewStart =
                numberTable_.lastStartCursor >= 0
                    ? (numberTable_.lastStartCursor / 40) * 40
                    : 0;
            (void)previewStart;
            ui_.text("种子 " + formatSeedHex(numberTable_.seed),
                     Rect{stage.x + 40.0f, stage.y + 210.0f, stage.w - 80.0f, 20.0f}, 9,
                     theme.textMuted, TextAlign::Center, VAlign::Middle, false, true,
                     1.0f, false);
        }
        return;
    }

    const int count = static_cast<int>(lastResult_.names.size());
    ui_.text("本次抽中 " + std::to_string(count) + " 人",
             Rect{stage.x + 24.0f, stage.y + 42.0f, 300.0f, 20.0f}, 10, theme.textMuted,
             TextAlign::Left, VAlign::Middle, false, false, 1.0f, false);
    const std::string detail = lastResult_.detail;
    if (!detail.empty()) {
        ui_.text(detail, Rect{stage.right() - 334.0f, stage.y + 42.0f, 310.0f, 20.0f},
                 9, theme.textMuted, TextAlign::Right, VAlign::Middle, false, true,
                 1.0f, true);
    }

    const float elapsedBase = static_cast<float>(now_ - lastResult_.revealTime);
    if (count == 1) {
        const std::string &name = lastResult_.names.front();
        int size = 60;
        while (size > 30 &&
               ui_.measure(name, size, true, false).width > stage.w - 160.0f) {
            size -= 4;
        }
        const float t = easeOutBack(
            static_cast<float>(std::clamp(elapsedBase / 0.42, 0.0, 1.0)));
        const float alpha =
            static_cast<float>(std::clamp(elapsedBase / 0.16, 0.0, 1.0));
        ui_.text(name,
                 Rect{stage.x + 60.0f, stage.cy() - 60.0f + (1.0f - t) * 18.0f,
                      stage.w - 120.0f, 120.0f},
                 size, theme.text, TextAlign::Center, VAlign::Middle, true, false,
                 alpha, false);
        ui_.text(data_.settings.roundLimitEnabled
                     ? (isRoundComplete(data_) ? "本轮已完成 · 下次抽取自动开始新一轮"
                                               : "本轮内不会再次抽中")
                     : "自由模式 · 可以重复抽中",
                 Rect{stage.x + 40.0f, stage.cy() + 72.0f, stage.w - 80.0f, 22.0f}, 10,
                 theme.textSecondary, TextAlign::Center, VAlign::Middle, false, false,
                 alpha, true);
        drawConfetti(stage);
        return;
    }

    int columns = 2;
    float tileHeight = 74.0f;
    float gapX = 12.0f;
    float gapY = 10.0f;
    int fontSize = 27;
    if (count >= 2 && count <= 4) {
        columns = 2;
        tileHeight = 74.0f;
        fontSize = 27;
    } else if (count <= 9) {
        columns = 3;
        tileHeight = 56.0f;
        gapX = 7.0f;
        gapY = 7.0f;
        fontSize = 19;
    } else if (count <= 16) {
        columns = 4;
        tileHeight = 42.0f;
        gapX = 6.0f;
        gapY = 6.0f;
        fontSize = 15;
    } else {
        columns = count > 20 ? 6 : 5;
        tileHeight = 34.0f;
        gapX = 5.0f;
        gapY = 5.0f;
        fontSize = count > 24 ? 11 : 12;
    }
    const float availableWidth = stage.w - 48.0f;
    const float tileWidth =
        (availableWidth - gapX * static_cast<float>(columns - 1)) / columns;
    const int rows = (count + columns - 1) / columns;
    const float gridHeight =
        rows * tileHeight + gapY * static_cast<float>(std::max(0, rows - 1));
    const float areaTop = stage.y + 62.0f;
    const float areaBottom = stage.bottom() - 14.0f;
    const float startY =
        areaTop + std::max(0.0f, (areaBottom - areaTop - gridHeight) * 0.5f);

    for (int i = 0; i < count; ++i) {
        const int row = i / columns;
        const int column = i % columns;
        const float rowCount =
            static_cast<float>(std::min(columns, count - row * columns));
        const float rowWidth =
            rowCount * tileWidth + gapX * std::max(0.0f, rowCount - 1.0f);
        const float startX = stage.cx() - rowWidth * 0.5f;
        const Rect tile{startX + static_cast<float>(column) * (tileWidth + gapX),
                        startY + static_cast<float>(row) * (tileHeight + gapY),
                        tileWidth, tileHeight};
        const float t = easeOutBack(static_cast<float>(
            std::clamp((elapsedBase - i * 0.045) / 0.34, 0.0, 1.0)));
        const float alpha = static_cast<float>(
            std::clamp((elapsedBase - i * 0.045) / 0.18, 0.0, 1.0));
        const SDL_Color fill = mixColor(theme.panelStrong, modeColor(theme, mode_), 0.055f);
        ui_.roundRect(tile.offset(0.0f, (1.0f - t) * 12.0f), 9.0f, withAlpha(fill,
                                                                              static_cast<int>(255 * alpha)));
        ui_.roundRectOutline(tile.offset(0.0f, (1.0f - t) * 12.0f), 9.0f,
                             withAlpha(theme.inputBorder, static_cast<int>(220 * alpha)),
                             1.0f);
        if (fontSize >= 17) {
            const float badge = count <= 9 ? 20.0f : 16.0f;
            ui_.roundRect(Rect{tile.x + 9.0f, tile.y + 9.0f + (1.0f - t) * 12.0f, badge,
                               badge},
                          badge * 0.5f, withAlpha(theme.accent,
                                                  static_cast<int>(30 * alpha)));
            ui_.text(std::to_string(i + 1),
                     Rect{tile.x + 9.0f, tile.y + 9.0f + (1.0f - t) * 12.0f, badge,
                          badge},
                     badge <= 18 ? 7 : 8, withAlpha(theme.accent,
                                                   static_cast<int>(230 * alpha)),
                     TextAlign::Center, VAlign::Middle, true, true, 1.0f, false);
        }
        const Rect nameRect =
            fontSize >= 17
                ? Rect{tile.x + 8.0f, tile.y + (1.0f - t) * 12.0f, tile.w - 16.0f,
                       tile.h}
                : Rect{tile.x + 6.0f, tile.y + (1.0f - t) * 12.0f, tile.w - 12.0f,
                       tile.h};
        ui_.text(lastResult_.names[static_cast<std::size_t>(i)], nameRect, fontSize,
                 withAlpha(theme.text, static_cast<int>(255 * alpha)),
                 TextAlign::Center, VAlign::Middle, true, false, 1.0f, true);
    }

    if (count > 16) {
        // For large draws keep a tiny index for orientation without crowding tiles.
    }
    drawConfetti(stage);
}

void App::drawConfetti(const Rect &clipRect)
{
    if (confetti_.empty()) {
        return;
    }
    ui_.pushClip(clipRect);
    for (const auto &particle : confetti_) {
        const float alpha = std::clamp(particle.life / 0.6f, 0.0f, 1.0f);
        SDL_Color color = particle.color;
        color.a = static_cast<Uint8>(std::clamp(static_cast<int>(color.a * alpha), 0, 255));
        if (particle.size > 5.0f) {
            ui_.roundRect(Rect{particle.x, particle.y, particle.size, particle.size * 0.7f},
                          particle.size * 0.3f, color);
        } else {
            ui_.circle(particle.x, particle.y, particle.size, color);
        }
    }
    ui_.popClip();
}

void App::updateConfetti(double dt)
{
    for (auto it = confetti_.begin(); it != confetti_.end();) {
        it->life -= static_cast<float>(dt);
        if (it->life <= 0.0f) {
            it = confetti_.erase(it);
            continue;
        }
        it->vy += 320.0f * static_cast<float>(dt);
        it->vx *= (1.0f - 0.7f * static_cast<float>(dt));
        it->x += it->vx * static_cast<float>(dt);
        it->y += it->vy * static_cast<float>(dt);
        ++it;
    }
}

void App::spawnConfetti(const Rect &area, int count)
{
    const std::array<SDL_Color, 5> colors = {
        ui_.theme().accent, ui_.theme().success, ui_.theme().warning,
        rgba(124, 108, 255), ui_.theme().danger};
    for (int i = 0; i < count; ++i) {
        Particle particle;
        std::uint64_t state = rngState_ + static_cast<std::uint64_t>(i) * 7919ULL +
                              static_cast<std::uint64_t>(now_ * 1000.0);
        const std::uint64_t r1 = splitMix64(state);
        const std::uint64_t r2 = splitMix64(state);
        const std::uint64_t r3 = splitMix64(state);
        particle.x = area.x + area.w * 0.5f +
                     static_cast<float>(r1 % 1000) / 1000.0f * area.w * 0.55f -
                     area.w * 0.275f;
        particle.y = area.y + area.h * 0.42f +
                     static_cast<float>(r2 % 1000) / 1000.0f * 40.0f;
        const float angle = static_cast<float>(r3 % 6283) / 1000.0f;
        const float speed = 80.0f + static_cast<float>(r1 % 240);
        particle.vx = std::cos(angle) * speed;
        particle.vy = -220.0f - static_cast<float>(r2 % 220);
        particle.size = 3.0f + static_cast<float>(r3 % 4);
        particle.maxLife = 0.9f + static_cast<float>(r1 % 80) / 100.0f;
        particle.life = particle.maxLife;
        particle.color = colors[static_cast<std::size_t>(i) % colors.size()];
        confetti_.push_back(particle);
    }
    rngState_ ^= static_cast<std::uint64_t>(now_ * 1000.0) + 0x9E3779B9;
}

void App::drawProgressCard(const Rect &rect)
{
    const UITheme &theme = ui_.theme();
    ui_.card(rect, 14.0f, true);
    ui_.text("本轮进度", Rect{rect.x + 18.0f, rect.y + 16.0f, 150.0f, 22.0f}, 15,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    const std::string roundLabel =
        data_.settings.roundLimitEnabled
            ? "第 " + std::to_string(data_.round.number) + " 轮"
            : "自由模式";
    ui_.roundRect(Rect{rect.right() - 92.0f, rect.y + 16.0f, 74.0f, 22.0f}, 11.0f,
                  data_.settings.roundLimitEnabled ? withAlpha(theme.accent, 20)
                                                   : withAlpha(theme.hover, 70));
    ui_.text(roundLabel, Rect{rect.right() - 92.0f, rect.y + 16.0f, 74.0f, 22.0f}, 9,
             data_.settings.roundLimitEnabled ? theme.accent : theme.textSecondary,
             TextAlign::Center, VAlign::Middle, false, false, 1.0f, false);

    if (data_.settings.roundLimitEnabled && enabledRosterCount(data_) <= 0) {
        const float centerY = rect.y + 122.0f;
        ui_.roundRect(Rect{rect.cx() - 38.0f, centerY - 38.0f, 76.0f, 76.0f}, 22.0f,
                      withAlpha(theme.accent, 20));
        ui_.icon(Icon::Users, Rect{rect.cx() - 24.0f, centerY - 24.0f, 48.0f, 48.0f},
                 theme.accent, 1.7f);
        ui_.text("暂无启用成员", Rect{rect.x + 20.0f, centerY + 54.0f,
                                     rect.w - 40.0f, 28.0f},
                 17, theme.text, TextAlign::Center, VAlign::Middle, true, false, 1.0f,
                 false);
        ui_.text(data_.roster.empty()
                     ? "先添加成员，才能开始本轮抽取。"
                     : "在名单管理中启用成员，才能开始本轮抽取。",
                 Rect{rect.x + 28.0f, centerY + 86.0f, rect.w - 56.0f, 36.0f}, 10,
                 theme.textSecondary, TextAlign::Center, VAlign::Top, false, false,
                 1.0f, true);
        const Rect action{rect.cx() - 76.0f, rect.bottom() - 62.0f, 152.0f, 36.0f};
        ButtonOptions options;
        options.style = ButtonStyle::Soft;
        options.icon = Icon::Users;
        options.fontSize = 10;
        if (ui_.button("progress.manage", action, "打开名单管理", options)) {
            page_ = 2;
            settingsTab_ = 0;
            data_.settings.page = page_;
            data_.settings.settingsTab = settingsTab_;
            markDirty();
        }
        return;
    }

    if (!data_.settings.roundLimitEnabled) {
        const float centerY = rect.y + 122.0f;
        ui_.roundRect(Rect{rect.cx() - 38.0f, centerY - 38.0f, 76.0f, 76.0f}, 22.0f,
                      withAlpha(theme.accent, 20));
        ui_.icon(Icon::Infinity, Rect{rect.cx() - 24.0f, centerY - 24.0f, 48.0f, 48.0f},
                 theme.accent, 1.8f);
        ui_.text("自由抽取", Rect{rect.x + 20.0f, centerY + 54.0f, rect.w - 40.0f, 28.0f},
                 18, theme.text, TextAlign::Center, VAlign::Middle, true, false, 1.0f,
                 false);
        ui_.text("轮次限制已关闭，本轮内可以重复抽中同一人。",
                 Rect{rect.x + 28.0f, centerY + 86.0f, rect.w - 56.0f, 36.0f}, 10,
                 theme.textSecondary, TextAlign::Center, VAlign::Top, false, false, 1.0f,
                 true);
        const Rect action{rect.cx() - 76.0f, rect.bottom() - 62.0f, 152.0f, 36.0f};
        ButtonOptions options;
        options.style = ButtonStyle::Soft;
        options.icon = Icon::Sliders;
        options.fontSize = 10;
        if (ui_.button("progress.enable", action, "开启轮次限制", options)) {
            page_ = 2;
            settingsTab_ = 1;
            data_.settings.page = page_;
            data_.settings.settingsTab = settingsTab_;
            markDirty();
        }
        return;
    }

    const int goal = std::max(1, roundGoal(data_));
    const int picked = countPickedInRound(data_);
    const float progress = std::clamp(static_cast<float>(picked) / goal, 0.0f, 1.0f);
    const float ringX = rect.x + 78.0f;
    const float ringY = rect.y + 110.0f;
    const bool complete = isRoundComplete(data_);
    ui_.ring(ringX, ringY, 42.0f, 9.0f, withAlpha(theme.inputBorder, 220),
             complete ? theme.success : theme.accent, progress);
    ui_.text(std::to_string(std::min(picked, goal)) + "/" + std::to_string(goal),
             Rect{ringX - 54.0f, ringY - 16.0f, 108.0f, 22.0f}, 16, theme.text,
             TextAlign::Center, VAlign::Middle, true, true, 1.0f, false);
    ui_.text("已抽取", Rect{ringX - 54.0f, ringY + 6.0f, 108.0f, 16.0f}, 8,
             theme.textMuted, TextAlign::Center, VAlign::Middle, false, false, 1.0f,
             false);

    const float statsX = rect.x + 160.0f;
    const auto statRow = [&](float y, const std::string &label, const std::string &value,
                             SDL_Color color) {
        ui_.text(label, Rect{statsX, y, 104.0f, 18.0f}, 9, theme.textMuted,
                 TextAlign::Left, VAlign::Middle, false, false, 1.0f, false);
        ui_.text(value, Rect{rect.right() - 82.0f, y, 64.0f, 18.0f}, 12, color,
                 TextAlign::Right, VAlign::Middle, true, true, 1.0f, false);
    };
    statRow(rect.y + 76.0f, "已抽中", std::to_string(picked) + " 人", theme.accent);
    statRow(rect.y + 104.0f, "剩余可抽", std::to_string(remainingPickedSlots(data_)) + " 次",
            theme.text);
    statRow(rect.y + 132.0f, "尚未抽中",
            std::to_string(std::max(0, enabledRosterCount(data_) - picked)) + " 人",
            theme.textSecondary);
    ui_.fill(Rect{rect.x + 18.0f, rect.y + 184.0f, rect.w - 36.0f, 1.0f}, theme.divider);
    ui_.text("本轮抽中", Rect{rect.x + 18.0f, rect.y + 196.0f, 100.0f, 18.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    std::string pickedNames;
    int shown = 0;
    for (const auto &person : data_.roster) {
        if (data_.round.picked.count(person.id) == 0) {
            continue;
        }
        if (shown >= 5) {
            pickedNames += " 等 " + std::to_string(picked) + " 人";
            break;
        }
        if (!pickedNames.empty()) {
            pickedNames += "、";
        }
        pickedNames += person.name;
        ++shown;
    }
    if (pickedNames.empty()) {
        pickedNames = "还没有人，开始第一次抽取吧";
    }
    ui_.text(pickedNames, Rect{rect.x + 18.0f, rect.y + 216.0f, rect.w - 36.0f, 40.0f},
             10, theme.textSecondary, TextAlign::Left, VAlign::Top, false, false, 1.0f,
             true);

    const Rect action{rect.x + 18.0f, rect.bottom() - 48.0f, rect.w - 36.0f, 30.0f};
    const bool actionHover = ui_.hovered(action);
    if (actionHover) {
        ui_.roundRect(action, 8.0f, withAlpha(theme.hover, 90));
        ui_.setPointerCursor();
    }
    ui_.icon(Icon::Refresh,
             Rect{action.cx() - 55.0f, action.cy() - 8.0f, 16.0f, 16.0f},
             complete ? theme.success : theme.accent, 1.5f);
    ui_.text(complete ? "开启新一轮" : "结束本轮",
             Rect{action.cx() - 30.0f, action.y, 90.0f, action.h}, 10,
             complete ? theme.success : theme.accent, TextAlign::Left, VAlign::Middle,
             true, false, 1.0f, false);
    if (actionHover && ui_.mousePressed()) {
        finishRoundNow(!complete);
    }
}

void App::drawRecentCard(const Rect &rect)
{
    const UITheme &theme = ui_.theme();
    ui_.card(rect, 14.0f, true);
    ui_.text("最近抽取", Rect{rect.x + 18.0f, rect.y + 16.0f, 150.0f, 22.0f}, 15,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    const Rect allLink{rect.right() - 96.0f, rect.y + 14.0f, 78.0f, 24.0f};
    const bool allHover = ui_.hovered(allLink);
    ui_.text("全部记录", allLink, 9,
             allHover ? theme.accent : theme.textMuted, TextAlign::Right,
             VAlign::Middle, false, false, 1.0f, false);
    ui_.icon(Icon::ChevronRight, Rect{allLink.right() - 2.0f, allLink.cy() - 6.0f, 12.0f,
                                      12.0f},
             allHover ? theme.accent : theme.textMuted, 1.2f);
    if (allHover) {
        ui_.setPointerCursor();
        if (ui_.mousePressed()) {
            switchPage(1);
        }
    }
    ui_.fill(Rect{rect.x + 18.0f, rect.y + 44.0f, rect.w - 36.0f, 1.0f}, theme.divider);

    if (data_.history.empty()) {
        ui_.icon(Icon::Clock, Rect{rect.cx() - 18.0f, rect.y + 98.0f, 36.0f, 36.0f},
                 withAlpha(theme.textMuted, 160), 1.5f);
        ui_.text("还没有抽取记录", Rect{rect.x + 30.0f, rect.y + 144.0f, rect.w - 60.0f,
                                       24.0f},
                 11, theme.textMuted, TextAlign::Center, VAlign::Middle, false, false,
                 1.0f, false);
        ui_.text("抽中的人会出现在这里", Rect{rect.x + 30.0f, rect.y + 168.0f,
                                           rect.w - 60.0f, 20.0f},
                 9, withAlpha(theme.textMuted, 190), TextAlign::Center, VAlign::Middle,
                 false, false, 1.0f, false);
    } else {
        float y = rect.y + 54.0f;
        int count = 0;
        for (auto it = data_.history.rbegin(); it != data_.history.rend() && count < 4;
             ++it, ++count) {
            const HistoryEntry &entry = *it;
            const Rect row{rect.x + 12.0f, y, rect.w - 24.0f, 48.0f};
            const bool rowHover = ui_.hovered(row);
            if (rowHover) {
                ui_.roundRect(row, 8.0f, withAlpha(theme.hover, 60));
                ui_.setPointerCursor();
                if (ui_.mousePressed()) {
                    switchPage(1);
                }
            }
            const Icon icon = entry.mode == 0 ? Icon::Dice
                                              : (entry.mode == 1 ? Icon::Table
                                                                 : Icon::Sigma);
            const SDL_Color tint = modeColor(theme, entry.mode);
            ui_.roundRect(Rect{row.x + 8.0f, row.y + 10.0f, 29.0f, 29.0f}, 8.0f,
                          withAlpha(tint, theme.dark ? 28 : 20));
            ui_.icon(icon, Rect{row.x + 15.0f, row.y + 17.0f, 15.0f, 15.0f}, tint, 1.4f);
            std::string names;
            for (std::size_t i = 0; i < entry.names.size(); ++i) {
                if (i > 0) {
                    names += "、";
                }
                names += entry.names[i];
            }
            if (names.empty()) {
                names = "（空记录）";
            }
            ui_.text(modeName(entry.mode), Rect{row.x + 46.0f, row.y + 7.0f,
                                                row.w - 120.0f, 15.0f},
                     8, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false,
                     1.0f, false);
            ui_.text(names, Rect{row.x + 46.0f, row.y + 21.0f, row.w - 120.0f, 19.0f}, 11,
                     theme.text, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
                     true);
            ui_.text(formatClock(entry.time),
                     Rect{row.right() - 64.0f, row.y + 14.0f, 54.0f, 18.0f}, 8,
                     theme.textMuted, TextAlign::Right, VAlign::Middle, false, true,
                     1.0f, false);
            y += 52.0f;
        }
    }

    ui_.fill(Rect{rect.x + 18.0f, rect.bottom() - 64.0f, rect.w - 36.0f, 1.0f},
             theme.divider);
    const float statY = rect.bottom() - 50.0f;
    const float third = (rect.w - 36.0f) / 3.0f;
    const auto stat = [&](int index, const std::string &value, const std::string &label) {
        const float x = rect.x + 18.0f + third * static_cast<float>(index);
        ui_.text(value, Rect{x, statY, third, 20.0f}, 13, theme.text, TextAlign::Center,
                 VAlign::Middle, true, true, 1.0f, false);
        ui_.text(label, Rect{x, statY + 18.0f, third, 14.0f}, 8, theme.textMuted,
                 TextAlign::Center, VAlign::Middle, false, false, 1.0f, false);
    };
    stat(0, std::to_string(todayDrawCount(data_)), "今日抽取");
    stat(1, std::to_string(todayPersonCount(data_)), "今日人次");
    stat(2, std::to_string(enabledRosterCount(data_)) + "/" +
                 std::to_string(data_.roster.size()),
         "启用/名单");
}

void App::drawModeConfigCard(const Rect &rect)
{
    const UITheme &theme = ui_.theme();
    ui_.card(rect, 14.0f, true);
    ui_.text("抽取设置", Rect{rect.x + 18.0f, rect.y + 14.0f, 160.0f, 22.0f}, 15,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    std::string subtitle;
    if (mode_ == 0) {
        subtitle = "手动控制节奏，用暂停定格名字";
    } else if (mode_ == 1) {
        subtitle = "用号码表决定结果，随机过程看得见";
    } else {
        subtitle = "由数学公式生成随机序列";
    }
    ui_.text(subtitle, Rect{rect.x + 110.0f, rect.y + 15.0f, rect.w - 280.0f, 20.0f},
             9, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
    const std::string ruleTag =
        data_.settings.roundLimitEnabled ? "本轮内去重" : "允许重复";
    ui_.roundRect(Rect{rect.right() - 100.0f, rect.y + 13.0f, 82.0f, 22.0f}, 11.0f,
                  data_.settings.roundLimitEnabled ? withAlpha(theme.accent, 18)
                                                   : withAlpha(theme.hover, 70));
    ui_.text(ruleTag, Rect{rect.right() - 100.0f, rect.y + 13.0f, 82.0f, 22.0f}, 8,
             data_.settings.roundLimitEnabled ? theme.accent : theme.textSecondary,
             TextAlign::Center, VAlign::Middle, false, false, 1.0f, false);
    const Rect content{rect.x + 18.0f, rect.y + 48.0f, rect.w - 36.0f, rect.h - 60.0f};
    if (mode_ == 0) {
        drawSimpleConfig(content);
    } else if (mode_ == 1) {
        drawTableConfig(content);
    } else {
        drawFormulaConfig(content);
    }
}

void App::drawSimpleConfig(const Rect &content)
{
    const UITheme &theme = ui_.theme();
    ui_.text("滚动速度", Rect{content.x, content.y + 2.0f, 160.0f, 18.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    const Rect speedRect{content.x, content.y + 24.0f, 296.0f, 38.0f};
    const int speed = ui_.segmented("simple.speed", speedRect, {"舒缓", "标准", "迅捷"},
                                    {}, data_.settings.simpleSpeed, true, 11);
    if (speed != data_.settings.simpleSpeed) {
        data_.settings.simpleSpeed = speed;
        markDirty();
    }
    ui_.text("切换间隔 " + std::to_string(drawIntervalMs()) + " ms",
             Rect{content.x + 2.0f, content.y + 68.0f, 220.0f, 16.0f}, 8,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);

    ui_.fill(Rect{content.x + 300.0f, content.y + 74.0f, 1.0f, content.h - 84.0f},
             theme.divider);

    const Rect info{content.x + 326.0f, content.y, content.w - 326.0f, 106.0f};
    ui_.subCard(info, 10.0f, true);
    ui_.icon(Icon::Keyboard, Rect{info.x + 14.0f, info.y + 16.0f, 18.0f, 18.0f},
             theme.accent, 1.4f);
    ui_.text("按下空格键，或点击左侧按钮", Rect{info.x + 40.0f, info.y + 13.0f,
                                               info.w - 56.0f, 22.0f},
             10, theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false,
             1.0f, true);
    ui_.text("名字滚动时再次按下即可暂停定格。",
             Rect{info.x + 16.0f, info.y + 46.0f, info.w - 32.0f, 20.0f}, 10,
             theme.text, TextAlign::Left, VAlign::Middle, false, false, 1.0f, true);
    ui_.text("第 " + std::to_string(data_.round.number) + " 轮 · " +
                 (data_.settings.roundLimitEnabled
                      ? "剩余 " + std::to_string(remainingPickedSlots(data_)) + " 次"
                      : std::string("自由模式")),
             Rect{info.x + 16.0f, info.y + 74.0f, info.w - 32.0f, 18.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
}

void App::drawTableConfig(const Rect &content)
{
    const UITheme &theme = ui_.theme();
    ui_.text("抽取人数", Rect{content.x, content.y + 2.0f, 120.0f, 16.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    ui_.text("随机数因子", Rect{content.x + 174.0f, content.y + 2.0f, 160.0f, 16.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    if (ui_.intField("table.count", Rect{content.x, content.y + 21.0f, 154.0f, 38.0f},
                     data_.settings.drawCount, kMinDrawCount, kMaxDrawCount, 1, 12,
                     true)) {
        markDirty();
    }
    if (ui_.intField("table.factor",
                     Rect{content.x + 174.0f, content.y + 21.0f, 176.0f, 38.0f},
                     data_.settings.randomFactor, 0, kMaxRandomFactor, 1, 12, true)) {
        markDirty();
        ensureFormulaValid();
    }

    const bool repeatAllowed = !data_.settings.roundLimitEnabled;
    bool allowRepeat = data_.settings.allowRepeat;
    if (ui_.checkbox("table.repeat",
                     Rect{content.x, content.y + 70.0f, 180.0f, 24.0f},
                     "允许重复抽取", allowRepeat && repeatAllowed, repeatAllowed)) {
        data_.settings.allowRepeat = !data_.settings.allowRepeat;
        markDirty();
    }
    if (!repeatAllowed) {
        ui_.icon(Icon::Lock, Rect{content.x + 190.0f, content.y + 74.0f, 14.0f, 14.0f},
                 theme.textMuted, 1.2f);
        ui_.text("轮次限制开启时自动去重", Rect{content.x + 210.0f, content.y + 70.0f,
                                               200.0f, 24.0f},
                 8, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
                 true);
    }

    const bool stale = numberTable_.factor != data_.settings.randomFactor;
    ButtonOptions generateOptions;
    generateOptions.style = stale ? ButtonStyle::Soft : ButtonStyle::Secondary;
    generateOptions.icon = Icon::Refresh;
    generateOptions.fontSize = 10;
    if (ui_.button("table.generate",
                   Rect{content.x, content.y + 108.0f, 184.0f, 34.0f},
                   stale ? "重新生成号码表" : "生成号码表", generateOptions)) {
        generateNumberTable(true);
    }
    ui_.text(stale ? "因子已修改 · 请重新生成" : "种子 " +
                                                    formatSeedHex(numberTable_.seed) +
                                                    " · 因子 " +
                                                    std::to_string(data_.settings.randomFactor),
             Rect{content.x + 196.0f, content.y + 114.0f, 210.0f, 20.0f}, 8,
             stale ? theme.warning : theme.textMuted, TextAlign::Left, VAlign::Middle,
             false, true, 1.0f, true);

    const float rightPanelW = 250.0f;
    const float rightPanelX = content.right() - rightPanelW;
    ui_.fill(Rect{rightPanelX - 22.0f, content.y + 2.0f, 1.0f, content.h - 10.0f},
             theme.divider);

    const float gridX = rightPanelX;
    ui_.text("号码表预览", Rect{gridX, content.y + 2.0f, 140.0f, 16.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    ui_.text("共 100 格", Rect{gridX + 160.0f, content.y + 2.0f, 76.0f, 16.0f}, 8,
             theme.textMuted, TextAlign::Right, VAlign::Middle, false, false, 1.0f,
             false);

    const int pageStart = numberTable_.lastStartCursor >= 0
                              ? (numberTable_.lastStartCursor / 40) * 40
                              : 0;
    const float cellW = 23.0f;
    const float cellH = 18.0f;
    const float gap = 1.5f;
    const int cols = 10;
    const int rows = 4;
    for (int i = 0; i < cols * rows; ++i) {
        const int cellIndex = (pageStart + i) % 100;
        const int value = numberTable_.values.empty()
                              ? 0
                              : numberTable_.values[static_cast<std::size_t>(cellIndex)];
        const bool used =
            std::find(numberTable_.lastUsedCells.begin(), numberTable_.lastUsedCells.end(),
                      cellIndex) != numberTable_.lastUsedCells.end();
        const float x = gridX + static_cast<float>(i % cols) * (cellW + gap);
        const float y = content.y + 22.0f + static_cast<float>(i / cols) * (cellH + 2.5f);
        ui_.roundRect(Rect{x, y, cellW, cellH}, 4.0f,
                      used ? withAlpha(theme.accent, theme.dark ? 160 : 200)
                           : withAlpha(theme.panelStrong, 180));
        if (!used) {
            ui_.roundRectOutline(Rect{x, y, cellW, cellH}, 4.0f,
                                 withAlpha(theme.inputBorder, 150), 1.0f);
        }
        ui_.text(value < 10 ? "0" + std::to_string(value) : std::to_string(value),
                 Rect{x, y, cellW, cellH}, 7, used ? theme.accentText : theme.textSecondary,
                 TextAlign::Center, VAlign::Middle, false, true, 1.0f, false);
    }
    ui_.text("号码表显示当前使用区段 · 抽取后高亮本次用到的格子",
             Rect{gridX, content.y + 112.0f, 244.0f, 16.0f}, 7, theme.textMuted,
             TextAlign::Left, VAlign::Middle, false, false, 1.0f, true);
    const Rect tableLink{gridX, content.y + 134.0f, 140.0f, 22.0f};
    const bool tableHover = ui_.hovered(tableLink);
    ui_.text("查看完整号码表", tableLink, 9, tableHover ? theme.accent : theme.textMuted,
             TextAlign::Left, VAlign::Middle, false, false, 1.0f, false);
    ui_.icon(Icon::ChevronRight, Rect{tableLink.right() - 6.0f, tableLink.cy() - 6.0f,
                                      12.0f, 12.0f},
             tableHover ? theme.accent : theme.textMuted, 1.2f);
    if (tableHover) {
        ui_.setPointerCursor();
        if (ui_.mousePressed()) {
            openTableModal();
        }
    }
}

void App::drawFormulaConfig(const Rect &content)
{
    const UITheme &theme = ui_.theme();
    ui_.text("抽取人数", Rect{content.x, content.y + 2.0f, 120.0f, 16.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    if (ui_.intField("formula.count", Rect{content.x, content.y + 21.0f, 144.0f, 38.0f},
                     data_.settings.drawCount, kMinDrawCount, kMaxDrawCount, 1, 12,
                     true)) {
        markDirty();
    }
    const bool repeatAllowed = !data_.settings.roundLimitEnabled;
    bool allowRepeat = data_.settings.allowRepeat;
    if (ui_.checkbox("formula.repeat",
                     Rect{content.x + 160.0f, content.y + 28.0f, 160.0f, 24.0f},
                     "允许重复", allowRepeat && repeatAllowed, repeatAllowed)) {
        data_.settings.allowRepeat = !data_.settings.allowRepeat;
        markDirty();
    }
    if (!repeatAllowed) {
        ui_.icon(Icon::Lock, Rect{content.x + 304.0f, content.y + 32.0f, 14.0f, 14.0f},
                 theme.textMuted, 1.2f);
    }

    ui_.text("公式预设", Rect{content.x, content.y + 70.0f, 100.0f, 16.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    const float chipY = content.y + 90.0f;
    float chipX = content.x;
    for (int i = 0; i < Formula::presetCount(); ++i) {
        const std::string label = Formula::presetName(i);
        const float chipW = i == 3 ? 88.0f : 78.0f;
        const Rect chip{chipX, chipY, chipW, 30.0f};
        const bool active = data_.settings.formulaPreset == i;
        const bool hover = ui_.hovered(chip);
        const float hoverValue = ui_.hoverAmount("formula.preset:" + std::to_string(i),
                                                 hover);
        ui_.roundRect(chip, 8.0f,
                      active ? withAlpha(theme.accent, 26)
                             : withAlpha(theme.panelStrong,
                                         static_cast<int>(140 + hoverValue * 60.0f)));
        ui_.roundRectOutline(chip, 8.0f,
                             active ? withAlpha(theme.accent, 90)
                                    : withAlpha(theme.inputBorder, 190),
                             1.0f);
        ui_.text(label, chip, 9, active ? theme.accent : theme.textSecondary,
                 TextAlign::Center, VAlign::Middle, active, false, 1.0f, false);
        if (hover) {
            ui_.setPointerCursor();
            if (ui_.mousePressed() && !active) {
                data_.settings.formulaPreset = i;
                ensureFormulaValid();
                markDirty();
            }
        }
        chipX += chipW + 6.0f;
    }

    ui_.text("每轮抽取人数和去重规则与其他方式一致。", Rect{content.x, content.y + 134.0f,
                                                         330.0f, 20.0f},
             8, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
    const float formulaRightW = 252.0f;
    const float formulaRightX = content.right() - formulaRightW;
    ui_.fill(Rect{formulaRightX - 20.0f, content.y + 2.0f, 1.0f, content.h - 10.0f},
             theme.divider);

    const float rightX = formulaRightX;
    const float rightW = formulaRightW;
    const bool formulaOk = ensureFormulaValid();
    const Rect expressionBox{rightX, content.y, rightW, 66.0f};
    ui_.subCard(expressionBox, 10.0f, true);
    if (!formulaOk) {
        ui_.roundRectOutline(expressionBox, 10.0f, withAlpha(theme.danger, 170), 1.2f);
    }
    ui_.text(formulaOk ? "当前公式" : "公式错误", Rect{rightX + 12.0f, content.y + 7.0f,
                                                     120.0f, 15.0f},
             8, formulaOk ? theme.textMuted : theme.danger, TextAlign::Left,
             VAlign::Middle, true, false, 1.0f, false);
    ui_.paragraph(formulaOk ? currentFormulaExpression() : formulaError_,
                  Rect{rightX + 12.0f, content.y + 23.0f, rightW - 24.0f, 36.0f}, 8,
                  formulaOk ? theme.textSecondary : theme.danger, false, true, 1.0f,
                  1.0f);

    std::string sampleText;
    if (formulaOk) {
        for (int i = 0; i < 5; ++i) {
            const double value = activeFormula_.evaluate(20261107.0, i * 3 + 1, 24.0, 1.0);
            char buffer[32];
            std::snprintf(buffer, sizeof(buffer), "%.3f", value);
            if (i > 0) {
                sampleText += "  ·  ";
            }
            sampleText += buffer;
        }
    } else {
        sampleText = "修正公式后才能开始抽取";
    }
    ui_.text("采样", Rect{rightX, content.y + 72.0f, 40.0f, 16.0f}, 8, theme.textMuted,
             TextAlign::Left, VAlign::Middle, false, false, 1.0f, false);
    ui_.text(sampleText, Rect{rightX + 32.0f, content.y + 72.0f, rightW - 32.0f, 16.0f},
             8, formulaOk ? theme.textSecondary : theme.danger, TextAlign::Left,
             VAlign::Middle, false, true, 1.0f, true);
    ButtonOptions editOptions;
    editOptions.style = ButtonStyle::Soft;
    editOptions.icon = Icon::Wand;
    editOptions.fontSize = 9;
    if (ui_.button("formula.edit", Rect{rightX, content.y + 98.0f, 104.0f, 30.0f},
                   "编辑公式", editOptions)) {
        openFormulaEditor();
    }
    ui_.text(data_.settings.formulaPreset == 3 ? "自定义公式" : "预设公式",
             Rect{rightX + 116.0f, content.y + 98.0f, 140.0f, 30.0f}, 8,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
}

// ---------------------------------------------------------------------------
// Draw actions
// ---------------------------------------------------------------------------

void App::switchPage(int page)
{
    page = std::clamp(page, 0, 2);
    if (page != 0 && rolling_.rolling) {
        cancelRolling();
    }
    ui_.clearFocus(true);
    dragScroll_ = DragScrollState{};
    page_ = page;
    data_.settings.page = page_;
    markDirty();
}

void App::switchMode(int mode)
{
    mode = std::clamp(mode, 0, 2);
    if (mode == mode_) {
        return;
    }
    if (rolling_.rolling) {
        cancelRolling();
    }
    mode_ = mode;
    data_.settings.mode = mode_;
    ensureFormulaValid();
    markDirty();
}

void App::startRolling()
{
    if (rolling_.rolling) {
        return;
    }
    if (data_.roster.empty()) {
        toast("名单为空，请先在设置中添加姓名", kToneWarning);
        return;
    }
    if (enabledRosterCount(data_) <= 0) {
        toast("没有已启用的成员，请先在名单管理中启用", kToneWarning);
        return;
    }
    const bool wasComplete = isRoundComplete(data_);
    if (!prepareRoundForDraw(data_)) {
        toast("没有可以抽取的人", kToneWarning);
        return;
    }
    if (wasComplete) {
        toast("新一轮已开始 · 第 " + std::to_string(data_.round.number) + " 轮",
              kToneSuccess);
    }
    std::vector<int> ids = eligiblePersonIds(data_);
    if (ids.empty()) {
        toast("本轮没有可抽的候选人了", kToneWarning);
        return;
    }
    std::mt19937 rng(static_cast<std::uint32_t>(splitMix64(rngState_)));
    std::shuffle(ids.begin(), ids.end(), rng);
    rolling_.rolling = true;
    rolling_.ids = std::move(ids);
    rolling_.index = static_cast<int>(rng() % rolling_.ids.size());
    rolling_.previousName.clear();
    const Person *person =
        findPersonById(data_, rolling_.ids[static_cast<std::size_t>(rolling_.index)]);
    rolling_.currentName = person ? person->name : "";
    rolling_.animStart = now_;
    rolling_.nextTick = now_ + drawIntervalMs() / 1000.0;
    lastResult_ = DrawResult{};
    confetti_.clear();
}

void App::stopRolling()
{
    if (!rolling_.rolling || rolling_.ids.empty()) {
        return;
    }
    const int index = std::clamp(rolling_.index, 0, static_cast<int>(rolling_.ids.size()) - 1);
    const int personId = rolling_.ids[static_cast<std::size_t>(index)];
    const Person *person = findPersonById(data_, personId);
    rolling_.rolling = false;
    if (!person) {
        cancelRolling();
        return;
    }

    DrawResult result;
    result.valid = true;
    result.mode = 0;
    result.round = data_.round.number;
    result.personIds.push_back(personId);
    result.names.push_back(person->name);
    result.detail = "手动暂停";
    result.revealTime = now_;
    commitDrawResult(std::move(result));
}

void App::cancelRolling()
{
    rolling_.rolling = false;
    rolling_.ids.clear();
    rolling_.previousName.clear();
    rolling_.currentName.clear();
    confetti_.clear();
}

void App::performMultiDraw()
{
    if (mode_ == 0) {
        startRolling();
        return;
    }
    if (data_.roster.empty()) {
        toast("名单为空，请先在设置中添加姓名", kToneWarning);
        return;
    }
    if (enabledRosterCount(data_) <= 0) {
        toast("没有已启用的成员，请先在名单管理中启用", kToneWarning);
        return;
    }
    if (mode_ == 2 && !ensureFormulaValid()) {
        toast("公式有错误，请先修正公式", kToneError);
        return;
    }
    const bool wasComplete = isRoundComplete(data_);
    if (!prepareRoundForDraw(data_)) {
        toast("没有可以抽取的人", kToneWarning);
        return;
    }
    if (wasComplete) {
        toast("新一轮已开始 · 第 " + std::to_string(data_.round.number) + " 轮",
              kToneSuccess);
    }
    if (mode_ == 1) {
        drawFromNumberTable();
    } else {
        drawFromFormula();
    }
}

void App::drawFromNumberTable()
{
    if (numberTable_.values.size() != 100) {
        generateNumberTable(false);
    }
    std::vector<int> eligible = eligiblePersonIds(data_);
    if (eligible.empty()) {
        toast("本轮没有可抽的候选人了", kToneWarning);
        return;
    }
    const bool repeatAllowed = data_.settings.allowRepeat && !data_.settings.roundLimitEnabled;
    int requested = std::clamp(data_.settings.drawCount, kMinDrawCount, kMaxDrawCount);
    if (data_.settings.roundLimitEnabled) {
        const int remaining = remainingPickedSlots(data_);
        if (requested > remaining) {
            requested = remaining;
            toast("本轮只剩 " + std::to_string(remaining) + " 次抽取机会，已自动调整人数",
                  kToneWarning);
        }
    }
    if (!repeatAllowed && requested > static_cast<int>(eligible.size())) {
        requested = static_cast<int>(eligible.size());
        toast("本轮可抽人数不足，已调整为 " + std::to_string(requested) + " 人",
              kToneWarning);
    }
    if (requested <= 0) {
        return;
    }

    const int startCursor = numberTable_.cursor;
    numberTable_.lastStartCursor = startCursor;
    numberTable_.lastUsedCells.clear();
    DrawResult result;
    result.valid = true;
    result.mode = 1;
    result.round = data_.round.number;
    result.seed = numberTable_.seed;
    std::vector<int> pool = eligible;
    std::string numbers;
    for (int i = 0; i < requested; ++i) {
        const int cursor = (startCursor + i) % 100;
        const int cellValue = numberTable_.values[static_cast<std::size_t>(cursor)];
        const int poolSize = static_cast<int>(pool.size());
        if (poolSize <= 0) {
            break;
        }
        const int index = cellValue % poolSize;
        const int personId = pool[static_cast<std::size_t>(index)];
        const Person *person = findPersonById(data_, personId);
        if (!person) {
            continue;
        }
        result.personIds.push_back(personId);
        result.names.push_back(person->name);
        result.tableCells.push_back(cursor);
        numberTable_.lastUsedCells.push_back(cursor);
        if (!numbers.empty()) {
            numbers += " · ";
        }
        char buffer[16];
        std::snprintf(buffer, sizeof(buffer), "%02d", cellValue);
        numbers += buffer;
        if (!repeatAllowed) {
            pool.erase(pool.begin() + index);
        }
    }
    if (result.names.empty()) {
        return;
    }
    numberTable_.cursor = (startCursor + static_cast<int>(result.names.size())) % 100;
    result.detail = "号码 " + numbers;
    result.revealTime = now_;
    commitDrawResult(std::move(result));
}

void App::drawFromFormula()
{
    if (!ensureFormulaValid()) {
        return;
    }
    std::vector<int> eligible = eligiblePersonIds(data_);
    if (eligible.empty()) {
        toast("本轮没有可抽的候选人了", kToneWarning);
        return;
    }
    const bool repeatAllowed = data_.settings.allowRepeat && !data_.settings.roundLimitEnabled;
    int requested = std::clamp(data_.settings.drawCount, kMinDrawCount, kMaxDrawCount);
    if (data_.settings.roundLimitEnabled) {
        const int remaining = remainingPickedSlots(data_);
        if (requested > remaining) {
            requested = remaining;
            toast("本轮只剩 " + std::to_string(remaining) + " 次抽取机会，已自动调整人数",
                  kToneWarning);
        }
    }
    if (!repeatAllowed && requested > static_cast<int>(eligible.size())) {
        requested = static_cast<int>(eligible.size());
        toast("本轮可抽人数不足，已调整为 " + std::to_string(requested) + " 人",
              kToneWarning);
    }
    if (requested <= 0) {
        return;
    }

    std::uint64_t seedState = rngState_ ^ static_cast<std::uint64_t>(now_ * 1000.0);
    const std::uint32_t seed =
        100000U + static_cast<std::uint32_t>(splitMix64(seedState) % 900000ULL);
    lastResult_ = DrawResult{};
    std::vector<int> pool = eligible;
    DrawResult result;
    result.valid = true;
    result.mode = 2;
    result.round = data_.round.number;
    result.seed = seed;
    for (int i = 0; i < requested; ++i) {
        if (pool.empty()) {
            break;
        }
        const double value = activeFormula_.evaluate(
            static_cast<double>(seed), static_cast<double>(i * 7 + 3),
            static_cast<double>(pool.size()), 1.0);
        const int index = Formula::mapToIndex(value, static_cast<int>(pool.size()),
                                              seedState ^ static_cast<std::uint64_t>(i));
        const int personId = pool[static_cast<std::size_t>(index)];
        const Person *person = findPersonById(data_, personId);
        if (!person) {
            continue;
        }
        result.personIds.push_back(personId);
        result.names.push_back(person->name);
        result.formulaValues.push_back(value);
        if (!repeatAllowed) {
            pool.erase(pool.begin() + index);
        }
    }
    if (result.names.empty()) {
        return;
    }
    result.detail = "公式种子 " + std::to_string(seed);
    result.revealTime = now_;
    commitDrawResult(std::move(result));
}

void App::commitDrawResult(DrawResult result)
{
    if (result.names.empty()) {
        return;
    }
    recordRoundPicks(data_, result.personIds);
    HistoryEntry entry;
    entry.time = nowSeconds();
    entry.round = result.round;
    entry.mode = result.mode;
    entry.names = result.names;
    entry.detail = result.detail;
    appendHistory(data_, entry);
    lastResult_ = std::move(result);
    lastResult_.revealTime = now_;
    const Rect stage = drawStageRect();
    int confettiCount = std::clamp(static_cast<int>(lastResult_.names.size()) * 7, 22, 70);
    spawnConfetti(stage, confettiCount);
    if (isRoundComplete(data_)) {
        toast("本轮已完成 · 下次抽取将自动开启新一轮", kToneSuccess);
    }
    markDirty();
}

void App::finishRoundNow(bool askConfirmation)
{
    if (!data_.settings.roundLimitEnabled) {
        toast("轮次限制尚未开启", kToneInfo);
        return;
    }
    if (askConfirmation) {
        openConfirm(ConfirmAction::EndRound, "结束本轮？",
                    "本轮已抽取 " + std::to_string(countPickedInRound(data_)) + " / " +
                        std::to_string(roundGoal(data_)) +
                        " 人。结束后会清空本轮标记，并开始新一轮。",
                    "开始新一轮", false);
        return;
    }
    cancelRolling();
    advanceRound(data_);
    lastResult_ = DrawResult{};
    confetti_.clear();
    markDirty();
    toast("新一轮已开始 · 第 " + std::to_string(data_.round.number) + " 轮",
          kToneSuccess);
}

void App::openConfirm(ConfirmAction action, const std::string &title,
                      const std::string &message, const std::string &confirmLabel,
                      bool danger)
{
    ui_.clearFocus(true);
    ui_.setInputBlocked(true);
    modal_ = ModalState{};
    modal_.kind = ModalKind::Confirm;
    modal_.action = action;
    modal_.title = title;
    modal_.message = message;
    modal_.confirmLabel = confirmLabel;
    modal_.danger = danger;
    modalOpenedThisFrame_ = true;
}

void App::performConfirmAction()
{
    const ConfirmAction action = modal_.action;
    modal_ = ModalState{};
    ui_.setInputBlocked(false);
    switch (action) {
    case ConfirmAction::EndRound:
        finishRoundNow(false);
        break;
    case ConfirmAction::ClearRoster:
        clearRosterNow();
        break;
    case ConfirmAction::ClearHistory:
        clearHistory(data_);
        lastResult_ = DrawResult{};
        markDirty();
        toast("抽取记录已清空", kToneSuccess);
        break;
    case ConfirmAction::ResetAppearance:
        resetAppearance();
        toast("外观已恢复默认", kToneSuccess);
        break;
    case ConfirmAction::None:
    default:
        break;
    }
}

void App::generateNumberTable(bool notify)
{
    std::uint64_t state = rngState_ ^
                          (static_cast<std::uint64_t>(data_.settings.randomFactor + 1) *
                           0x9E3779B97F4A7C15ULL) ^
                          SDL_GetTicksNS();
    const std::uint64_t seed = splitMix64(state);
    numberTable_.values.resize(100);
    numberTable_.seed = seed;
    numberTable_.factor = data_.settings.randomFactor;
    numberTable_.cursor = 0;
    numberTable_.lastStartCursor = -1;
    numberTable_.lastUsedCells.clear();
    std::uint64_t local = seed;
    for (int &value : numberTable_.values) {
        value = static_cast<int>(splitMix64(local) % 100ULL);
    }
    rngState_ = seed;
    if (notify) {
        toast("号码表已生成 · 种子 " + formatSeedHex(seed), kToneSuccess);
    }
}

void App::addNameFromInput()
{
    std::string name = trimName(addNameBuffer_);
    if (name.empty()) {
        toast("请输入姓名", kToneWarning);
        ui_.requestFocus("roster.add");
        return;
    }
    std::string reason;
    if (!addRosterName(data_, name, reason)) {
        toast(reason, kToneError);
        ui_.requestFocus("roster.add");
        return;
    }
    addNameBuffer_.clear();
    markDirty();
    saveNow(false);
    ui_.requestFocus("roster.add");
}

void App::importNamesFromText(const std::string &text)
{
    if (rolling_.rolling) {
        cancelRolling();
    }

    const std::vector<std::vector<std::string>> rows = parseCsvRows(text);
    if (!rows.empty()) {
        int nameColumn = -1;
        int enabledColumn = -1;
        for (int i = 0; i < static_cast<int>(rows.front().size()); ++i) {
            const std::string token = toLowerAscii(trim(rows.front()[static_cast<size_t>(i)]));
            if (token == "姓名" || token == "名字" || token == "name") {
                nameColumn = i;
            } else if (token == "启用" || token == "状态" || token == "enabled") {
                enabledColumn = i;
            }
        }
        if (nameColumn >= 0) {
            int imported = 0;
            int skipped = 0;
            int tooLong = 0;
            int disabledCount = 0;
            for (size_t rowIndex = 1; rowIndex < rows.size(); ++rowIndex) {
                const auto &row = rows[rowIndex];
                if (nameColumn >= static_cast<int>(row.size())) {
                    ++skipped;
                    continue;
                }
                std::string name = trimName(row[static_cast<size_t>(nameColumn)]);
                if (name.empty()) {
                    ++skipped;
                    continue;
                }
                if (utf8Length(name) > kMaxNameCodepoints) {
                    ++tooLong;
                    continue;
                }
                std::string reason;
                if (!addRosterName(data_, name, reason)) {
                    ++skipped;
                    continue;
                }
                ++imported;
                if (enabledColumn >= 0 &&
                    enabledColumn < static_cast<int>(row.size()) &&
                    isDisabledToken(row[static_cast<size_t>(enabledColumn)])) {
                    Person *person = findPersonByName(data_, name);
                    if (person) {
                        person->enabled = false;
                        ++disabledCount;
                    }
                }
            }
            if (imported == 0) {
                toast("没有导入新的姓名（重复或无效）", kToneWarning);
                return;
            }
            std::string message = "已导入 " + std::to_string(imported) + " 个姓名";
            if (disabledCount > 0) {
                message += "，其中 " + std::to_string(disabledCount) + " 个已停用";
            }
            if (skipped > 0) {
                message += "，跳过 " + std::to_string(skipped) + " 个重复项";
            }
            if (tooLong > 0) {
                message += "，" + std::to_string(tooLong) + " 个过长";
            }
            toast(message, kToneSuccess);
            markDirty();
            saveNow(false);
            return;
        }
    }

    std::vector<std::string> names = splitNames(text);
    if (!names.empty() && isRosterHeaderToken(names.front())) {
        names.erase(names.begin());
    }
    if (names.empty()) {
        toast("没有找到可导入的姓名", kToneWarning);
        return;
    }
    int skipped = 0;
    int tooLong = 0;
    const int imported = importRosterNames(data_, names, skipped, tooLong);
    if (imported == 0) {
        toast("没有导入新的姓名（重复或无效）", kToneWarning);
        return;
    }
    std::string message = "已导入 " + std::to_string(imported) + " 个姓名";
    if (skipped > 0) {
        message += "，跳过 " + std::to_string(skipped) + " 个重复项";
    }
    if (tooLong > 0) {
        message += "，" + std::to_string(tooLong) + " 个过长";
    }
    toast(message, kToneSuccess);
    markDirty();
    saveNow(false);
}

void App::removeRosterIndex(std::size_t index)
{
    if (index >= data_.roster.size()) {
        return;
    }
    if (rolling_.rolling) {
        cancelRolling();
    }
    const std::string name = data_.roster[index].name;
    if (!removeRosterAt(data_, index)) {
        return;
    }
    markDirty();
    saveNow(false);
    toast("已移除「" + name + "」", kToneInfo);
}

void App::clearRosterNow()
{
    if (rolling_.rolling) {
        cancelRolling();
    }
    clearRoster(data_);
    addNameBuffer_.clear();
    lastResult_ = DrawResult{};
    confetti_.clear();
    markDirty();
    saveNow(false);
    toast("名单已清空，可以重新添加成员", kToneSuccess);
}

// ---------------------------------------------------------------------------
// Wallpaper
// ---------------------------------------------------------------------------

SDL_Texture *App::getBuiltinWallpaper(int index)
{
    index = std::clamp(index, 0, 3);
    if (builtinWallpapers_[index]) {
        return builtinWallpapers_[index];
    }

    struct Preset {
        SDL_Color top;
        SDL_Color bottom;
        SDL_Color glowA;
        SDL_Color glowB;
        float strengthA;
        float strengthB;
        bool stars;
    };
    static const Preset presets[4] = {
        {rgba(219, 234, 255), rgba(255, 244, 232), rgba(146, 188, 255),
         rgba(255, 205, 164), 0.45f, 0.36f, false},
        {rgba(226, 247, 239), rgba(236, 243, 255), rgba(143, 225, 199),
         rgba(167, 193, 255), 0.48f, 0.38f, false},
        {rgba(255, 232, 221), rgba(255, 242, 247), rgba(255, 190, 155),
         rgba(255, 195, 218), 0.45f, 0.4f, false},
        {rgba(12, 18, 32), rgba(29, 25, 66), rgba(72, 103, 255),
         rgba(160, 92, 255), 0.28f, 0.24f, true},
    };
    const Preset &preset = presets[index];
    const int width = 960;
    const int height = 600;
    SDL_Surface *surface =
        SDL_CreateSurface(width, height, SDL_PIXELFORMAT_ARGB8888);
    if (!surface) {
        return nullptr;
    }
    if (SDL_MUSTLOCK(surface)) {
        SDL_LockSurface(surface);
    }
    const SDL_PixelFormatDetails *details = SDL_GetPixelFormatDetails(surface->format);
    const int pitch = surface->pitch;
    auto *pixels = static_cast<Uint8 *>(surface->pixels);
    const float glowRadiusA = static_cast<float>(width) * 0.55f;
    const float glowRadiusB = static_cast<float>(width) * 0.48f;
    const float ax = index == 3 ? width * 0.25f : width * 0.78f;
    const float ay = index == 3 ? height * 0.26f : height * 0.22f;
    const float bx = index == 3 ? width * 0.8f : width * 0.18f;
    const float by = index == 3 ? height * 0.75f : height * 0.82f;

    for (int y = 0; y < height; ++y) {
        auto *row = reinterpret_cast<Uint32 *>(pixels + y * pitch);
        for (int x = 0; x < width; ++x) {
            const float fx = static_cast<float>(x) / static_cast<float>(width);
            const float fy = static_cast<float>(y) / static_cast<float>(height);
            const float t = std::clamp(fx * 0.54f + fy * 0.46f, 0.0f, 1.0f);
            float r = preset.top.r + (preset.bottom.r - preset.top.r) * t;
            float g = preset.top.g + (preset.bottom.g - preset.top.g) * t;
            float b = preset.top.b + (preset.bottom.b - preset.top.b) * t;

            const float da = ((x - ax) * (x - ax) + (y - ay) * (y - ay)) /
                             (2.0f * glowRadiusA * glowRadiusA);
            const float fa = std::exp(-da) * preset.strengthA;
            r += (preset.glowA.r - r) * fa;
            g += (preset.glowA.g - g) * fa;
            b += (preset.glowA.b - b) * fa;

            const float db = ((x - bx) * (x - bx) + (y - by) * (y - by)) /
                             (2.0f * glowRadiusB * glowRadiusB);
            const float fb = std::exp(-db) * preset.strengthB;
            r += (preset.glowB.r - r) * fb;
            g += (preset.glowB.g - g) * fb;
            b += (preset.glowB.b - b) * fb;

            const float dx = fx - 0.5f;
            const float dy = fy - 0.5f;
            const float vignette =
                1.0f - 0.12f * std::clamp(dx * dx * 1.15f + dy * dy * 1.3f, 0.0f, 1.0f);
            r *= vignette;
            g *= vignette;
            b *= vignette;

            std::uint64_t noiseState =
                static_cast<std::uint64_t>(x + 1) * 0x9E3779B97F4A7C15ULL ^
                static_cast<std::uint64_t>(y + 1) * 0xBF58476D1CE4E5B9ULL;
            const int noise = static_cast<int>(splitMix64(noiseState) % 5ULL) - 2;
            r += static_cast<float>(noise);
            g += static_cast<float>(noise);
            b += static_cast<float>(noise);
            const auto rr = static_cast<Uint8>(std::clamp(r, 0.0f, 255.0f));
            const auto gg = static_cast<Uint8>(std::clamp(g, 0.0f, 255.0f));
            const auto bb = static_cast<Uint8>(std::clamp(b, 0.0f, 255.0f));
            row[x] = SDL_MapRGBA(details, nullptr, rr, gg, bb, 255);
        }
    }

    if (preset.stars) {
        std::uint64_t starState = 0x51ED270D12345678ULL;
        for (int i = 0; i < 150; ++i) {
            const int x = static_cast<int>(splitMix64(starState) % width);
            const int y = static_cast<int>(splitMix64(starState) % height);
            const int brightness = 120 + static_cast<int>(splitMix64(starState) % 110);
            auto *row = reinterpret_cast<Uint32 *>(pixels + y * pitch);
            const SDL_Color star = rgba(brightness + 60, brightness + 60,
                                        std::min(255, brightness + 80), 255);
            row[x] = SDL_MapRGBA(details, nullptr, star.r, star.g, star.b, 255);
            if (i % 7 == 0 && x + 1 < width) {
                row[x + 1] = SDL_MapRGBA(details, nullptr, star.r, star.g, star.b, 255);
            }
        }
    }
    if (SDL_MUSTLOCK(surface)) {
        SDL_UnlockSurface(surface);
    }
    SDL_Texture *texture = ui_.createTextureFromSurface(surface);
    SDL_DestroySurface(surface);
    if (texture) {
        SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
    }
    builtinWallpapers_[index] = texture;
    return texture;
}

void App::destroyWallpapers()
{
    for (auto &texture : builtinWallpapers_) {
        if (texture) {
            SDL_DestroyTexture(texture);
            texture = nullptr;
        }
    }
    if (customWallpaperTexture_) {
        SDL_DestroyTexture(customWallpaperTexture_);
        customWallpaperTexture_ = nullptr;
    }
    customWallpaperLoadedPath_.clear();
}

void App::ensureWallpaperReady()
{
    if (data_.settings.wallpaper != 4) {
        return;
    }
    if (data_.settings.customWallpaper.empty()) {
        data_.settings.wallpaper = 0;
        return;
    }
    if (customWallpaperTexture_ &&
        customWallpaperLoadedPath_ == data_.settings.customWallpaper) {
        return;
    }
    if (customWallpaperLoadFailed_ &&
        customWallpaperLoadedPath_ == data_.settings.customWallpaper) {
        return;
    }
    setCustomWallpaper(data_.settings.customWallpaper, false);
}

void App::setWallpaper(int index)
{
    index = std::clamp(index, 0, 3);
    if (data_.settings.wallpaper == index && data_.settings.customWallpaper.empty()) {
        return;
    }
    data_.settings.wallpaper = index;
    data_.settings.customWallpaper.clear();
    customWallpaperLoadFailed_ = false;
    if (index >= 0) {
        getBuiltinWallpaper(index);
    }
    markDirty();
    static const char *names[] = {"晨雾蓝", "青岚", "暖霞", "星夜"};
    toast(std::string("壁纸已切换为「") + names[index] + "」", kToneSuccess);
}

bool App::setCustomWallpaper(const std::string &path, bool notify)
{
    if (path.empty()) {
        return false;
    }
    const std::filesystem::path filePath = pathFromUtf8(path);
    std::error_code fileError;
    if (!std::filesystem::exists(filePath, fileError) || fileError) {
        customWallpaperLoadFailed_ = true;
        if (notify) {
            toast("图片文件不存在或无法访问", kToneError);
        }
        return false;
    }
    std::ifstream imageFile(filePath, std::ios::binary);
    if (!imageFile) {
        customWallpaperLoadFailed_ = true;
        SDL_Log("Wallpaper open failed: %s", path.c_str());
        if (notify) {
            toast("无法读取图片「" + displayFileName(path) +
                      "」：没有读取权限或文件被其他程序占用",
                  kToneError);
        }
        return false;
    }
    std::vector<Uint8> bytes((std::istreambuf_iterator<char>(imageFile)),
                             std::istreambuf_iterator<char>());
    if (bytes.empty()) {
        customWallpaperLoadFailed_ = true;
        if (notify) {
            toast("图片文件为空", kToneError);
        }
        return false;
    }
    SDL_IOStream *stream = SDL_IOFromConstMem(bytes.data(), bytes.size());
    SDL_Texture *texture =
        stream ? IMG_LoadTexture_IO(renderer_, stream, true) : nullptr;
    if (!texture) {
        customWallpaperLoadFailed_ = true;
        SDL_Log("Wallpaper decode failed: %s (%s)", path.c_str(), SDL_GetError());
        if (notify) {
            toast(std::string("无法加载壁纸：") + SDL_GetError(), kToneError);
        }
        return false;
    }
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
    if (customWallpaperTexture_) {
        SDL_DestroyTexture(customWallpaperTexture_);
    }
    customWallpaperTexture_ = texture;
    customWallpaperLoadedPath_ = path;
    customWallpaperLoadFailed_ = false;
    data_.settings.wallpaper = 4;
    data_.settings.customWallpaper = path;
    markDirty();
    if (notify) {
        toast("自定义壁纸已应用", kToneSuccess);
    }
    return true;
}

void App::resetAppearance()
{
    data_.settings.theme = 0;
    data_.settings.accent = 0;
    data_.settings.wallpaper = 0;
    data_.settings.customWallpaper.clear();
    data_.settings.wallpaperOpacity = 100;
    data_.settings.panelOpacity = 94;
    markDirty();
}

// ---------------------------------------------------------------------------
// File dialogs and screenshots
// ---------------------------------------------------------------------------

namespace {
const SDL_DialogFileFilter kImageFilters[] = {
    {"图片文件", "png;jpg;jpeg;bmp;webp;gif"},
};
const SDL_DialogFileFilter kRosterFilters[] = {
    {"名单文件", "txt;csv;md"},
    {"所有文件", "*"},
};
const SDL_DialogFileFilter kCsvFilters[] = {
    {"CSV 文件", "csv"},
};
const SDL_DialogFileFilter kTxtFilters[] = {
    {"文本文件", "txt"},
};
} // namespace

void App::openFileDialog(int action)
{
    auto *userdata = new DialogUserData{this, action};
    switch (action) {
    case FileActionWallpaper:
        SDL_ShowOpenFileDialog(fileDialogCallback, userdata, window_, kImageFilters, 1,
                               dataDir_.c_str(), false);
        break;
    case FileActionImportRoster:
        SDL_ShowOpenFileDialog(fileDialogCallback, userdata, window_, kRosterFilters, 2,
                               dataDir_.c_str(), false);
        break;
    case FileActionExportRoster:
    case FileActionExportHistory:
        SDL_ShowSaveFileDialog(fileDialogCallback, userdata, window_, kCsvFilters, 1,
                               dataDir_.c_str());
        break;
    case FileActionExportRosterTxt:
        SDL_ShowSaveFileDialog(fileDialogCallback, userdata, window_, kTxtFilters, 1,
                               dataDir_.c_str());
        break;
    default:
        delete userdata;
        break;
    }
}

void SDLCALL App::fileDialogCallback(void *userdata, const char *const *filelist,
                                     int filter)
{
    (void)filter;
    auto *data = static_cast<DialogUserData *>(userdata);
    if (!data || !data->app) {
        delete data;
        return;
    }
    if (!filelist) {
        data->app->enqueueFileResult(data->action, {}, SDL_GetError(), false);
    } else if (!filelist[0]) {
        data->app->enqueueFileResult(data->action, {}, {}, true);
    } else {
        data->app->enqueueFileResult(data->action, filelist[0], {}, false);
    }
    delete data;
}

void App::enqueueFileResult(int action, std::string path, std::string error, bool canceled)
{
    std::lock_guard<std::mutex> lock(dialogMutex_);
    dialogResults_.push_back(FileDialogResult{action, std::move(path), std::move(error),
                                              canceled});
}

void App::processFileResults()
{
    std::vector<FileDialogResult> results;
    {
        std::lock_guard<std::mutex> lock(dialogMutex_);
        results.swap(dialogResults_);
    }
    for (const auto &result : results) {
        if (result.canceled) {
            continue;
        }
        if (!result.error.empty()) {
            SDL_Log("File dialog action %d failed: %s", result.action,
                    result.error.c_str());
            if (result.action == FileActionImportRoster ||
                result.action == FileActionWallpaper) {
                toast("文件对话框无法打开：" + result.error +
                          "。也可以把文件直接拖入窗口。",
                      kToneError);
            } else {
                toast("保存对话框失败：" + result.error + "。请换一个位置后重试",
                      kToneError);
            }
            continue;
        }
        if (result.path.empty()) {
            continue;
        }
        switch (result.action) {
        case FileActionWallpaper:
            setCustomWallpaper(result.path, true);
            break;
        case FileActionImportRoster: {
            std::string text;
            std::string error;
            if (readTextFile(pathFromUtf8(result.path), text, error)) {
                std::string decoded;
                if (decodeTextBytes(text, decoded)) {
                    text = std::move(decoded);
                }
                importNamesFromText(text);
            } else {
                SDL_Log("Import failed: %s (%s)", result.path.c_str(), error.c_str());
                toast("无法读取「" + displayFileName(result.path) +
                          "」：没有读取权限或文件正被占用。请关闭占用程序，或先复制到「文档」再试",
                      kToneError);
            }
            break;
        }
        case FileActionExportRoster: {
            std::string csv = "\xEF\xBB\xBF序号,姓名,启用\r\n";
            for (std::size_t i = 0; i < data_.roster.size(); ++i) {
                csv += std::to_string(i + 1) + "," +
                       csvEscape(data_.roster[i].name) + "," +
                       (data_.roster[i].enabled ? "是" : "否") + "\r\n";
            }
            std::string error;
            const std::string path = withCsvExtension(result.path);
            if (writeTextFile(pathFromUtf8(path), csv, error)) {
                toast("名单已导出为 CSV", kToneSuccess);
            } else {
                SDL_Log("CSV export failed: %s (%s)", path.c_str(), error.c_str());
                toast("导出失败：目标位置没有写入权限，请换到「文档」目录后重试",
                      kToneError);
            }
            break;
        }
        case FileActionExportRosterTxt: {
            std::string text = "\xEF\xBB\xBF";
            for (const auto &person : data_.roster) {
                text += person.name + "\r\n";
            }
            std::string error;
            const std::string path = withTxtExtension(result.path);
            if (writeTextFile(pathFromUtf8(path), text, error)) {
                toast("名单已导出为 TXT", kToneSuccess);
            } else {
                SDL_Log("TXT export failed: %s (%s)", path.c_str(), error.c_str());
                toast("导出失败：目标位置没有写入权限，请换到「文档」目录后重试",
                      kToneError);
            }
            break;
        }
        case FileActionExportHistory: {
            std::string csv = "\xEF\xBB\xBF时间,轮次,方式,抽中人员,说明\r\n";
            for (auto it = data_.history.rbegin(); it != data_.history.rend(); ++it) {
                std::string names;
                for (std::size_t i = 0; i < it->names.size(); ++i) {
                    if (i > 0) {
                        names += "、";
                    }
                    names += it->names[i];
                }
                csv += csvEscape(formatFullDateTime(it->time)) + "," +
                       std::to_string(it->round) + "," +
                       csvEscape(modeName(it->mode)) + "," + csvEscape(names) + "," +
                       csvEscape(it->detail) + "\r\n";
            }
            std::string error;
            const std::string path = withCsvExtension(result.path);
            if (writeTextFile(pathFromUtf8(path), csv, error)) {
                toast("抽取记录已导出", kToneSuccess);
            } else {
                SDL_Log("History export failed: %s (%s)", path.c_str(), error.c_str());
                toast("导出失败：目标位置没有写入权限，请换到「文档」目录后重试",
                      kToneError);
            }
            break;
        }
        default:
            break;
        }
    }
}

bool App::saveScreenshotTo(const std::string &path)
{
    if (path.empty() || !renderer_) {
        return false;
    }
    const std::filesystem::path filePath = pathFromUtf8(path);
    std::error_code ec;
    if (filePath.has_parent_path()) {
        std::filesystem::create_directories(filePath.parent_path(), ec);
    }
    SDL_Surface *surface = SDL_RenderReadPixels(renderer_, nullptr);
    if (!surface) {
        return false;
    }
    bool ok = false;
    SDL_IOStream *stream = SDL_IOFromDynamicMem();
    if (stream && IMG_SavePNG_IO(surface, stream, false)) {
        const Sint64 size = SDL_GetIOSize(stream);
        if (size > 0 && SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET) >= 0) {
            std::vector<Uint8> bytes(static_cast<std::size_t>(size));
            const Sint64 read = SDL_ReadIO(stream, bytes.data(), bytes.size());
            if (read == size) {
                std::ofstream out(pathFromUtf8(path), std::ios::binary);
                if (out) {
                    out.write(reinterpret_cast<const char *>(bytes.data()),
                              static_cast<std::streamsize>(bytes.size()));
                    ok = out.good();
                }
            }
        }
    }
    if (stream) {
        SDL_CloseIO(stream);
    }
    SDL_DestroySurface(surface);
    return ok;
}

std::string App::screenshot()
{
    return dataDir_ + "/screenshots/点名_" + currentTimestampForFile() + ".png";
}

// ---------------------------------------------------------------------------
// Modals and notifications
// ---------------------------------------------------------------------------

void App::openTableModal()
{
    ui_.clearFocus(true);
    ui_.setInputBlocked(true);
    modal_ = ModalState{};
    modal_.kind = ModalKind::Table;
    modal_.title = "号码表";
    modalOpenedThisFrame_ = true;
}

void App::openBatchPaste()
{
    ui_.clearFocus(true);
    ui_.setInputBlocked(true);
    modal_ = ModalState{};
    modal_.kind = ModalKind::BatchPaste;
    modal_.title = "批量粘贴名单";
    modalOpenedThisFrame_ = true;
    batchPasteBuffer_.clear();
    batchPasteComposition_.clear();
    batchPasteCursor_ = 0;
    batchPasteScroll_ = 0.0f;
    batchPasteDragActive_ = false;
    batchPasteDragScrolling_ = false;
    batchPasteDragTotal_ = 0.0f;
    char *clipboard = SDL_GetClipboardText();
    if (clipboard) {
        std::string normalized = normalizeMultilineText(clipboard);
        SDL_free(clipboard);
        if (normalized.size() > 32768) {
            normalized.resize(32768);
        }
        batchPasteBuffer_ = std::move(normalized);
        batchPasteCursor_ = static_cast<int>(batchPasteBuffer_.size());
    }
    if (options_.demo && batchPasteBuffer_.empty()) {
        batchPasteBuffer_ =
            "陈子墨\n林清越\n沈知夏\n周亦辰\n苏念安\n许星辞\n顾言川\n江晚晴";
        batchPasteCursor_ = static_cast<int>(batchPasteBuffer_.size());
    }
    batchPasteCursorMovedAt_ = now_;
    if (window_) {
        SDL_StartTextInput(window_);
    }
}

void App::closeBatchPaste()
{
    if (window_) {
        SDL_StopTextInput(window_);
    }
    modal_ = ModalState{};
    batchPasteBuffer_.clear();
    batchPasteComposition_.clear();
    batchPasteCursor_ = 0;
    batchPasteScroll_ = 0.0f;
    batchPasteArea_ = Rect{};
    batchPasteDragActive_ = false;
    batchPasteDragScrolling_ = false;
    batchPasteDragTotal_ = 0.0f;
    ui_.setInputBlocked(false);
}

std::vector<std::string> App::batchPasteNames() const
{
    std::string text = normalizeMultilineText(batchPasteBuffer_);
    std::vector<std::string> names = splitNames(text);
    if (!names.empty() && isRosterHeaderToken(names.front())) {
        names.erase(names.begin());
    }
    names.erase(std::remove_if(names.begin(), names.end(),
                               [](const std::string &name) {
                                   return trim(name).empty();
                               }),
                names.end());
    return names;
}

void App::insertBatchPasteText(std::string_view raw)
{
    std::string normalized = normalizeMultilineText(raw);
    if (normalized.empty()) {
        return;
    }
    if (batchPasteBuffer_.size() + normalized.size() > 32768) {
        const size_t available = batchPasteBuffer_.size() < 32768
                                     ? 32768 - batchPasteBuffer_.size()
                                     : 0;
        normalized.resize(available);
        if (normalized.empty()) {
            toast("批量粘贴内容过长（上限约 32 KB）", kToneWarning);
            return;
        }
    }
    int cursor = std::clamp(batchPasteCursor_, 0, static_cast<int>(batchPasteBuffer_.size()));
    while (cursor > 0 && cursor < static_cast<int>(batchPasteBuffer_.size()) &&
           (static_cast<unsigned char>(batchPasteBuffer_[static_cast<std::size_t>(cursor)]) &
            0xC0) == 0x80) {
        --cursor;
    }
    batchPasteBuffer_.insert(static_cast<std::size_t>(cursor), normalized);
    batchPasteCursor_ = cursor + static_cast<int>(normalized.size());
    batchPasteComposition_.clear();
    batchPasteCursorMovedAt_ = now_;
}

void App::pasteClipboardToBatch()
{
    char *clipboard = SDL_GetClipboardText();
    if (!clipboard) {
        toast("无法读取剪贴板", kToneWarning);
        return;
    }
    const std::string text = clipboard;
    SDL_free(clipboard);
    if (normalizeMultilineText(text).empty()) {
        toast("剪贴板里没有可粘贴的文字", kToneWarning);
        return;
    }
    insertBatchPasteText(text);
}

void App::handleBatchPasteKey(const SDL_KeyboardEvent &event)
{
    if (!batchPasteBuffer_.empty()) {
        batchPasteCursor_ =
            std::clamp(batchPasteCursor_, 0,
                       static_cast<int>(batchPasteBuffer_.size()));
    } else {
        batchPasteCursor_ = 0;
    }
    const SDL_Keycode key = event.key;
    const SDL_Keymod mod = event.mod;
    const bool ctrl = (mod & SDL_KMOD_CTRL) != 0;
    if (ctrl && key == SDLK_V) {
        pasteClipboardToBatch();
        return;
    }
    if (ctrl && (key == SDLK_RETURN || key == SDLK_KP_ENTER)) {
        importBatchPaste();
        return;
    }
    auto lineStartOf = [&](int pos) {
        if (pos <= 0) {
            return 0;
        }
        const size_t found = batchPasteBuffer_.rfind('\n', static_cast<size_t>(pos - 1));
        return found == std::string::npos ? 0 : static_cast<int>(found + 1);
    };
    auto lineEndOf = [&](int pos) {
        const size_t found = batchPasteBuffer_.find('\n', static_cast<size_t>(pos));
        return found == std::string::npos ? static_cast<int>(batchPasteBuffer_.size())
                                          : static_cast<int>(found);
    };
    switch (key) {
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        insertBatchPasteText("\n");
        return;
    case SDLK_BACKSPACE: {
        if (batchPasteCursor_ <= 0) {
            return;
        }
        const int previous =
            static_cast<int>(utf8Prev(batchPasteBuffer_, batchPasteCursor_));
        batchPasteBuffer_.erase(static_cast<size_t>(previous),
                                static_cast<size_t>(batchPasteCursor_ - previous));
        batchPasteCursor_ = previous;
        batchPasteCursorMovedAt_ = now_;
        return;
    }
    case SDLK_DELETE: {
        if (batchPasteCursor_ >= static_cast<int>(batchPasteBuffer_.size())) {
            return;
        }
        const int next = static_cast<int>(
            utf8Next(batchPasteBuffer_, static_cast<size_t>(batchPasteCursor_)));
        batchPasteBuffer_.erase(static_cast<size_t>(batchPasteCursor_),
                                static_cast<size_t>(next - batchPasteCursor_));
        batchPasteCursorMovedAt_ = now_;
        return;
    }
    case SDLK_LEFT:
        batchPasteCursor_ =
            static_cast<int>(utf8Prev(batchPasteBuffer_, batchPasteCursor_));
        batchPasteCursorMovedAt_ = now_;
        return;
    case SDLK_RIGHT:
        batchPasteCursor_ =
            static_cast<int>(utf8Next(batchPasteBuffer_, batchPasteCursor_));
        batchPasteCursorMovedAt_ = now_;
        return;
    case SDLK_HOME:
        batchPasteCursor_ = lineStartOf(batchPasteCursor_);
        batchPasteCursorMovedAt_ = now_;
        return;
    case SDLK_END:
        batchPasteCursor_ = lineEndOf(batchPasteCursor_);
        batchPasteCursorMovedAt_ = now_;
        return;
    case SDLK_UP:
    case SDLK_DOWN: {
        const int currentStart = lineStartOf(batchPasteCursor_);
        const int column = batchPasteCursor_ - currentStart;
        if (key == SDLK_UP) {
            if (currentStart <= 0) {
                return;
            }
            const int previousEnd = currentStart - 1;
            const int previousStart = lineStartOf(previousEnd);
            batchPasteCursor_ =
                std::min(previousStart + column, previousEnd);
        } else {
            const int currentEnd = lineEndOf(batchPasteCursor_);
            if (currentEnd >= static_cast<int>(batchPasteBuffer_.size())) {
                return;
            }
            const int nextStart = currentEnd + 1;
            const int nextEnd = lineEndOf(nextStart);
            batchPasteCursor_ = std::min(nextStart + column, nextEnd);
        }
        while (batchPasteCursor_ > 0 &&
               batchPasteCursor_ < static_cast<int>(batchPasteBuffer_.size()) &&
               (static_cast<unsigned char>(
                    batchPasteBuffer_[static_cast<size_t>(batchPasteCursor_)]) &
                0xC0) == 0x80) {
            --batchPasteCursor_;
        }
        batchPasteCursorMovedAt_ = now_;
        return;
    }
    case SDLK_TAB:
        insertBatchPasteText("\t");
        return;
    case SDLK_ESCAPE:
        closeBatchPaste();
        return;
    default:
        return;
    }
}

void App::importBatchPaste()
{
    std::vector<std::string> names = batchPasteNames();
    if (names.empty()) {
        toast("没有可导入的姓名，请粘贴一行一个名字", kToneWarning);
        return;
    }
    int skipped = 0;
    int tooLong = 0;
    if (rolling_.rolling) {
        cancelRolling();
    }
    const int imported = importRosterNames(data_, names, skipped, tooLong);
    if (imported <= 0) {
        toast("没有导入新的姓名（可能都已存在或过长）", kToneWarning);
        return;
    }
    std::string message = "已导入 " + std::to_string(imported) + " 个姓名";
    if (skipped > 0) {
        message += "，跳过 " + std::to_string(skipped) + " 个重复项";
    }
    if (tooLong > 0) {
        message += "，" + std::to_string(tooLong) + " 个过长";
    }
    closeBatchPaste();
    markDirty();
    saveNow(false);
    toast(message, kToneSuccess);
}

void App::openFormulaEditor()
{
    ui_.clearFocus(true);
    ui_.setInputBlocked(true);
    modal_ = ModalState{};
    modal_.kind = ModalKind::FormulaEditor;
    modal_.title = "编辑计算公式";
    formulaEditBuffer_ = data_.settings.formulaPreset == 3
                             ? data_.settings.customFormula
                             : currentFormulaExpression();
    formulaEditError_.clear();
    formulaEditOpened_ = true;
    modalOpenedThisFrame_ = true;
    ui_.requestFocus("formula.edit.field");
}

void App::saveFormulaEditor()
{
    std::string compileError;
    Formula check;
    if (!check.compile(formulaEditBuffer_, compileError)) {
        formulaEditError_ = compileError;
        return;
    }
    data_.settings.customFormula = trim(formulaEditBuffer_);
    data_.settings.formulaPreset = 3;
    for (int i = 0; i < Formula::presetCount() - 1; ++i) {
        if (trim(formulaEditBuffer_) == trim(Formula::presetExpression(i))) {
            data_.settings.formulaPreset = i;
            break;
        }
    }
    ensureFormulaValid();
    modal_ = ModalState{};
    ui_.clearFocus(true);
    markDirty();
    saveNow(false);
    toast("公式已更新", kToneSuccess);
}

void App::drawModal()
{
    if (modal_.kind == ModalKind::None) {
        return;
    }
    const UITheme &theme = ui_.theme();
    ui_.fill(Rect{0.0f, 0.0f, canvasWidth_, kCanvasHeight},
             theme.dark ? rgba(0, 0, 0, 150) : rgba(15, 23, 42, 105));
    const bool canDismiss = !modalOpenedThisFrame_;
    switch (modal_.kind) {
    case ModalKind::Confirm: {
        const Rect card{canvasWidth_ * 0.5f - 230.0f, 262.0f, 460.0f, 264.0f};
        drawConfirmModal(card);
        if (canDismiss && ui_.mousePressed() &&
            !card.contains(ui_.mouseX(), ui_.mouseY())) {
            modal_ = ModalState{};
            ui_.setInputBlocked(false);
        }
        break;
    }
    case ModalKind::Table: {
        const Rect card{canvasWidth_ * 0.5f - 304.0f, 108.0f, 608.0f, 584.0f};
        drawTableModal(card);
        if (canDismiss && ui_.mousePressed() &&
            !card.contains(ui_.mouseX(), ui_.mouseY())) {
            modal_ = ModalState{};
            ui_.setInputBlocked(false);
        }
        break;
    }
    case ModalKind::FormulaEditor: {
        const Rect card{canvasWidth_ * 0.5f - 318.0f, 126.0f, 636.0f, 548.0f};
        drawFormulaModal(card);
        if (canDismiss && ui_.mousePressed() &&
            !card.contains(ui_.mouseX(), ui_.mouseY())) {
            modal_ = ModalState{};
            ui_.clearFocus(false);
            ui_.setInputBlocked(false);
        }
        break;
    }
    case ModalKind::BatchPaste: {
        const Rect card{canvasWidth_ * 0.5f - 390.0f, 110.0f, 780.0f, 580.0f};
        drawBatchPasteModal(card);
        if (canDismiss && modal_.kind == ModalKind::BatchPaste && ui_.mousePressed() &&
            !card.contains(ui_.mouseX(), ui_.mouseY())) {
            closeBatchPaste();
        }
        break;
    }
    default:
        break;
    }
}

void App::drawConfirmModal(const Rect &rect)
{
    const UITheme &theme = ui_.theme();
    ui_.shadow(rect, 16.0f, withAlpha(theme.shadow, 150), 8.0f);
    ui_.roundRect(rect, 16.0f, theme.panelStrong);
    ui_.roundRectOutline(rect, 16.0f, theme.panelBorder, 1.0f);
    const SDL_Color accent = modal_.danger ? theme.danger : theme.accent;
    ui_.roundRect(Rect{rect.x + 24.0f, rect.y + 24.0f, 36.0f, 36.0f}, 11.0f,
                  withAlpha(accent, 24));
    ui_.icon(modal_.danger ? Icon::Trash : Icon::Info,
             Rect{rect.x + 33.0f, rect.y + 33.0f, 18.0f, 18.0f}, accent, 1.5f);
    ui_.text(modal_.title, Rect{rect.x + 72.0f, rect.y + 22.0f, rect.w - 96.0f, 26.0f},
             16, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, true);
    ui_.text("请确认这次操作", Rect{rect.x + 72.0f, rect.y + 48.0f, rect.w - 96.0f, 18.0f},
             9, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
    ui_.paragraph(modal_.message,
                  Rect{rect.x + 26.0f, rect.y + 80.0f, rect.w - 52.0f, 86.0f}, 11,
                  theme.textSecondary, false, false, 1.0f, 5.0f);
    const Rect cancel{rect.right() - 238.0f, rect.bottom() - 58.0f, 100.0f, 38.0f};
    const Rect confirm{rect.right() - 126.0f, rect.bottom() - 58.0f, 106.0f, 38.0f};
    ButtonOptions cancelOptions;
    cancelOptions.style = ButtonStyle::Secondary;
    cancelOptions.fontSize = 11;
    if (ui_.button("modal.cancel", cancel, "取消", cancelOptions)) {
        modal_ = ModalState{};
        ui_.setInputBlocked(false);
    }
    ButtonOptions confirmOptions;
    confirmOptions.style = modal_.danger ? ButtonStyle::Danger : ButtonStyle::Primary;
    confirmOptions.fontSize = 11;
    confirmOptions.bold = true;
    if (ui_.button("modal.confirm", confirm, modal_.confirmLabel, confirmOptions)) {
        performConfirmAction();
    }
    if (!modalOpenedThisFrame_ && ui_.mousePressed() &&
        !rect.contains(ui_.mouseX(), ui_.mouseY())) {
        modal_ = ModalState{};
        ui_.setInputBlocked(false);
    }
}

void App::drawTableModal(const Rect &rect)
{
    const UITheme &theme = ui_.theme();
    ui_.shadow(rect, 16.0f, withAlpha(theme.shadow, 150), 8.0f);
    ui_.roundRect(rect, 16.0f, theme.panelStrong);
    ui_.roundRectOutline(rect, 16.0f, theme.panelBorder, 1.0f);
    ui_.text("随机数表", Rect{rect.x + 28.0f, rect.y + 22.0f, 300.0f, 28.0f}, 17,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    ui_.text("种子 " + formatSeedHex(numberTable_.seed) + "  ·  因子 " +
                 std::to_string(numberTable_.factor),
             Rect{rect.x + 28.0f, rect.y + 50.0f, 420.0f, 20.0f}, 9, theme.textSecondary,
             TextAlign::Left, VAlign::Middle, false, true, 1.0f, true);
    const Rect close{rect.right() - 64.0f, rect.y + 16.0f, 40.0f, 40.0f};
    const bool closeHover = ui_.hovered(close);
    ui_.roundRect(close, 8.0f,
                  closeHover ? withAlpha(theme.hover, 140) : rgba(0, 0, 0, 0));
    ui_.icon(Icon::Close, Rect{close.x + 11.0f, close.y + 11.0f, 18.0f, 18.0f},
             closeHover ? theme.text : theme.textMuted, 1.5f);
    if (closeHover) {
        ui_.setPointerCursor();
        if (ui_.mousePressed()) {
            modal_ = ModalState{};
            ui_.setInputBlocked(false);
            return;
        }
    }

    const float gridW = 10.0f * 50.0f + 9.0f * 4.0f;
    const float gridX = rect.cx() - gridW * 0.5f;
    const float gridY = rect.y + 86.0f;
    for (int row = 0; row < 10; ++row) {
        for (int col = 0; col < 10; ++col) {
            const int index = row * 10 + col;
            const int value = numberTable_.values.empty()
                                  ? 0
                                  : numberTable_.values[static_cast<std::size_t>(index)];
            const bool used =
                std::find(numberTable_.lastUsedCells.begin(),
                          numberTable_.lastUsedCells.end(), index) !=
                numberTable_.lastUsedCells.end();
            const bool active = index == numberTable_.cursor % 100;
            const Rect cell{gridX + col * 54.0f, gridY + row * 34.0f, 50.0f, 30.0f};
            ui_.roundRect(cell, 6.0f,
                          used ? withAlpha(theme.accent, theme.dark ? 180 : 220)
                               : theme.input);
            if (!used) {
                ui_.roundRectOutline(cell, 6.0f, withAlpha(theme.inputBorder, 200), 1.0f);
            }
            if (active && !used) {
                ui_.roundRectOutline(cell, 6.0f, withAlpha(theme.accent, 130), 1.4f);
            }
            ui_.text(value < 10 ? "0" + std::to_string(value) : std::to_string(value),
                     cell, 10, used ? theme.accentText : theme.textSecondary,
                     TextAlign::Center, VAlign::Middle, false, true, 1.0f, false);
        }
    }
    ui_.text("本次抽取用到的号码会以高亮显示。号码表会从当前光标继续使用。",
             Rect{rect.x + 28.0f, rect.bottom() - 112.0f, rect.w - 56.0f, 20.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f, true);
    ButtonOptions regen;
    regen.style = ButtonStyle::Secondary;
    regen.icon = Icon::Refresh;
    regen.fontSize = 10;
    if (ui_.button("tablemodal.regen",
                   Rect{rect.x + 28.0f, rect.bottom() - 66.0f, 150.0f, 38.0f},
                   "重新生成", regen)) {
        generateNumberTable(true);
    }
    ButtonOptions closeButton;
    closeButton.style = ButtonStyle::Primary;
    closeButton.fontSize = 10;
    if (ui_.button("tablemodal.close",
                   Rect{rect.right() - 132.0f, rect.bottom() - 66.0f, 104.0f, 38.0f},
                   "关闭", closeButton)) {
        modal_ = ModalState{};
        ui_.setInputBlocked(false);
    }
}

void App::drawFormulaModal(const Rect &rect)
{
    const UITheme &theme = ui_.theme();
    ui_.shadow(rect, 16.0f, withAlpha(theme.shadow, 150), 8.0f);
    ui_.roundRect(rect, 16.0f, theme.panelStrong);
    ui_.roundRectOutline(rect, 16.0f, theme.panelBorder, 1.0f);
    ui_.text("编辑计算公式", Rect{rect.x + 28.0f, rect.y + 22.0f, 380.0f, 28.0f}, 17,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    ui_.text("公式会为每次抽取生成独立随机值。", Rect{rect.x + 28.0f, rect.y + 50.0f,
                                                     460.0f, 20.0f},
             9, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
    const Rect close{rect.right() - 64.0f, rect.y + 16.0f, 40.0f, 40.0f};
    const bool closeHover = ui_.hovered(close);
    ui_.roundRect(close, 8.0f,
                  closeHover ? withAlpha(theme.hover, 140) : rgba(0, 0, 0, 0));
    ui_.icon(Icon::Close, Rect{close.x + 11.0f, close.y + 11.0f, 18.0f, 18.0f},
             closeHover ? theme.text : theme.textMuted, 1.5f);
    if (closeHover) {
        ui_.setPointerCursor();
        if (ui_.mousePressed()) {
            modal_ = ModalState{};
            ui_.clearFocus(false);
            ui_.setInputBlocked(false);
            return;
        }
    }

    float chipX = rect.x + 28.0f;
    for (int i = 0; i < Formula::presetCount() - 1; ++i) {
        const std::string label = Formula::presetName(i);
        const float chipW = 92.0f;
        const Rect chip{chipX, rect.y + 82.0f, chipW, 30.0f};
        const bool hover = ui_.hovered(chip);
        const bool active =
            trim(formulaEditBuffer_) == trim(Formula::presetExpression(i));
        ui_.roundRect(chip, 8.0f,
                      active ? withAlpha(theme.accent, 25) : theme.input);
        ui_.roundRectOutline(chip, 8.0f,
                             active ? withAlpha(theme.accent, 90)
                                    : withAlpha(theme.inputBorder, 180),
                             1.0f);
        ui_.text(label, chip, 9, active ? theme.accent : theme.textSecondary,
                 TextAlign::Center, VAlign::Middle, active, false, 1.0f, false);
        if (hover) {
            ui_.setPointerCursor();
            if (ui_.mousePressed()) {
                formulaEditBuffer_ = Formula::presetExpression(i);
                std::string error;
                Formula preview;
                formulaEditError_.clear();
                if (!preview.compile(formulaEditBuffer_, error)) {
                    formulaEditError_ = error;
                }
            }
        }
        chipX += chipW + 8.0f;
    }
    ui_.text("公式表达式", Rect{rect.x + 28.0f, rect.y + 126.0f, 140.0f, 18.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    TextFieldOptions fieldOptions;
    fieldOptions.placeholder = "例如：frac(abs(sin(seed * 0.017 + i * 12.9898) * 43758.5453))";
    fieldOptions.fontSize = 10;
    fieldOptions.maxCodepoints = 240;
    const TextFieldResult field = ui_.textField(
        "formula.edit.field", Rect{rect.x + 28.0f, rect.y + 148.0f, rect.w - 56.0f, 44.0f},
        formulaEditBuffer_, fieldOptions);
    {
        std::string error;
        Formula check;
        if (!check.compile(formulaEditBuffer_, error)) {
            formulaEditError_ = error;
        } else {
            formulaEditError_.clear();
        }
    }
    if (!formulaEditError_.empty()) {
        ui_.icon(Icon::Close, Rect{rect.x + 28.0f, rect.y + 202.0f, 14.0f, 14.0f},
                 theme.danger, 1.2f);
        ui_.text(formulaEditError_, Rect{rect.x + 48.0f, rect.y + 198.0f,
                                         rect.w - 76.0f, 20.0f},
                 9, theme.danger, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
                 true);
    } else {
        ui_.icon(Icon::Check, Rect{rect.x + 28.0f, rect.y + 202.0f, 14.0f, 14.0f},
                 theme.success, 1.4f);
        ui_.text("公式语法正确", Rect{rect.x + 48.0f, rect.y + 198.0f, 180.0f, 20.0f},
                 9, theme.success, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
                 false);
    }

    const Rect help{rect.x + 28.0f, rect.y + 228.0f, rect.w - 56.0f, 190.0f};
    ui_.subCard(help, 10.0f, true);
    ui_.text("可用变量", Rect{help.x + 16.0f, help.y + 12.0f, 100.0f, 16.0f}, 9,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    ui_.text("seed  seed  ·  i  序号  ·  n  候选人数  ·  factor  因子",
             Rect{help.x + 90.0f, help.y + 12.0f, help.w - 106.0f, 16.0f}, 8,
             theme.textSecondary, TextAlign::Left, VAlign::Middle, false, true, 1.0f,
             true);
    ui_.text("可用函数", Rect{help.x + 16.0f, help.y + 40.0f, 100.0f, 16.0f}, 9,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    ui_.text("sin cos tan abs floor ceil round sqrt exp log ln frac clamp min max pow",
             Rect{help.x + 90.0f, help.y + 40.0f, help.w - 106.0f, 16.0f}, 8,
             theme.textSecondary, TextAlign::Left, VAlign::Middle, false, true, 1.0f,
             true);
    ui_.text("返回 0 ~ 1 之间的小数时效果最直观；整数结果会自动散列。",
             Rect{help.x + 16.0f, help.y + 76.0f, help.w - 32.0f, 18.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f, true);
    ui_.text("提示：黄金分割与正弦散列适合课堂抽点，结果分布均匀且难以预测。",
             Rect{help.x + 16.0f, help.y + 102.0f, help.w - 32.0f, 18.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f, true);
    ui_.text("快捷键：Enter 保存 · Esc 取消", Rect{help.x + 16.0f, help.y + 138.0f,
                                                    help.w - 32.0f, 18.0f},
             8, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);

    const Rect cancel{rect.right() - 230.0f, rect.bottom() - 58.0f, 96.0f, 38.0f};
    const Rect save{rect.right() - 122.0f, rect.bottom() - 58.0f, 94.0f, 38.0f};
    ButtonOptions cancelOptions;
    cancelOptions.style = ButtonStyle::Secondary;
    cancelOptions.fontSize = 10;
    if (ui_.button("formula.cancel", cancel, "取消", cancelOptions)) {
        modal_ = ModalState{};
        ui_.clearFocus(false);
        ui_.setInputBlocked(false);
    }
    ButtonOptions saveOptions;
    saveOptions.style = ButtonStyle::Primary;
    saveOptions.fontSize = 10;
    saveOptions.bold = true;
    saveOptions.enabled = formulaEditError_.empty();
    if (ui_.button("formula.save", save, "保存并应用", saveOptions) ||
        (field.submitted && formulaEditError_.empty())) {
        saveFormulaEditor();
    }
}

void App::drawBatchPasteModal(const Rect &rect)
{
    const UITheme &theme = ui_.theme();
    ui_.shadow(rect, 16.0f, withAlpha(theme.shadow, 150), 8.0f);
    ui_.roundRect(rect, 16.0f, theme.panelStrong);
    ui_.roundRectOutline(rect, 16.0f, theme.panelBorder, 1.0f);
    ui_.text("批量粘贴名单", Rect{rect.x + 26.0f, rect.y + 20.0f, 340.0f, 28.0f}, 18,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    ui_.text("每行一个姓名，空行会自动忽略。也可以直接在这里继续粘贴或编辑。",
             Rect{rect.x + 26.0f, rect.y + 48.0f, rect.w - 78.0f, 22.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f, true);
    const Rect close{rect.right() - 62.0f, rect.y + 14.0f, 40.0f, 40.0f};
    const bool closeHover = ui_.hovered(close);
    ui_.roundRect(close, 8.0f,
                  closeHover ? withAlpha(theme.hover, 140) : rgba(0, 0, 0, 0));
    ui_.icon(Icon::Close, Rect{close.x + 11.0f, close.y + 11.0f, 18.0f, 18.0f},
             closeHover ? theme.text : theme.textMuted, 1.5f);
    if (closeHover) {
        ui_.setPointerCursor();
        if (ui_.mousePressed()) {
            closeBatchPaste();
            return;
        }
    }

    const Rect area{rect.x + 24.0f, rect.y + 80.0f, rect.w - 48.0f, 400.0f};
    batchPasteArea_ = area;
    ui_.roundRect(area, 10.0f, theme.input);
    ui_.roundRectOutline(area, 10.0f, withAlpha(theme.accent, 130), 1.4f);

    const float lineHeight = 20.0f;
    const float paddingTop = 10.0f;
    const float gutterWidth = 34.0f;
    std::vector<size_t> lineStarts;
    lineStarts.push_back(0);
    for (size_t i = 0; i < batchPasteBuffer_.size(); ++i) {
        if (batchPasteBuffer_[i] == '\n') {
            lineStarts.push_back(i + 1);
        }
    }
    int cursor = std::clamp(batchPasteCursor_, 0,
                            static_cast<int>(batchPasteBuffer_.size()));
    while (cursor > 0 && cursor < static_cast<int>(batchPasteBuffer_.size()) &&
           (static_cast<unsigned char>(batchPasteBuffer_[static_cast<size_t>(cursor)]) &
            0xC0) == 0x80) {
        --cursor;
    }
    batchPasteCursor_ = cursor;
    int cursorLine = 0;
    for (size_t i = 1; i < lineStarts.size(); ++i) {
        if (static_cast<int>(lineStarts[i]) <= cursor) {
            cursorLine = static_cast<int>(i);
        } else {
            break;
        }
    }
    const int lineCount = static_cast<int>(lineStarts.size());
    const float viewHeight = area.h - 16.0f;
    const float contentHeight = static_cast<float>(lineCount) * lineHeight + 8.0f;
    const float maxScroll = std::max(0.0f, contentHeight - viewHeight);

    if (ui_.hovered(area) && std::fabs(ui_.wheelDelta()) > 0.0f) {
        batchPasteScroll_ -= ui_.wheelDelta() * 52.0f;
        ui_.consumeWheel();
    }

    // Touch/mouse drag scrolling for the batch editor. The existing click
    // handling below still places the caret on a tap; a vertical drag scrolls.
    if (ui_.mousePressed() && area.contains(ui_.mouseX(), ui_.mouseY())) {
        batchPasteDragActive_ = true;
        batchPasteDragScrolling_ = false;
        batchPasteDragLastY_ = ui_.mouseY();
        batchPasteDragTotal_ = 0.0f;
    }
    if (batchPasteDragActive_) {
        if (!ui_.mouseDown()) {
            batchPasteDragActive_ = false;
            batchPasteDragScrolling_ = false;
        } else {
            const float dy = ui_.mouseY() - batchPasteDragLastY_;
            batchPasteDragLastY_ = ui_.mouseY();
            batchPasteDragTotal_ += dy;
            if (!batchPasteDragScrolling_ && std::fabs(batchPasteDragTotal_) > 7.0f) {
                batchPasteDragScrolling_ = true;
            }
            if (batchPasteDragScrolling_) {
                batchPasteScroll_ -= dy;
                batchPasteCursorMovedAt_ = now_ - 1.0;
            }
        }
    }

    if (!batchPasteDragScrolling_ &&
        (now_ - batchPasteCursorMovedAt_ < 0.2 || batchPasteScroll_ <= 0.01f)) {
        const float cursorTop = static_cast<float>(cursorLine) * lineHeight;
        const float cursorBottom = cursorTop + lineHeight;
        if (cursorTop < batchPasteScroll_) {
            batchPasteScroll_ = cursorTop - 2.0f;
        } else if (cursorBottom > batchPasteScroll_ + viewHeight) {
            batchPasteScroll_ = cursorBottom - viewHeight + 2.0f;
        }
    }
    batchPasteScroll_ = std::clamp(batchPasteScroll_, 0.0f, maxScroll);

    if (ui_.mousePressed() && area.contains(ui_.mouseX(), ui_.mouseY())) {
        const float localY = ui_.mouseY() - (area.y + paddingTop) + batchPasteScroll_;
        int line = static_cast<int>(std::floor(localY / lineHeight));
        line = std::clamp(line, 0, lineCount - 1);
        const int start = static_cast<int>(lineStarts[static_cast<size_t>(line)]);
        const int end = line + 1 < lineCount
                            ? static_cast<int>(lineStarts[static_cast<size_t>(line + 1)]) - 1
                            : static_cast<int>(batchPasteBuffer_.size());
        const float textX = area.x + gutterWidth;
        const float targetX = ui_.mouseX() - textX;
        int best = start;
        float bestDistance = 1.0e9f;
        for (int pos = start; pos <= end;) {
            const float width =
                ui_.measure(batchPasteBuffer_.substr(static_cast<size_t>(start),
                                                     static_cast<size_t>(pos - start)),
                            11)
                    .width;
            if (std::fabs(width - targetX) < bestDistance) {
                bestDistance = std::fabs(width - targetX);
                best = pos;
            }
            if (pos == end) {
                break;
            }
            pos = static_cast<int>(utf8Next(batchPasteBuffer_, static_cast<size_t>(pos)));
        }
        batchPasteCursor_ = best;
        batchPasteCursorMovedAt_ = now_;
    }
    if (ui_.hovered(area)) {
        ui_.setTextCursor();
    }

    ui_.pushClip(Rect{area.x + 2.0f, area.y + 2.0f, area.w - 4.0f, area.h - 4.0f});
    const Rect currentLine{area.x + gutterWidth - 4.0f,
                           area.y + paddingTop + static_cast<float>(cursorLine) * lineHeight -
                               batchPasteScroll_,
                           area.w - gutterWidth - 6.0f, lineHeight};
    if (currentLine.intersects(Rect{area.x, area.y, area.w, area.h})) {
        ui_.roundRect(currentLine, 5.0f, withAlpha(theme.accent, 13));
    }

    const int firstLine = std::max(0, static_cast<int>(batchPasteScroll_ / lineHeight) - 1);
    const int lastLine =
        std::min(lineCount - 1,
                 static_cast<int>((batchPasteScroll_ + viewHeight) / lineHeight) + 1);
    for (int line = firstLine; line <= lastLine; ++line) {
        const float y = area.y + paddingTop + static_cast<float>(line) * lineHeight -
                        batchPasteScroll_;
        const size_t start = lineStarts[static_cast<size_t>(line)];
        const size_t end =
            line + 1 < lineCount ? lineStarts[static_cast<size_t>(line + 1)] - 1
                                 : batchPasteBuffer_.size();
        ui_.text(std::to_string(line + 1),
                 Rect{area.x + 8.0f, y, 22.0f, lineHeight}, 8,
                 withAlpha(theme.textMuted, 140), TextAlign::Right, VAlign::Middle, false,
                 true, 1.0f, false);
        if (start < end) {
            ui_.text(batchPasteBuffer_.substr(start, end - start),
                     Rect{area.x + gutterWidth, y, area.w - gutterWidth - 12.0f, lineHeight},
                     11, theme.text, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
                     true);
        }
    }

    if (batchPasteBuffer_.empty()) {
        ui_.text("在这里粘贴名单，一行一个姓名",
                 Rect{area.x + gutterWidth, area.y + paddingTop, area.w - gutterWidth - 12.0f,
                      lineHeight},
                 10, withAlpha(theme.textMuted, 170), TextAlign::Left, VAlign::Middle,
                 false, false, 1.0f, true);
    }

    const size_t cursorLineStart = lineStarts[static_cast<size_t>(cursorLine)];
    const float prefixWidth =
        ui_.measure(batchPasteBuffer_.substr(
                        cursorLineStart,
                        static_cast<size_t>(std::max(0, cursor -
                                                           static_cast<int>(cursorLineStart)))),
                    11)
            .width;
    const float caretX = area.x + gutterWidth + prefixWidth;
    const float caretY = area.y + paddingTop + static_cast<float>(cursorLine) * lineHeight -
                         batchPasteScroll_;
    if (!batchPasteComposition_.empty()) {
        ui_.text(batchPasteComposition_,
                 Rect{caretX, caretY, area.w - gutterWidth - 12.0f, lineHeight}, 11,
                 theme.accent, TextAlign::Left, VAlign::Middle, false, false, 0.95f,
                 false);
        const float compositionWidth = ui_.measure(batchPasteComposition_, 11).width;
        ui_.line(caretX, caretY + lineHeight - 3.0f, caretX + compositionWidth,
                 caretY + lineHeight - 3.0f, 1.0f, withAlpha(theme.accent, 160));
    }
    const bool showCaret = !batchPasteComposition_.empty() ||
                           std::fmod(now_, 1.1) < 0.65 ||
                           now_ - batchPasteCursorMovedAt_ < 0.45;
    if (showCaret && caretY >= area.y && caretY < area.bottom()) {
        const float compositionWidth =
            batchPasteComposition_.empty()
                ? 0.0f
                : ui_.measure(batchPasteComposition_, 11).width;
        ui_.roundRect(Rect{caretX + compositionWidth, caretY + 2.0f, 1.5f,
                           lineHeight - 5.0f},
                      0.75f, theme.accent);
    }
    ui_.popClip();
    ui_.scrollbar(Rect{area.right() - 14.0f, area.y + 6.0f, 6.0f, area.h - 12.0f},
                  batchPasteScroll_, contentHeight, viewHeight);

    const std::vector<std::string> names = batchPasteNames();
    const std::string countText =
        names.empty() ? "等待粘贴名单 · 一行一个姓名"
                      : "识别到 " + std::to_string(names.size()) + " 个姓名";
    ui_.text(countText, Rect{rect.x + 26.0f, area.bottom() + 14.0f, 360.0f, 20.0f}, 9,
             names.empty() ? theme.textMuted : theme.accent, TextAlign::Left,
             VAlign::Middle, false, false, 1.0f, true);
    ui_.text("Enter 换行 · Ctrl+V 粘贴 · Ctrl+Enter 导入 · Esc 取消",
             Rect{rect.x + 330.0f, area.bottom() + 14.0f, rect.w - 356.0f, 20.0f}, 8,
             theme.textMuted, TextAlign::Right, VAlign::Middle, false, false, 1.0f,
             true);

    const float buttonY = rect.bottom() - 56.0f;
    ButtonOptions pasteButton;
    pasteButton.style = ButtonStyle::Secondary;
    pasteButton.icon = Icon::Copy;
    pasteButton.fontSize = 9;
    if (ui_.button("batch.paste", Rect{rect.x + 24.0f, buttonY, 158.0f, 36.0f},
                   "从剪贴板粘贴", pasteButton)) {
        pasteClipboardToBatch();
    }
    ButtonOptions clearButton;
    clearButton.style = ButtonStyle::Ghost;
    clearButton.icon = Icon::Trash;
    clearButton.fontSize = 9;
    if (ui_.button("batch.clear", Rect{rect.x + 192.0f, buttonY, 84.0f, 36.0f},
                   "清空", clearButton)) {
        batchPasteBuffer_.clear();
        batchPasteComposition_.clear();
        batchPasteCursor_ = 0;
        batchPasteScroll_ = 0.0f;
        batchPasteCursorMovedAt_ = now_;
    }
    ButtonOptions cancelButton;
    cancelButton.style = ButtonStyle::Secondary;
    cancelButton.fontSize = 10;
    if (ui_.button("batch.cancel",
                   Rect{rect.right() - 242.0f, buttonY, 96.0f, 36.0f}, "取消",
                   cancelButton)) {
        closeBatchPaste();
        return;
    }
    ButtonOptions importButton;
    importButton.style = ButtonStyle::Primary;
    importButton.icon = Icon::Check;
    importButton.fontSize = 10;
    importButton.bold = true;
    importButton.enabled = !names.empty();
    if (ui_.button("batch.import",
                   Rect{rect.right() - 136.0f, buttonY, 112.0f, 36.0f},
                   "导入 " + std::to_string(names.size()) + " 个", importButton)) {
        importBatchPaste();
    }

    if (window_) {
        float windowX = 0.0f;
        float windowY = 0.0f;
        float windowRight = 0.0f;
        float windowBottom = 0.0f;
        SDL_RenderCoordinatesToWindow(renderer_, area.x, area.y, &windowX, &windowY);
        SDL_RenderCoordinatesToWindow(renderer_, area.right(), area.bottom(), &windowRight,
                                      &windowBottom);
        SDL_Rect inputArea{static_cast<int>(std::lround(windowX)),
                           static_cast<int>(std::lround(windowY)),
                           std::max(1, static_cast<int>(std::lround(windowRight - windowX))),
                           std::max(1,
                                    static_cast<int>(std::lround(windowBottom - windowY)))};
        SDL_SetTextInputArea(window_, &inputArea, 0);
    }
}

void App::drawToasts()
{
    if (toasts_.empty()) {
        return;
    }
    float bottom = kCanvasHeight - 22.0f;
    int shown = 0;
    for (auto it = toasts_.rbegin(); it != toasts_.rend() && shown < 3; ++it, ++shown) {
        const double age = now_ - it->createdAt;
        if (age < 0.0) {
            continue;
        }
        float alpha = 1.0f;
        if (age < 0.18) {
            alpha = static_cast<float>(age / 0.18);
        } else if (age > it->duration) {
            alpha = static_cast<float>(
                std::clamp(1.0 - (age - it->duration) / 0.3, 0.0, 1.0));
        }
        if (alpha <= 0.0f) {
            continue;
        }
        const float width = std::clamp(ui_.measure(it->text, 10).width + 66.0f, 250.0f,
                                       700.0f);
        const float height = 38.0f;
        const float ty = bottom - height + (1.0f - alpha) * 6.0f;
        const Rect toastRect{canvasWidth_ * 0.5f - width * 0.5f, ty, width, height};
        ui_.roundRect(toastRect, height * 0.5f,
                      withAlpha(rgba(22, 27, 35), static_cast<int>(238 * alpha)));
        ui_.roundRectOutline(toastRect, height * 0.5f,
                             withAlpha(rgba(255, 255, 255), static_cast<int>(28 * alpha)),
                             1.0f);
        SDL_Color dot = ui_.theme().accent;
        if (it->tone == kToneSuccess) {
            dot = ui_.theme().success;
        } else if (it->tone == kToneWarning) {
            dot = ui_.theme().warning;
        } else if (it->tone == kToneError) {
            dot = ui_.theme().danger;
        }
        ui_.circle(toastRect.x + 21.0f, toastRect.cy(), 8.0f,
                   withAlpha(dot, static_cast<int>(255 * alpha)));
        ui_.text(it->text, Rect{toastRect.x + 34.0f, toastRect.y, width - 48.0f, height},
                 10, rgba(244, 247, 250, static_cast<int>(255 * alpha)),
                 TextAlign::Left, VAlign::Middle, false, false, 1.0f, true);
        bottom -= height + 8.0f;
    }
}

// ---------------------------------------------------------------------------
// Records page
// ---------------------------------------------------------------------------

void App::drawRecordsPage()
{
    const UITheme &theme = ui_.theme();
    const float rightWidth = rightColumnWidth();
    const float rightX = contentRight() - rightWidth;
    const Rect listCard{kContentX, 100.0f, contentWidth() - rightWidth - 12.0f, 684.0f};
    const Rect statsCard{rightX, 100.0f, rightWidth, 322.0f};
    const Rect roundCard{rightX, 434.0f, rightWidth, 350.0f};
    ui_.card(listCard, 14.0f, true);
    ui_.text("全部记录", Rect{listCard.x + 20.0f, listCard.y + 16.0f, 180.0f, 22.0f}, 15,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    ui_.text("共 " + std::to_string(data_.history.size()) + " 条 · 最多保留 200 条",
             Rect{listCard.x + 120.0f, listCard.y + 17.0f, 280.0f, 20.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);

    ButtonOptions exportOptions;
    exportOptions.style = ButtonStyle::Secondary;
    exportOptions.icon = Icon::Download;
    exportOptions.fontSize = 9;
    if (ui_.button("records.export",
                   Rect{listCard.right() - 248.0f, listCard.y + 14.0f, 112.0f, 28.0f},
                   "导出 CSV", exportOptions)) {
        openFileDialog(FileActionExportHistory);
    }
    ButtonOptions clearOptions;
    clearOptions.style = ButtonStyle::Ghost;
    clearOptions.icon = Icon::Trash;
    clearOptions.fontSize = 9;
    if (ui_.button("records.clear",
                   Rect{listCard.right() - 128.0f, listCard.y + 14.0f, 108.0f, 28.0f},
                   "清空记录", clearOptions)) {
        if (data_.history.empty()) {
            toast("还没有可清空的记录", kToneInfo);
        } else {
            openConfirm(ConfirmAction::ClearHistory, "清空全部记录？",
                        "这会删除本地的所有抽取历史，但不会影响当前轮次的抽中状态。",
                        "清空记录", true);
        }
    }

    const std::array<std::string, 4> filterLabels = {"全部", "简单抽取", "随机数表",
                                                    "公式随机"};
    float filterX = listCard.x + 20.0f;
    for (int i = -1; i < 3; ++i) {
        const std::string label = filterLabels[static_cast<std::size_t>(i + 1)];
        const float width = i < 0 ? 54.0f : 76.0f;
        const Rect chip{filterX, listCard.y + 54.0f, width, 26.0f};
        const bool active = historyFilter_ == i;
        const bool hover = ui_.hovered(chip);
        ui_.roundRect(chip, 13.0f,
                      active ? withAlpha(theme.accent, 26)
                             : (hover ? withAlpha(theme.hover, 110) : theme.input));
        ui_.roundRectOutline(chip, 13.0f,
                             active ? withAlpha(theme.accent, 80)
                                    : withAlpha(theme.inputBorder, 160),
                             1.0f);
        ui_.text(label, chip, 9, active ? theme.accent : theme.textSecondary,
                 TextAlign::Center, VAlign::Middle, active, false, 1.0f, false);
        if (hover) {
            ui_.setPointerCursor();
            if (ui_.mousePressed()) {
                historyFilter_ = i;
                scrolls_["records"] = 0.0f;
            }
        }
        filterX += width + 8.0f;
    }
    ui_.fill(Rect{listCard.x + 18.0f, listCard.y + 92.0f, listCard.w - 36.0f, 1.0f},
             theme.divider);

    const std::vector<const HistoryEntry *> entries = filteredHistory();
    const Rect viewport{listCard.x + 18.0f, listCard.y + 102.0f, listCard.w - 44.0f,
                        listCard.h - 120.0f};
    const float rowHeight = 70.0f;
    const float contentHeight = entries.size() * rowHeight;
    if (ui_.hovered(viewport) && std::fabs(ui_.wheelDelta()) > 0.0f) {
        scrolls_["records"] -= ui_.wheelDelta() * 48.0f;
        ui_.consumeWheel();
    }
    handleListDragScroll("records", viewport, contentHeight);
    clampScroll("records", contentHeight, viewport.h);
    const float scroll = scrollValue("records");

    if (entries.empty()) {
        ui_.icon(Icon::History,
                 Rect{listCard.cx() - 24.0f, listCard.y + 190.0f, 48.0f, 48.0f},
                 withAlpha(theme.textMuted, 170), 1.6f);
        ui_.text(historyFilter_ < 0 ? "还没有抽取记录" : "这个方式下还没有记录",
                 Rect{listCard.x + 40.0f, listCard.y + 256.0f, listCard.w - 80.0f, 26.0f},
                 14, theme.textMuted, TextAlign::Center, VAlign::Middle, false, false,
                 1.0f, false);
        ui_.text("去「抽取」页抽一次，结果会自动出现在这里。",
                 Rect{listCard.x + 40.0f, listCard.y + 286.0f, listCard.w - 80.0f, 20.0f},
                 10, theme.textMuted, TextAlign::Center, VAlign::Middle, false, false,
                 1.0f, false);
    } else {
        ui_.pushClip(viewport);
        int first = static_cast<int>(std::floor(scroll / rowHeight));
        first = std::max(0, first - 1);
        const int last =
            std::min(static_cast<int>(entries.size()),
                     static_cast<int>(std::ceil((scroll + viewport.h) / rowHeight)) + 1);
        for (int i = first; i < last; ++i) {
            const HistoryEntry &entry = *entries[static_cast<std::size_t>(i)];
            const float rowY = viewport.y + static_cast<float>(i) * rowHeight - scroll;
            const Rect row{viewport.x, rowY, viewport.w, rowHeight};
            const bool hover = ui_.hovered(row);
            if (hover && row.y >= viewport.y && row.bottom() <= viewport.bottom()) {
                ui_.roundRect(row, 9.0f, withAlpha(theme.hover, 55));
            }
            ui_.fill(Rect{row.x + 82.0f, row.y + 16.0f, 1.0f, row.h - 32.0f},
                     theme.divider);
            ui_.text(formatDateShortCN(entry.time),
                     Rect{row.x + 10.0f, row.y + 12.0f, 66.0f, 18.0f}, 10, theme.text,
                     TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
            ui_.text(formatClock(entry.time),
                     Rect{row.x + 10.0f, row.y + 32.0f, 66.0f, 18.0f}, 9,
                     theme.textMuted, TextAlign::Left, VAlign::Middle, false, true, 1.0f,
                     false);
            ui_.text(formatWeekdayCN(entry.time),
                     Rect{row.x + 10.0f, row.y + 49.0f, 66.0f, 14.0f}, 8,
                     theme.textMuted, TextAlign::Left, VAlign::Middle, false, false,
                     1.0f, false);

            const float tintX = row.x + 96.0f;
            const Icon icon = entry.mode == 0 ? Icon::Dice
                                              : (entry.mode == 1 ? Icon::Table
                                                                 : Icon::Sigma);
            const SDL_Color tint = modeColor(theme, entry.mode);
            ui_.roundRect(Rect{tintX, row.y + 12.0f, 24.0f, 24.0f}, 7.0f,
                          withAlpha(tint, theme.dark ? 28 : 20));
            ui_.icon(icon, Rect{tintX + 5.0f, row.y + 17.0f, 14.0f, 14.0f}, tint, 1.3f);
            ui_.text(modeName(entry.mode),
                     Rect{tintX + 32.0f, row.y + 13.0f, 100.0f, 22.0f}, 9,
                     theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false,
                     1.0f, false);
            ui_.text("第 " + std::to_string(entry.round) + " 轮",
                     Rect{row.right() - 86.0f, row.y + 12.0f, 76.0f, 20.0f}, 8,
                     theme.textMuted, TextAlign::Right, VAlign::Middle, false, false,
                     1.0f, false);
            std::string names;
            for (std::size_t n = 0; n < entry.names.size(); ++n) {
                if (n > 0) {
                    names += "、";
                }
                names += entry.names[n];
            }
            ui_.text(names.empty() ? "（空）" : names,
                     Rect{tintX, row.y + 36.0f, row.w - 130.0f, 22.0f}, 12, theme.text,
                     TextAlign::Left, VAlign::Middle, false, false, 1.0f, true);
            if (!entry.detail.empty()) {
                ui_.text(entry.detail,
                         Rect{row.right() - 192.0f, row.y + 39.0f, 182.0f, 18.0f}, 8,
                         theme.textMuted, TextAlign::Right, VAlign::Middle, false, true,
                         1.0f, true);
            }
        }
        ui_.popClip();
        ui_.scrollbar(Rect{listCard.right() - 22.0f, viewport.y, 6.0f, viewport.h},
                      scroll, contentHeight, viewport.h);
    }

    // Stats card
    ui_.card(statsCard, 14.0f, true);
    ui_.text("数据统计", Rect{statsCard.x + 18.0f, statsCard.y + 16.0f, 150.0f, 22.0f}, 15,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    ui_.text("本地保存 · 实时更新", Rect{statsCard.x + 104.0f, statsCard.y + 17.0f,
                                        statsCard.w - 130.0f, 20.0f},
             8, theme.textMuted, TextAlign::Right, VAlign::Middle, false, false, 1.0f,
             true);
    const std::array<std::pair<std::string, std::string>, 4> stats = {{
        {std::to_string(todayDrawCount(data_)), "今日抽取次数"},
        {std::to_string(todayPersonCount(data_)), "今日抽中人次"},
        {std::to_string(data_.history.size()), "累计记录"},
        {std::to_string(enabledRosterCount(data_)), "启用成员"},
    }};
    const float tileGap = 12.0f;
    const float tileW = (statsCard.w - 36.0f - tileGap) * 0.5f;
    for (int i = 0; i < 4; ++i) {
        const float col = static_cast<float>(i % 2);
        const float row = static_cast<float>(i / 2);
        const Rect tile{statsCard.x + 18.0f + col * (tileW + tileGap),
                        statsCard.y + 52.0f + row * 78.0f, tileW, 66.0f};
        ui_.roundRect(tile, 10.0f, theme.input);
        ui_.roundRectOutline(tile, 10.0f, withAlpha(theme.inputBorder, 160), 1.0f);
        ui_.text(stats[static_cast<std::size_t>(i)].first,
                 Rect{tile.x + 14.0f, tile.y + 9.0f, tile.w - 28.0f, 26.0f}, 19,
                 i == 0 ? theme.accent : theme.text, TextAlign::Left, VAlign::Middle,
                 true, true, 1.0f, false);
        ui_.text(stats[static_cast<std::size_t>(i)].second,
                 Rect{tile.x + 14.0f, tile.y + 37.0f, tile.w - 28.0f, 18.0f}, 9,
                 theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
                 true);
    }
    ui_.fill(Rect{statsCard.x + 18.0f, statsCard.y + 220.0f, statsCard.w - 36.0f, 1.0f},
             theme.divider);
    ui_.text("当前记录范围", Rect{statsCard.x + 18.0f, statsCard.y + 232.0f, 120.0f, 18.0f},
             9, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    ui_.text(historyFilter_ < 0 ? "全部抽取方式" : modeName(historyFilter_),
             Rect{statsCard.x + 128.0f, statsCard.y + 232.0f, statsCard.w - 146.0f, 18.0f},
             9, theme.accent, TextAlign::Right, VAlign::Middle, true, false, 1.0f, true);
    ui_.text("历史记录不会因为清空名单而丢失。",
             Rect{statsCard.x + 18.0f, statsCard.y + 266.0f, statsCard.w - 36.0f, 36.0f},
             9, theme.textMuted, TextAlign::Left, VAlign::Top, false, false, 1.0f, true);

    // Round card
    ui_.card(roundCard, 14.0f, true);
    ui_.text("本轮状态", Rect{roundCard.x + 18.0f, roundCard.y + 16.0f, 150.0f, 22.0f},
             15, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    if (data_.settings.roundLimitEnabled && enabledRosterCount(data_) <= 0) {
        ui_.icon(Icon::Users,
                 Rect{roundCard.cx() - 24.0f, roundCard.y + 66.0f, 48.0f, 48.0f},
                 withAlpha(theme.textMuted, 170), 1.6f);
        ui_.text(data_.roster.empty() ? "名单还是空的" : "暂无启用成员",
                 Rect{roundCard.x + 20.0f, roundCard.y + 132.0f, roundCard.w - 40.0f,
                      26.0f},
                 14, theme.textMuted, TextAlign::Center, VAlign::Middle, false, false,
                 1.0f, false);
        ui_.text("在设置中启用成员后，本轮状态和抽中名单会显示在这里。",
                 Rect{roundCard.x + 24.0f, roundCard.y + 166.0f, roundCard.w - 48.0f,
                      40.0f},
                 9, theme.textMuted, TextAlign::Center, VAlign::Top, false, false, 1.0f,
                 true);
        ButtonOptions manage;
        manage.style = ButtonStyle::Soft;
        manage.icon = Icon::Users;
        manage.fontSize = 10;
        if (ui_.button("records.manageempty",
                       Rect{roundCard.x + 18.0f, roundCard.bottom() - 54.0f,
                            roundCard.w - 36.0f, 36.0f},
                       "打开名单管理", manage)) {
            switchPage(2);
            settingsTab_ = 0;
            data_.settings.page = page_;
            data_.settings.settingsTab = settingsTab_;
            markDirty();
        }
        return;
    }
    if (data_.settings.roundLimitEnabled) {
        const int goal = std::max(1, roundGoal(data_));
        const int picked = countPickedInRound(data_);
        const float progress = std::clamp(static_cast<float>(picked) / goal, 0.0f, 1.0f);
        ui_.text("第 " + std::to_string(data_.round.number) + " 轮",
                 Rect{roundCard.x + 100.0f, roundCard.y + 17.0f, 130.0f, 20.0f}, 9,
                 theme.accent, TextAlign::Right, VAlign::Middle, true, false, 1.0f,
                 false);
        ui_.text(std::to_string(std::min(picked, goal)) + " / " + std::to_string(goal),
                 Rect{roundCard.x + 18.0f, roundCard.y + 54.0f, roundCard.w - 36.0f, 38.0f},
                 26, theme.text, TextAlign::Left, VAlign::Middle, true, true, 1.0f,
                 false);
        ui_.text("本轮已抽中人数", Rect{roundCard.x + 18.0f, roundCard.y + 88.0f,
                                       roundCard.w - 36.0f, 18.0f},
                 9, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
                 false);
        ui_.roundRect(Rect{roundCard.x + 18.0f, roundCard.y + 118.0f,
                           roundCard.w - 36.0f, 8.0f},
                      4.0f, withAlpha(theme.inputBorder, 200));
        ui_.roundRect(Rect{roundCard.x + 18.0f, roundCard.y + 118.0f,
                           (roundCard.w - 36.0f) * progress, 8.0f},
                      4.0f, progress >= 0.999f ? theme.success : theme.accent);
        ui_.text(isRoundComplete(data_) ? "本轮已完成，下次抽取自动开始新一轮"
                                        : "还剩 " +
                                              std::to_string(remainingPickedSlots(data_)) +
                                              " 次抽取机会",
                 Rect{roundCard.x + 18.0f, roundCard.y + 136.0f, roundCard.w - 36.0f,
                      20.0f},
                 9, isRoundComplete(data_) ? theme.success : theme.textSecondary,
                 TextAlign::Left, VAlign::Middle, false, false, 1.0f, true);
        ui_.fill(Rect{roundCard.x + 18.0f, roundCard.y + 168.0f, roundCard.w - 36.0f,
                      1.0f},
                 theme.divider);
        ui_.text("尚未抽中", Rect{roundCard.x + 18.0f, roundCard.y + 182.0f, 100.0f,
                                 18.0f},
                 9, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
                 false);
        std::string remainingNames;
        int count = 0;
        for (const auto &person : data_.roster) {
            if (!person.enabled || data_.round.picked.count(person.id) != 0) {
                continue;
            }
            if (count >= 4) {
                remainingNames += " 等";
                break;
            }
            if (!remainingNames.empty()) {
                remainingNames += "、";
            }
            remainingNames += person.name;
            ++count;
        }
        if (remainingNames.empty()) {
            remainingNames = enabledRosterCount(data_) <= 0
                                 ? "暂无启用成员"
                                 : (isRoundComplete(data_) ? "本轮已全部抽完" : "没有剩余成员");
        }
        ui_.text(remainingNames,
                 Rect{roundCard.x + 18.0f, roundCard.y + 202.0f, roundCard.w - 36.0f, 40.0f},
                 10, theme.textSecondary, TextAlign::Left, VAlign::Top, false, false,
                 1.0f, true);
        ui_.text("状态会随配置一起保存，跨天仍延续本轮。",
                 Rect{roundCard.x + 18.0f, roundCard.y + 246.0f, roundCard.w - 36.0f,
                      20.0f},
                 8, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
                 true);
        ButtonOptions goDraw;
        goDraw.style = ButtonStyle::Soft;
        goDraw.icon = Icon::Play;
        goDraw.fontSize = 10;
        if (ui_.button("records.godraw",
                       Rect{roundCard.x + 18.0f, roundCard.bottom() - 54.0f,
                            roundCard.w - 36.0f, 36.0f},
                       "回到抽取", goDraw)) {
            switchPage(0);
        }
    } else {
        ui_.text("自由抽取", Rect{roundCard.x + 18.0f, roundCard.y + 58.0f,
                                 roundCard.w - 36.0f, 28.0f},
                 20, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
                 false);
        ui_.text("轮次限制已关闭，本轮内不会记录不可重复状态，也不会自动结束轮次。",
                 Rect{roundCard.x + 18.0f, roundCard.y + 94.0f, roundCard.w - 36.0f, 64.0f},
                 10, theme.textSecondary, TextAlign::Left, VAlign::Top, false, false,
                 1.0f, true);
        ui_.text("可以在设置中重新开启。", Rect{roundCard.x + 18.0f, roundCard.y + 166.0f,
                                                roundCard.w - 36.0f, 20.0f},
                 9, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
                 true);
        ButtonOptions goRules;
        goRules.style = ButtonStyle::Secondary;
        goRules.icon = Icon::Sliders;
        goRules.fontSize = 10;
        if (ui_.button("records.gorules",
                       Rect{roundCard.x + 18.0f, roundCard.bottom() - 54.0f,
                            roundCard.w - 36.0f, 36.0f},
                       "打开轮次设置", goRules)) {
            switchPage(2);
            settingsTab_ = 1;
            data_.settings.page = page_;
            data_.settings.settingsTab = settingsTab_;
            markDirty();
        }
    }
}

// ---------------------------------------------------------------------------
// Settings page
// ---------------------------------------------------------------------------

void App::drawSettingsPage()
{
    const Rect tabs{kContentX, 100.0f, 520.0f, 42.0f};
    const int tab = ui_.segmented("settings.tabs", tabs,
                                  {"名单管理", "抽取规则", "外观", "关于", "窗口"},
                                  {Icon::Users, Icon::Target, Icon::Palette, Icon::Info,
                                   Icon::Monitor},
                                  settingsTab_, true, 11);
    if (tab != settingsTab_) {
        ui_.clearFocus(true);
        settingsTab_ = std::clamp(tab, 0, 4);
        data_.settings.settingsTab = settingsTab_;
        markDirty();
    }
    const Rect area{kContentX, 154.0f, contentWidth(), 630.0f};
    switch (settingsTab_) {
    case 1:
        drawRulesSettings(area);
        break;
    case 2:
        drawAppearanceSettings(area);
        break;
    case 3:
        drawAboutSettings(area);
        break;
    case 4:
        drawWindowSettings(area);
        break;
    default:
        drawRosterSettings(area);
        break;
    }
}

void App::drawRosterSettings(const Rect &area)
{
    const UITheme &theme = ui_.theme();
    constexpr float rightWidth = 358.0f;
    const Rect left{area.x, area.y, area.w - rightWidth - 12.0f, area.h};
    const Rect right{left.right() + 12.0f, area.y, rightWidth, area.h};
    ui_.card(left, 14.0f, true);
    ui_.text("名单管理", Rect{left.x + 20.0f, left.y + 16.0f, 180.0f, 22.0f}, 15,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    ui_.text(std::to_string(data_.roster.size()) + " 人 · " +
                 std::to_string(enabledRosterCount(data_)) + " 启用",
             Rect{left.x + 100.0f, left.y + 17.0f, 240.0f, 20.0f}, 9, theme.accent,
             TextAlign::Left, VAlign::Middle, false, true, 1.0f, false);

    const Rect addField{left.x + 18.0f, left.y + 54.0f, left.w - 148.0f, 40.0f};
    TextFieldOptions addOptions;
    addOptions.placeholder = "输入姓名，按回车添加";
    addOptions.icon = Icon::Users;
    addOptions.fontSize = 12;
    addOptions.maxCodepoints = kMaxNameCodepoints;
    const TextFieldResult addResult =
        ui_.textField("roster.add", addField, addNameBuffer_, addOptions);
    ButtonOptions addButton;
    addButton.style = ButtonStyle::Primary;
    addButton.icon = Icon::Plus;
    addButton.fontSize = 11;
    addButton.bold = true;
    addButton.enabled = !trim(addNameBuffer_).empty() &&
                        data_.roster.size() < static_cast<std::size_t>(kMaxRoster);
    if (ui_.button("roster.add.button",
                   Rect{addField.right() + 10.0f, addField.y, 106.0f, 40.0f}, "添加",
                   addButton) ||
        addResult.submitted) {
        addNameFromInput();
    }
    ui_.text("支持中文与英文名字；重复名字会自动拦截。最多 " +
                 std::to_string(kMaxRoster) + " 人；可用右侧开关临时停用成员。",
             Rect{left.x + 20.0f, left.y + 100.0f, left.w - 40.0f, 18.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);

    // Column headers. The right-hand controls use generous touch targets for
    // classroom touchscreens.
    const float rowRight = left.right() - 26.0f;
    const float chipX = rowRight - 198.0f;
    const float toggleX = rowRight - 92.0f;
    const float removeX = rowRight - 36.0f;
    ui_.text("#", Rect{left.x + 22.0f, left.y + 130.0f, 26.0f, 18.0f}, 8,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, true, 1.0f,
             false);
    ui_.text("姓名", Rect{left.x + 58.0f, left.y + 130.0f, 180.0f, 18.0f}, 8,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    ui_.text("本轮状态", Rect{chipX, left.y + 130.0f, 100.0f, 18.0f}, 8,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    ui_.text("启用", Rect{toggleX, left.y + 130.0f, 44.0f, 18.0f}, 8,
             theme.textMuted, TextAlign::Center, VAlign::Middle, false, false, 1.0f,
             false);
    ui_.text("操作", Rect{removeX - 2.0f, left.y + 130.0f, 36.0f, 18.0f}, 8,
             theme.textMuted, TextAlign::Right, VAlign::Middle, false, false, 1.0f,
             false);
    ui_.fill(Rect{left.x + 18.0f, left.y + 152.0f, left.w - 36.0f, 1.0f}, theme.divider);

    const Rect viewport{left.x + 18.0f, left.y + 160.0f, left.w - 44.0f,
                        left.h - 178.0f};
    const float rowHeight = 46.0f;
    const float contentHeight = data_.roster.size() * rowHeight;
    if (ui_.hovered(viewport) && std::fabs(ui_.wheelDelta()) > 0.0f) {
        scrolls_["roster"] -= ui_.wheelDelta() * 46.0f;
        ui_.consumeWheel();
    }
    handleListDragScroll("roster", viewport, contentHeight, 220.0f);
    clampScroll("roster", contentHeight, viewport.h);
    const float scroll = scrollValue("roster");

    if (data_.roster.empty()) {
        ui_.icon(Icon::Users, Rect{left.cx() - 25.0f, viewport.y + 96.0f, 50.0f, 50.0f},
                 withAlpha(theme.textMuted, 150), 1.6f);
        ui_.text("名单还是空的", Rect{left.x + 40.0f, viewport.y + 160.0f,
                                     left.w - 80.0f, 26.0f},
                 14, theme.textMuted, TextAlign::Center, VAlign::Middle, false, false,
                 1.0f, false);
        ui_.text("在上方输入框添加第一位同学，或从右侧批量导入。",
                 Rect{left.x + 40.0f, viewport.y + 190.0f, left.w - 80.0f, 20.0f}, 9,
                 theme.textMuted, TextAlign::Center, VAlign::Middle, false, false, 1.0f,
                 true);
    } else {
        ui_.pushClip(viewport);
        int first = static_cast<int>(std::floor(scroll / rowHeight)) - 1;
        first = std::max(0, first);
        const int last =
            std::min(static_cast<int>(data_.roster.size()),
                     static_cast<int>(std::ceil((scroll + viewport.h) / rowHeight)) + 1);
        for (int i = first; i < last; ++i) {
            Person &person = data_.roster[static_cast<std::size_t>(i)];
            const float rowY = viewport.y + static_cast<float>(i) * rowHeight - scroll;
            const Rect row{viewport.x, rowY, viewport.w, rowHeight - 4.0f};
            const bool hover = ui_.hovered(row);
            if (hover) {
                ui_.roundRect(row, 8.0f, withAlpha(theme.hover, 80));
            }
            ui_.roundRect(Rect{row.x + 8.0f, row.y + 9.0f, 25.0f, 25.0f}, 12.5f,
                          person.enabled ? theme.input
                                         : withAlpha(theme.input, 130));
            ui_.text(std::to_string(i + 1),
                     Rect{row.x + 8.0f, row.y + 9.0f, 25.0f, 25.0f}, 8,
                     person.enabled ? theme.textMuted : withAlpha(theme.textMuted, 120),
                     TextAlign::Center, VAlign::Middle, false, true, 1.0f, false);
            ui_.text(person.name, Rect{row.x + 46.0f, row.y,
                                       std::max(100.0f, chipX - (row.x + 56.0f)),
                                       row.h},
                     12, person.enabled ? theme.text : theme.textMuted,
                     TextAlign::Left, VAlign::Middle, false, false,
                     person.enabled ? 1.0f : 0.75f, true);
            const bool picked = data_.round.picked.count(person.id) != 0;
            const Rect chip{chipX, row.cy() - 11.0f, 92.0f, 22.0f};
            if (!person.enabled) {
                ui_.roundRect(chip, 11.0f, withAlpha(theme.hover, 70));
                ui_.circle(chip.x + 11.0f, chip.cy(), 5.0f, theme.textMuted);
                ui_.text("已停用", Rect{chip.x + 18.0f, chip.y, chip.w - 22.0f, chip.h},
                         8, theme.textMuted, TextAlign::Left, VAlign::Middle, false,
                         false, 1.0f, false);
            } else if (data_.settings.roundLimitEnabled) {
                ui_.roundRect(chip, 11.0f,
                              picked ? withAlpha(theme.accent, 22)
                                     : withAlpha(theme.success, 18));
                ui_.circle(chip.x + 11.0f, chip.cy(), 5.0f,
                           picked ? theme.accent : theme.success);
                ui_.text(picked ? "本轮已抽" : "可抽取",
                         Rect{chip.x + 18.0f, chip.y, chip.w - 22.0f, chip.h}, 8,
                         picked ? theme.accent : theme.success, TextAlign::Left,
                         VAlign::Middle, false, false, 1.0f, false);
            } else {
                ui_.text("自由模式", Rect{chip.x, chip.y, chip.w, chip.h}, 8,
                         theme.textMuted, TextAlign::Left, VAlign::Middle, false, false,
                         1.0f, false);
            }
            const Rect toggle{toggleX, row.cy() - 13.0f, 44.0f, 26.0f};
            if (ui_.toggleSwitch("roster.enabled." + std::to_string(person.id), toggle,
                                 person.enabled)) {
                if (rolling_.rolling) {
                    cancelRolling();
                }
                const std::string name = person.name;
                const bool enabling = !person.enabled;
                setPersonEnabled(data_, static_cast<std::size_t>(i), enabling);
                markDirty();
                saveNow(false);
                toast(enabling ? "已启用「" + name + "」"
                               : "已停用「" + name + "」，本轮标记已清除",
                      kToneInfo);
            }
            const Rect remove{removeX, row.cy() - 18.0f, 36.0f, 36.0f};
            const bool removeHover = ui_.hovered(remove);
            if (removeHover) {
                ui_.roundRect(remove, 9.0f, withAlpha(theme.danger, 24));
                ui_.setPointerCursor();
            }
            ui_.icon(Icon::Trash, Rect{remove.x + 9.0f, remove.y + 9.0f, 18.0f, 18.0f},
                     removeHover ? theme.danger : theme.textMuted, 1.4f);
            if (removeHover && ui_.mousePressed()) {
                removeRosterIndex(static_cast<std::size_t>(i));
                break;
            }
        }
        ui_.popClip();
        ui_.scrollbar(Rect{left.right() - 22.0f, viewport.y, 6.0f, viewport.h}, scroll,
                      contentHeight, viewport.h);
    }

    // Right column.
    const Rect importCard{right.x, right.y, right.w, 230.0f};
    ui_.card(importCard, 14.0f, true);
    ui_.text("批量导入", Rect{importCard.x + 18.0f, importCard.y + 16.0f, 160.0f,
                              22.0f},
             15, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
             false);
    ui_.text("TXT / CSV，一行一个姓名；也可以直接批量粘贴。",
             Rect{importCard.x + 18.0f, importCard.y + 42.0f, importCard.w - 36.0f,
                  30.0f},
             9, theme.textMuted, TextAlign::Left, VAlign::Top, false, false, 1.0f, true);
    ButtonOptions fileImport;
    fileImport.style = ButtonStyle::Secondary;
    fileImport.icon = Icon::Upload;
    fileImport.fontSize = 9;
    if (ui_.button("roster.import.file",
                   Rect{importCard.x + 18.0f, importCard.y + 76.0f,
                        importCard.w - 36.0f, 36.0f},
                   "从文件导入 TXT / CSV", fileImport)) {
        openFileDialog(FileActionImportRoster);
    }
    ButtonOptions clipImport;
    clipImport.style = ButtonStyle::Secondary;
    clipImport.icon = Icon::Copy;
    clipImport.fontSize = 9;
    if (ui_.button("roster.import.clip",
                   Rect{importCard.x + 18.0f, importCard.y + 118.0f,
                        importCard.w - 36.0f, 36.0f},
                   "批量粘贴名单", clipImport)) {
        openBatchPaste();
    }
    const float exportY = importCard.y + 162.0f;
    const float exportW = (importCard.w - 44.0f) * 0.5f;
    ButtonOptions txtButton;
    txtButton.style = ButtonStyle::Soft;
    txtButton.icon = Icon::Download;
    txtButton.fontSize = 9;
    if (ui_.button("roster.export.txt",
                   Rect{importCard.x + 18.0f, exportY, exportW, 34.0f}, "导出 TXT",
                   txtButton)) {
        openFileDialog(FileActionExportRosterTxt);
    }
    ButtonOptions csvButton;
    csvButton.style = ButtonStyle::Ghost;
    csvButton.icon = Icon::Download;
    csvButton.fontSize = 9;
    if (ui_.button("roster.export.csv",
                   Rect{importCard.x + 26.0f + exportW, exportY, exportW, 34.0f},
                   "导出 CSV", csvButton)) {
        openFileDialog(FileActionExportRoster);
    }

    const Rect summaryCard{right.x, right.y + 242.0f, right.w, 174.0f};
    ui_.card(summaryCard, 14.0f, true);
    ui_.text("名单概览", Rect{summaryCard.x + 18.0f, summaryCard.y + 16.0f, 140.0f,
                              22.0f},
             15, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
             false);
    const int picked = countPickedInRound(data_);
    const int activeCount = enabledRosterCount(data_);
    const int remainingActive =
        data_.settings.roundLimitEnabled ? std::max(0, activeCount - picked)
                                         : activeCount;
    const std::array<std::pair<std::string, std::string>, 4> summary = {{
        {std::to_string(data_.roster.size()), "名单总人数"},
        {std::to_string(activeCount), "已启用成员"},
        {std::to_string(data_.settings.roundLimitEnabled ? picked : 0), "本轮已抽中"},
        {std::to_string(remainingActive), "尚未抽中"},
    }};
    for (int i = 0; i < 4; ++i) {
        const float x = summaryCard.x + 18.0f + static_cast<float>(i % 2) * 162.0f;
        const float y = summaryCard.y + 48.0f + static_cast<float>(i / 2) * 56.0f;
        ui_.text(summary[static_cast<std::size_t>(i)].first,
                 Rect{x, y, 140.0f, 26.0f}, 18,
                 i == 1 ? theme.accent : theme.text, TextAlign::Left, VAlign::Middle,
                 true, true, 1.0f, false);
        ui_.text(summary[static_cast<std::size_t>(i)].second,
                 Rect{x, y + 24.0f, 144.0f, 18.0f}, 8, theme.textMuted,
                 TextAlign::Left, VAlign::Middle, false, false, 1.0f, true);
    }
    ui_.fill(Rect{summaryCard.x + 18.0f, summaryCard.y + 154.0f,
                  summaryCard.w - 36.0f, 1.0f},
             theme.divider);
    ui_.text(data_.settings.roundLimitEnabled
                 ? "第 " + std::to_string(data_.round.number) + " 轮进行中"
                 : "轮次限制未开启",
             Rect{summaryCard.x + 18.0f, summaryCard.y + 158.0f, summaryCard.w - 36.0f,
                  14.0f},
             8, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);

    const Rect dangerCard{right.x, right.y + 428.0f, right.w, 202.0f};
    ui_.card(dangerCard, 14.0f, true);
    ui_.text("数据维护", Rect{dangerCard.x + 18.0f, dangerCard.y + 16.0f, 160.0f, 22.0f},
             15, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
             false);
    ui_.text("清空名单不会删除历史抽取记录；如需保留名单，可先导出 TXT / CSV 备份。",
             Rect{dangerCard.x + 18.0f, dangerCard.y + 50.0f, dangerCard.w - 36.0f,
                  44.0f},
             9, theme.textSecondary, TextAlign::Left, VAlign::Top, false, false, 1.0f,
             true);
    ButtonOptions clearButton;
    clearButton.style = ButtonStyle::Danger;
    clearButton.icon = Icon::Trash;
    clearButton.fontSize = 10;
    if (ui_.button("roster.clear",
                   Rect{dangerCard.x + 18.0f, dangerCard.bottom() - 56.0f,
                        dangerCard.w - 36.0f, 38.0f},
                   "清空全部名单", clearButton)) {
        if (data_.roster.empty()) {
            toast("名单已经是空的", kToneInfo);
        } else {
            openConfirm(ConfirmAction::ClearRoster, "清空全部名单？",
                        "名单中的 " + std::to_string(data_.roster.size()) +
                            " 位同学会被移除，本轮标记也会重置。历史抽取记录会保留。",
                        "清空名单", true);
        }
    }
}

void App::drawRulesSettings(const Rect &area)
{
    const UITheme &theme = ui_.theme();
    constexpr float rightWidth = 358.0f;
    const Rect left{area.x, area.y, area.w - rightWidth - 12.0f, area.h};
    const Rect right{left.right() + 12.0f, area.y, rightWidth, area.h};
    ui_.card(left, 14.0f, true);
    ui_.text("轮次抽取限制", Rect{left.x + 20.0f, left.y + 17.0f, 240.0f, 22.0f}, 15,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    ui_.text("开启后，本轮已抽中的同学不会再次出现，直到本轮结束。",
             Rect{left.x + 20.0f, left.y + 44.0f, left.w - 40.0f, 20.0f}, 10,
             theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
    if (ui_.toggleSwitch("rules.limit", Rect{left.x + 20.0f, left.y + 76.0f, 44.0f, 24.0f},
                         data_.settings.roundLimitEnabled)) {
        data_.settings.roundLimitEnabled = !data_.settings.roundLimitEnabled;
        if (!data_.settings.roundLimitEnabled && rolling_.rolling) {
            cancelRolling();
        }
        markDirty();
        toast(data_.settings.roundLimitEnabled ? "已开启轮次限制" : "已关闭轮次限制",
              kToneInfo);
    }
    ui_.text(data_.settings.roundLimitEnabled ? "已开启" : "已关闭",
             Rect{left.x + 74.0f, left.y + 76.0f, 80.0f, 24.0f}, 9,
             data_.settings.roundLimitEnabled ? theme.accent : theme.textMuted,
             TextAlign::Left, VAlign::Middle, false, false, 1.0f, false);
    ui_.text("一轮结束后会自动清空本轮标记；关闭后不受此限制。",
             Rect{left.x + 146.0f, left.y + 76.0f, left.w - 166.0f, 24.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f, true);

    const Rect pickCard{left.x + 18.0f, left.y + 116.0f, left.w - 36.0f, 116.0f};
    ui_.subCard(pickCard, 11.0f, true);
    ui_.text("一轮最大抽取次数", Rect{pickCard.x + 16.0f, pickCard.y + 14.0f, 200.0f,
                                      20.0f},
             10, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
             false);
    ui_.text("达到次数或全员抽完即结束本轮", Rect{pickCard.x + 170.0f,
                                                pickCard.y + 14.0f,
                                                pickCard.w - 186.0f, 20.0f},
             8, theme.textMuted, TextAlign::Right, VAlign::Middle, false, false, 1.0f,
             true);
    if (ui_.intField("rules.max",
                     Rect{pickCard.x + 16.0f, pickCard.y + 40.0f, 190.0f, 40.0f},
                     data_.settings.maxPicksPerRound, 1, 999, 1, 12, true)) {
        markDirty();
    }
    ui_.text("当前启用 " + std::to_string(enabledRosterCount(data_)) + " / " +
                 std::to_string(data_.roster.size()) + " 人，本轮上限 " +
                 std::to_string(data_.settings.maxPicksPerRound) + " 次。",
             Rect{pickCard.x + 224.0f, pickCard.y + 44.0f, pickCard.w - 240.0f, 20.0f},
             9, theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
    ui_.text("仅启用中的成员参与抽取；上限大于启用人数时以全员抽完为准。",
             Rect{pickCard.x + 16.0f, pickCard.y + 86.0f, pickCard.w - 32.0f, 18.0f},
             8, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);

    const Rect statusCard{left.x + 18.0f, left.y + 248.0f, left.w - 36.0f, 174.0f};
    ui_.subCard(statusCard, 11.0f, true);
    ui_.text("本轮进行状态", Rect{statusCard.x + 16.0f, statusCard.y + 14.0f, 160.0f,
                                  20.0f},
             10, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
             false);
    ui_.text(data_.settings.roundLimitEnabled ? "第 " + std::to_string(data_.round.number) +
                                                    " 轮"
                                              : "未启用",
             Rect{statusCard.right() - 100.0f, statusCard.y + 14.0f, 84.0f, 20.0f}, 9,
             data_.settings.roundLimitEnabled ? theme.accent : theme.textMuted,
             TextAlign::Right, VAlign::Middle, true, false, 1.0f, false);
    const int goal = roundGoal(data_);
    const int picked = countPickedInRound(data_);
    const float progress =
        data_.settings.roundLimitEnabled && goal > 0
            ? std::clamp(static_cast<float>(picked) / static_cast<float>(goal), 0.0f, 1.0f)
            : 0.0f;
    ui_.text(std::to_string(std::min(picked, goal)) + " / " + std::to_string(goal),
             Rect{statusCard.x + 16.0f, statusCard.y + 44.0f, 140.0f, 32.0f}, 20,
             theme.text, TextAlign::Left, VAlign::Middle, true, true, 1.0f, false);
    ui_.text(data_.settings.roundLimitEnabled
                 ? (goal <= 0 ? "暂无启用成员"
                              : (isRoundComplete(data_)
                                     ? "本轮已完成"
                                     : "剩余 " +
                                           std::to_string(remainingPickedSlots(data_)) + " 次"))
                 : "关闭后不记录本轮状态",
             Rect{statusCard.x + 174.0f, statusCard.y + 48.0f, statusCard.w - 190.0f,
                  22.0f},
             9, data_.settings.roundLimitEnabled && isRoundComplete(data_)
                    ? theme.success
                    : theme.textSecondary,
             TextAlign::Right, VAlign::Middle, false, false, 1.0f, true);
    ui_.roundRect(Rect{statusCard.x + 16.0f, statusCard.y + 88.0f,
                       statusCard.w - 32.0f, 8.0f},
                  4.0f, withAlpha(theme.inputBorder, 200));
    ui_.roundRect(Rect{statusCard.x + 16.0f, statusCard.y + 88.0f,
                       (statusCard.w - 32.0f) * progress, 8.0f},
                  4.0f, progress >= 0.999f ? theme.success : theme.accent);
    ui_.text("开始于 " + formatDateShortCN(data_.round.startedAt) + " " +
                 formatClock(data_.round.startedAt),
             Rect{statusCard.x + 16.0f, statusCard.y + 108.0f, 240.0f, 18.0f}, 8,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    bool pickedAny = !data_.round.picked.empty();
    (void)pickedAny;
    std::string pickedNames;
    if (pickedAny) {
        int count = 0;
        for (const auto &person : data_.roster) {
            if (data_.round.picked.count(person.id) == 0) {
                continue;
            }
            if (count >= 6) {
                pickedNames += " 等";
                break;
            }
            if (!pickedNames.empty()) {
                pickedNames += "、";
            }
            pickedNames += person.name;
            ++count;
        }
    }
    ui_.text(data_.settings.roundLimitEnabled
                 ? (pickedNames.empty() ? "本轮还没有抽中记录" : "本轮已抽：" + pickedNames)
                 : "轮次限制关闭时，每次抽取都从全体名单中随机。",
             Rect{statusCard.x + 16.0f, statusCard.y + 130.0f, statusCard.w - 32.0f,
                  28.0f},
             9, theme.textSecondary, TextAlign::Left, VAlign::Top, false, false, 1.0f,
             true);

    ButtonOptions resume;
    resume.style = ButtonStyle::Secondary;
    resume.icon = Icon::Refresh;
    resume.fontSize = 10;
    resume.enabled = data_.settings.roundLimitEnabled && enabledRosterCount(data_) > 0;
    if (ui_.button("rules.endround",
                   Rect{left.x + 18.0f, left.y + 440.0f, 180.0f, 38.0f},
                   isRoundComplete(data_) ? "开启新一轮" : "立即结束本轮", resume)) {
        if (!data_.settings.roundLimitEnabled) {
            toast("轮次限制尚未开启", kToneInfo);
        } else {
            finishRoundNow(!isRoundComplete(data_));
        }
    }
    ButtonOptions openData;
    openData.style = ButtonStyle::Ghost;
    openData.icon = Icon::Folder;
    openData.fontSize = 9;
    if (ui_.button("rules.opendata",
                   Rect{left.x + 208.0f, left.y + 440.0f, 140.0f, 38.0f},
                   "打开数据目录", openData)) {
        if (!openFolderInExplorer(dataDir_)) {
            toast("无法打开数据目录，请检查路径是否存在以及访问权限", kToneWarning);
        }
    }
    ui_.text("本轮抽中的人可以在「记录」页查看；配置保存在 data/config.json。",
             Rect{left.x + 20.0f, left.y + 570.0f, left.w - 40.0f, 18.0f}, 8,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
    ui_.icon(Icon::Save, Rect{left.x + 20.0f, left.y + 594.0f, 14.0f, 14.0f},
             theme.success, 1.3f);
    ui_.text("跨天也会保留本轮状态，不会重复抽到本轮已抽中的同学。",
             Rect{left.x + 42.0f, left.y + 590.0f, left.w - 62.0f, 20.0f}, 9,
             theme.success, TextAlign::Left, VAlign::Middle, false, false, 1.0f, true);

    // Right column: explainer and storage.
    const Rect explainCard{right.x, right.y, right.w, 366.0f};
    ui_.card(explainCard, 14.0f, true);
    ui_.text("一轮是怎么计算的？", Rect{explainCard.x + 18.0f, explainCard.y + 16.0f,
                                        300.0f, 22.0f},
             15, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
             false);
    struct Step {
        std::string title;
        std::string body;
    };
    const std::array<Step, 4> steps = {{
        {"本轮内不重复", "开启限制后，已启用成员中抽中的同学会暂时离开候选池。"},
        {"达到上限即结束", "抽满最大次数，或所有已启用成员都被抽中，本轮结束。"},
        {"自动开始新一轮", "下一次点击抽取时自动清空本轮标记，进入下一轮。"},
        {"状态持久化", "本轮标记和轮次编号会实时保存，关闭软件或跨天打开仍然有效。"},
    }};
    float stepY = explainCard.y + 56.0f;
    for (int i = 0; i < 4; ++i) {
        ui_.roundRect(Rect{explainCard.x + 18.0f, stepY + 1.0f, 24.0f, 24.0f}, 12.0f,
                      withAlpha(theme.accent, 22));
        ui_.text(std::to_string(i + 1),
                 Rect{explainCard.x + 18.0f, stepY + 1.0f, 24.0f, 24.0f}, 9,
                 theme.accent, TextAlign::Center, VAlign::Middle, true, true, 1.0f,
                 false);
        ui_.text(steps[static_cast<std::size_t>(i)].title,
                 Rect{explainCard.x + 54.0f, stepY - 2.0f, explainCard.w - 72.0f, 20.0f},
                 10, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
                 true);
        ui_.paragraph(steps[static_cast<std::size_t>(i)].body,
                      Rect{explainCard.x + 54.0f, stepY + 18.0f, explainCard.w - 72.0f,
                           38.0f},
                      9, theme.textSecondary, false, false, 1.0f, 3.0f);
        stepY += 70.0f;
    }
    ui_.text("示例：24 人、一轮上限 8 次。抽满 8 人或 24 人全部抽完时，本轮结束。",
             Rect{explainCard.x + 20.0f, explainCard.bottom() - 48.0f,
                  explainCard.w - 40.0f, 30.0f},
             8, theme.textMuted, TextAlign::Left, VAlign::Top, false, false, 1.0f, true);
    const Rect storageCard{right.x, right.y + 378.0f, right.w, 252.0f};
    ui_.card(storageCard, 14.0f, true);
    ui_.text("数据与存储", Rect{storageCard.x + 18.0f, storageCard.y + 16.0f, 260.0f,
                                 22.0f},
             15, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
             false);
    ui_.icon(Icon::Save, Rect{storageCard.x + 18.0f, storageCard.y + 56.0f, 18.0f, 18.0f},
             theme.success, 1.4f);
    ui_.text("所有改动都会自动保存到本地配置文件。", Rect{storageCard.x + 46.0f,
                                                      storageCard.y + 52.0f,
                                                      storageCard.w - 64.0f, 22.0f},
             9, theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
    const Rect pathBox{storageCard.x + 18.0f, storageCard.y + 84.0f,
                       storageCard.w - 36.0f, 56.0f};
    ui_.subCard(pathBox, 9.0f, true);
    ui_.text(dataDir_, Rect{pathBox.x + 12.0f, pathBox.y, pathBox.w - 24.0f, pathBox.h},
             8, theme.textMuted, TextAlign::Left, VAlign::Middle, false, true, 1.0f,
             true);
    ButtonOptions openData2;
    openData2.style = ButtonStyle::Secondary;
    openData2.icon = Icon::Folder;
    openData2.fontSize = 9;
    if (ui_.button("rules.opendata2",
                   Rect{storageCard.x + 18.0f, storageCard.y + 154.0f,
                        storageCard.w - 36.0f, 34.0f},
                   "打开数据目录", openData2)) {
        if (!openFolderInExplorer(dataDir_)) {
            toast("无法打开数据目录，请检查路径是否存在以及访问权限", kToneWarning);
        }
    }
    ui_.text("数据文件：config.json · 日志：app.log",
             Rect{storageCard.x + 18.0f, storageCard.y + 200.0f,
                  storageCard.w - 36.0f, 18.0f},
             8, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
}

void App::drawAppearanceSettings(const Rect &area)
{
    const UITheme &theme = ui_.theme();
    constexpr float rightWidth = 358.0f;
    const Rect left{area.x, area.y, area.w - rightWidth - 12.0f, area.h};
    const Rect right{left.right() + 12.0f, area.y, rightWidth, area.h};
    ui_.card(left, 14.0f, true);
    ui_.text("壁纸", Rect{left.x + 20.0f, left.y + 16.0f, 160.0f, 22.0f}, 15,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    ui_.text("选择内置壁纸，或拖入本地图片", Rect{left.x + 76.0f, left.y + 17.0f,
                                                left.w - 96.0f, 20.0f},
             9, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);

    static const char *wallpaperNames[] = {"晨雾蓝", "青岚", "暖霞", "星夜"};
    const float tileW = 202.0f;
    const float tileH = 118.0f;
    const float gap = 14.0f;
    const float galleryWidth = tileW * 3.0f + gap * 2.0f;
    const float galleryX = left.x + (left.w - galleryWidth) * 0.5f;
    for (int i = 0; i < 5; ++i) {
        const int col = i % 3;
        const int row = i / 3;
        const float x = galleryX + static_cast<float>(col) * (tileW + gap);
        const float y = left.y + 58.0f + static_cast<float>(row) * 164.0f;
        const Rect image{x, y, tileW, tileH};
        const bool selected = i < 4 ? (data_.settings.wallpaper == i)
                                    : (data_.settings.wallpaper == 4);
        const bool hover = ui_.hovered(image);
        SDL_Texture *texture = nullptr;
        if (i < 4) {
            texture = getBuiltinWallpaper(i);
        } else {
            ensureWallpaperReady();
            texture = customWallpaperTexture_;
        }
        ui_.pushClip(image);
        if (texture) {
            ui_.texture(texture, image, rgba(255, 255, 255), 255.0f / 255.0f, true);
        } else {
            ui_.fill(image, theme.input);
            ui_.icon(Icon::Image, Rect{image.cx() - 20.0f, image.cy() - 20.0f, 40.0f,
                                       40.0f},
                     withAlpha(theme.textMuted, 180), 1.5f);
            ui_.text("选择图片", Rect{image.x, image.cy() + 22.0f, image.w, 20.0f}, 9,
                     theme.textMuted, TextAlign::Center, VAlign::Middle, false, false,
                     1.0f, false);
        }
        ui_.popClip();
        ui_.roundRectOutline(image, 10.0f,
                             selected ? theme.accent
                                      : withAlpha(theme.panelBorder, 220),
                             selected ? 2.2f : 1.0f);
        if (selected) {
            ui_.circle(image.right() - 17.0f, image.y + 17.0f, 22.0f, theme.accent);
            ui_.icon(Icon::Check, Rect{image.right() - 25.0f, image.y + 9.0f, 16.0f,
                                       16.0f},
                     theme.accentText, 1.4f);
        } else if (hover) {
            ui_.roundRectOutline(image, 10.0f, withAlpha(theme.accent, 110), 1.5f);
        }
        const std::string label = i < 4 ? wallpaperNames[i] : "本地图片";
        ui_.text(label, Rect{x + 2.0f, y + tileH + 6.0f, 140.0f, 18.0f}, 9,
                 selected ? theme.accent : theme.textSecondary, TextAlign::Left,
                 VAlign::Middle, selected, false, 1.0f, true);
        if (i == 4 && data_.settings.wallpaper == 4) {
            ui_.text("自定义", Rect{x + 147.0f, y + tileH + 6.0f, 52.0f, 18.0f}, 8,
                     theme.textMuted, TextAlign::Right, VAlign::Middle, false, false,
                     1.0f, false);
        }
        if (hover) {
            ui_.setPointerCursor();
            if (ui_.mousePressed()) {
                if (i < 4) {
                    setWallpaper(i);
                } else {
                    openFileDialog(FileActionWallpaper);
                }
            }
        }
    }

    {
        const int col = 2;
        const int row = 1;
        const float x = galleryX + static_cast<float>(col) * (tileW + gap);
        const float y = left.y + 58.0f + static_cast<float>(row) * 164.0f;
        const Rect drop{x, y, tileW, tileH};
        const bool hover = ui_.hovered(drop);
        ui_.roundRect(drop, 10.0f, theme.input);
        ui_.roundRectOutline(drop, 10.0f,
                             hover ? withAlpha(theme.accent, 120)
                                   : withAlpha(theme.inputBorder, 200),
                             1.0f);
        ui_.icon(Icon::Upload, Rect{drop.cx() - 18.0f, drop.y + 30.0f, 36.0f, 36.0f},
                 hover ? theme.accent : withAlpha(theme.textMuted, 180), 1.4f);
        ui_.text("拖放图片", Rect{drop.x, drop.y + 68.0f, drop.w, 20.0f}, 9,
                 hover ? theme.accent : theme.textSecondary, TextAlign::Center,
                 VAlign::Middle, false, false, 1.0f, false);
        ui_.text("或点击选择", Rect{drop.x, drop.y + 86.0f, drop.w, 16.0f}, 8,
                 theme.textMuted, TextAlign::Center, VAlign::Middle, false, false,
                 1.0f, false);
        ui_.text("拖入图片", Rect{x + 2.0f, y + tileH + 6.0f, 140.0f, 18.0f}, 9,
                 theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
                 true);
        if (hover) {
            ui_.setPointerCursor();
            if (ui_.mousePressed()) {
                openFileDialog(FileActionWallpaper);
            }
        }
    }

    const Rect localBar{left.x + 18.0f, left.y + 398.0f, left.w - 36.0f, 76.0f};
    ui_.subCard(localBar, 11.0f, true);
    ui_.icon(Icon::Image, Rect{localBar.x + 16.0f, localBar.y + 16.0f, 20.0f, 20.0f},
             theme.accent, 1.4f);
    std::string path = data_.settings.wallpaper == 4 && !data_.settings.customWallpaper.empty()
                           ? data_.settings.customWallpaper
                           : "尚未选择本地图片";
    ui_.text("当前：" + path, Rect{localBar.x + 48.0f, localBar.y + 12.0f,
                                  localBar.w - 64.0f, 20.0f},
             9, theme.textSecondary, TextAlign::Left, VAlign::Middle, false, true, 1.0f,
             true);
    ButtonOptions choose;
    choose.style = ButtonStyle::Secondary;
    choose.icon = Icon::Folder;
    choose.fontSize = 9;
    if (ui_.button("appearance.choose",
                   Rect{localBar.x + 14.0f, localBar.y + 38.0f, 150.0f, 28.0f},
                   "选择本地图片", choose)) {
        openFileDialog(FileActionWallpaper);
    }
    ui_.text("支持 PNG / JPG / BMP / WebP，建议使用 16:10 的图片。",
             Rect{localBar.x + 178.0f, localBar.y + 38.0f, localBar.w - 194.0f, 28.0f},
             8, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);

    ui_.text("壁纸会按窗口比例居中裁切。拖拽图片到窗口也可以直接应用。",
             Rect{left.x + 20.0f, left.y + 490.0f, left.w - 40.0f, 20.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
    ui_.text("调整右侧的壁纸不透明度，可以保留界面的清爽感。",
             Rect{left.x + 20.0f, left.y + 514.0f, left.w - 40.0f, 20.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);

    // Right cards.
    const Rect themeCard{right.x, right.y, right.w, 248.0f};
    ui_.card(themeCard, 14.0f, true);
    ui_.text("界面主题", Rect{themeCard.x + 18.0f, themeCard.y + 16.0f, 160.0f, 22.0f},
             15, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
             false);
    const auto themePreview = [&](int themeIndex, const Rect &preview) {
        const bool active = data_.settings.theme == themeIndex;
        const bool hover = ui_.hovered(preview);
        ui_.roundRect(preview, 10.0f,
                      themeIndex == 0 ? rgba(247, 249, 252) : rgba(15, 20, 28));
        ui_.roundRectOutline(preview, 10.0f,
                             active ? theme.accent
                                    : withAlpha(theme.inputBorder, 190),
                             active ? 2.0f : 1.0f);
        ui_.roundRect(Rect{preview.x + 8.0f, preview.y + 8.0f, 41.0f,
                           preview.h - 16.0f},
                      6.0f, themeIndex == 0 ? rgba(255, 255, 255) : rgba(28, 35, 46));
        ui_.roundRect(Rect{preview.x + 57.0f, preview.y + 12.0f,
                           preview.w - 68.0f, 25.0f},
                      5.0f, themeIndex == 0 ? rgba(230, 237, 247) : rgba(55, 67, 84));
        ui_.roundRect(Rect{preview.x + 57.0f, preview.y + 43.0f,
                           preview.w - 68.0f, 31.0f},
                      5.0f, themeIndex == 0 ? rgba(255, 255, 255) : rgba(35, 43, 55));
        ui_.circle(preview.x + 26.0f, preview.y + 25.0f, 14.0f,
                   themeIndex == 0 ? theme.accent : lighten(theme.accent, 0.15f));
        ui_.text(themeIndex == 0 ? "明亮" : "暗夜",
                 Rect{preview.x + 8.0f, preview.bottom() - 25.0f, preview.w - 16.0f,
                      18.0f},
                 8, themeIndex == 0 ? rgba(72, 87, 108) : rgba(165, 177, 194),
                 TextAlign::Right, VAlign::Middle, true, false, 1.0f, false);
        if (hover) {
            ui_.setPointerCursor();
            if (ui_.mousePressed()) {
                data_.settings.theme = themeIndex;
                markDirty();
            }
        }
    };
    themePreview(0, Rect{themeCard.x + 18.0f, themeCard.y + 50.0f, 146.0f, 92.0f});
    themePreview(1, Rect{themeCard.x + 178.0f, themeCard.y + 50.0f, 146.0f, 92.0f});
    ui_.text("强调色", Rect{themeCard.x + 18.0f, themeCard.y + 160.0f, 100.0f, 18.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    for (int i = 0; i < 5; ++i) {
        const SDL_Color color = accentColorFor(i, data_.settings.theme == 1);
        const Rect swatch{themeCard.x + 76.0f + static_cast<float>(i) * 45.0f,
                          themeCard.y + 154.0f, 30.0f, 30.0f};
        const bool active = data_.settings.accent == i;
        const bool hover = ui_.hovered(swatch);
        if (active) {
            ui_.circle(swatch.cx(), swatch.cy(), 34.0f, withAlpha(color, 35));
        }
        ui_.circle(swatch.cx(), swatch.cy(), 24.0f, color);
        ui_.circle(swatch.cx(), swatch.cy(), 14.0f, withAlpha(rgba(255, 255, 255), 30));
        if (active) {
            ui_.icon(Icon::Check, Rect{swatch.cx() - 7.0f, swatch.cy() - 7.0f, 14.0f,
                                       14.0f},
                     rgba(255, 255, 255), 1.6f);
        } else if (hover) {
            ui_.circle(swatch.cx(), swatch.cy(), 28.0f, withAlpha(color, 30));
            ui_.setPointerCursor();
        }
        if (hover && ui_.mousePressed()) {
            data_.settings.accent = i;
            markDirty();
        }
    }
    ui_.text("同一套主题会应用到按钮、进度和选中状态。",
             Rect{themeCard.x + 18.0f, themeCard.y + 202.0f, themeCard.w - 36.0f, 20.0f},
             8, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);

    const Rect opacityCard{right.x, right.y + 260.0f, right.w, 224.0f};
    ui_.card(opacityCard, 14.0f, true);
    ui_.text("透明度", Rect{opacityCard.x + 18.0f, opacityCard.y + 16.0f, 140.0f, 22.0f},
             15, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
             false);
    ui_.text("壁纸不透明度", Rect{opacityCard.x + 18.0f, opacityCard.y + 52.0f, 180.0f,
                                 18.0f},
             9, theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    ui_.text(std::to_string(data_.settings.wallpaperOpacity) + "%",
             Rect{opacityCard.right() - 76.0f, opacityCard.y + 52.0f, 58.0f, 18.0f}, 9,
             theme.accent, TextAlign::Right, VAlign::Middle, true, true, 1.0f, false);
    if (ui_.slider("appearance.wallopacity",
                   Rect{opacityCard.x + 18.0f, opacityCard.y + 72.0f,
                        opacityCard.w - 36.0f, 24.0f},
                   data_.settings.wallpaperOpacity, 20, 100, 1)) {
        markDirty();
    }
    ui_.text("面板不透明度", Rect{opacityCard.x + 18.0f, opacityCard.y + 112.0f, 180.0f,
                                  18.0f},
             9, theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    ui_.text(std::to_string(data_.settings.panelOpacity) + "%",
             Rect{opacityCard.right() - 76.0f, opacityCard.y + 112.0f, 58.0f, 18.0f}, 9,
             theme.accent, TextAlign::Right, VAlign::Middle, true, true, 1.0f, false);
    if (ui_.slider("appearance.panelopacity",
                   Rect{opacityCard.x + 18.0f, opacityCard.y + 132.0f,
                        opacityCard.w - 36.0f, 24.0f},
                   data_.settings.panelOpacity, 60, 100, 1)) {
        markDirty();
    }
    ui_.text("壁纸越透明，界面越像磨砂卡片；降低面板不透明度会让壁纸更明显。",
             Rect{opacityCard.x + 18.0f, opacityCard.y + 170.0f, opacityCard.w - 36.0f,
                  34.0f},
             8, theme.textMuted, TextAlign::Left, VAlign::Top, false, false, 1.0f, true);

    const Rect resetCard{right.x, right.y + 496.0f, right.w, 134.0f};
    ui_.card(resetCard, 14.0f, true);
    ui_.text("恢复默认外观", Rect{resetCard.x + 18.0f, resetCard.y + 16.0f, 220.0f,
                                   22.0f},
             13, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
             false);
    ui_.text("重置主题色、壁纸和透明度，不影响名单和轮次。",
             Rect{resetCard.x + 18.0f, resetCard.y + 42.0f, resetCard.w - 36.0f, 30.0f},
             8, theme.textMuted, TextAlign::Left, VAlign::Top, false, false, 1.0f, true);
    ButtonOptions resetOptions;
    resetOptions.style = ButtonStyle::Secondary;
    resetOptions.icon = Icon::Refresh;
    resetOptions.fontSize = 9;
    if (ui_.button("appearance.reset",
                   Rect{resetCard.x + 18.0f, resetCard.bottom() - 44.0f,
                        resetCard.w - 36.0f, 30.0f},
                   "恢复默认外观", resetOptions)) {
        openConfirm(ConfirmAction::ResetAppearance, "恢复默认外观？",
                    "主题、强调色、壁纸与透明度会恢复默认值，名单和轮次不会变化。",
                    "恢复默认", false);
    }
}

void App::drawAboutSettings(const Rect &area)
{
    const UITheme &theme = ui_.theme();
    constexpr float rightWidth = 358.0f;
    const Rect left{area.x, area.y, area.w - rightWidth - 12.0f, area.h};
    const Rect right{left.right() + 12.0f, area.y, rightWidth, area.h};
    ui_.card(left, 14.0f, true);

    const Rect logo{left.x + 28.0f, left.y + 28.0f, 64.0f, 64.0f};
    ui_.roundRect(logo, 18.0f, theme.accent);
    ui_.circle(logo.x + 18.0f, logo.y + 16.0f, 38.0f, withAlpha(rgba(255, 255, 255), 20));
    ui_.roundRectOutline(logo, 18.0f, withAlpha(rgba(255, 255, 255), 50), 1.0f);
    ui_.text("点", logo, 32, theme.accentText, TextAlign::Center, VAlign::Middle, true,
             false, 1.0f, false);
    ui_.text("点名器", Rect{left.x + 110.0f, left.y + 30.0f, 240.0f, 32.0f}, 26,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    ui_.text("Class Picker", Rect{left.x + 111.0f, left.y + 60.0f, 180.0f, 18.0f}, 10,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, true, 1.0f,
             false);
    const int sdlVersion = SDL_GetVersion();
    const std::string versionText =
        "v1.2.0  ·  SDL " +
        std::to_string(SDL_VERSIONNUM_MAJOR(sdlVersion)) + "." +
        std::to_string(SDL_VERSIONNUM_MINOR(sdlVersion)) + "." +
        std::to_string(SDL_VERSIONNUM_MICRO(sdlVersion));
    ui_.roundRect(Rect{left.x + 110.0f, left.y + 84.0f, 186.0f, 24.0f}, 12.0f,
                  withAlpha(theme.accent, 18));
    ui_.text(versionText, Rect{left.x + 110.0f, left.y + 84.0f, 186.0f, 24.0f}, 8,
             theme.accent, TextAlign::Center, VAlign::Middle, false, true, 1.0f, false);
    ui_.text("一个为课堂准备的随机点名工具", Rect{left.x + 330.0f, left.y + 40.0f,
                                                left.w - 360.0f, 24.0f},
             11, theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false,
             1.0f, true);
    ui_.text("纯 SDL_Renderer 2D 绘制  ·  不使用 SDL_GPU", Rect{left.x + 330.0f,
                                                              left.y + 68.0f,
                                                              left.w - 360.0f, 20.0f},
             9, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
    ui_.fill(Rect{left.x + 28.0f, left.y + 124.0f, left.w - 56.0f, 1.0f}, theme.divider);

    ui_.text("关于", Rect{left.x + 28.0f, left.y + 144.0f, 100.0f, 20.0f}, 11,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    ui_.paragraph(
        "点名器把随机选择做成了一件看得见的事：名字可以手动暂停，号码表可以展示随机过程，数学公式也能成为抽取的依据。"
        "一轮内不重复、跨天延续、名单持久化和壁纸外观，都为了更顺手地站在讲台上。",
        Rect{left.x + 28.0f, left.y + 170.0f, left.w - 56.0f, 72.0f}, 10,
        theme.textSecondary, false, false, 1.0f, 5.0f);

    ui_.text("已包含的能力", Rect{left.x + 28.0f, left.y + 258.0f, 200.0f, 20.0f}, 11,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    struct Feature {
        Icon icon;
        std::string title;
        std::string detail;
    };
    const std::array<Feature, 4> features = {{
        {Icon::Dice, "三种抽取方式", "手动暂停、随机数表和公式随机，一键切换。"},
        {Icon::Target, "一轮内不重复", "可设置一轮上限，全员抽完或达到上限自动结束。"},
        {Icon::Save, "本地持久化", "名单、轮次和历史自动保存，跨天继续本轮状态。"},
        {Icon::Palette, "可更换外观", "内置壁纸、自定义图片、主题色和透明度。"},
    }};
    float featureY = left.y + 290.0f;
    for (const auto &feature : features) {
        const Rect iconRect{left.x + 28.0f, featureY + 4.0f, 24.0f, 24.0f};
        ui_.roundRect(iconRect, 7.0f, withAlpha(theme.accent, 18));
        ui_.icon(feature.icon, Rect{iconRect.x + 5.0f, iconRect.y + 5.0f, 14.0f, 14.0f},
                 theme.accent, 1.3f);
        ui_.text(feature.title, Rect{left.x + 64.0f, featureY + 2.0f, 180.0f, 20.0f}, 10,
                 theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
        ui_.text(feature.detail, Rect{left.x + 220.0f, featureY + 2.0f,
                                      left.w - 250.0f, 20.0f},
                 9, theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false,
                 1.0f, true);
        featureY += 36.0f;
    }

    ui_.text("技术栈", Rect{left.x + 28.0f, left.y + 448.0f, 100.0f, 20.0f}, 11,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    const std::array<std::string, 5> tech = {"C++20", "SDL3", "SDL_Renderer",
                                            "SDL3_ttf", "SDL3_image"};
    float chipX = left.x + 98.0f;
    for (const auto &label : tech) {
        const float width = ui_.measure(label, 8, false, true).width + 22.0f;
        const Rect chip{chipX, left.y + 446.0f, width, 24.0f};
        ui_.roundRect(chip, 12.0f, theme.input);
        ui_.roundRectOutline(chip, 12.0f, withAlpha(theme.inputBorder, 160), 1.0f);
        ui_.text(label, chip, 8, theme.textSecondary, TextAlign::Center,
                 VAlign::Middle, false, true, 1.0f, false);
        chipX += width + 7.0f;
    }
    ui_.fill(Rect{left.x + 28.0f, left.y + 494.0f, left.w - 56.0f, 1.0f}, theme.divider);
    ui_.text("SDK 与第三方库遵循各自的开源许可证。界面由 SDL3 渲染，不依赖系统 WebView。",
             Rect{left.x + 28.0f, left.y + 514.0f, left.w - 56.0f, 20.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f, true);
    ui_.text("专为课堂随机抽取设计 · Made with SDL3",
             Rect{left.x + 28.0f, left.bottom() - 38.0f, left.w - 56.0f, 20.0f}, 9,
             theme.textMuted, TextAlign::Center, VAlign::Middle, false, false, 1.0f,
             true);

    const Rect keysCard{right.x, right.y, right.w, 300.0f};
    ui_.card(keysCard, 14.0f, true);
    ui_.text("快捷键", Rect{keysCard.x + 18.0f, keysCard.y + 16.0f, 160.0f, 22.0f}, 15,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    struct Shortcut {
        std::string key;
        std::string label;
    };
    const std::array<Shortcut, 6> shortcuts = {{
        {"Space", "开始 / 暂停抽取"},
        {"1 / 2 / 3", "切换抽取方式"},
        {"F12", "保存当前截图"},
        {"F1", "打开关于页面"},
        {"Esc", "关闭弹窗 / 取消滚动"},
        {"Ctrl+V", "在输入框中粘贴"},
    }};
    float keyY = keysCard.y + 56.0f;
    for (const auto &shortcut : shortcuts) {
        const std::string key = shortcut.key;
        const float keyWidth =
            std::max(54.0f, ui_.measure(key, 8, false, true).width + 22.0f);
        const Rect keycap{keysCard.x + 18.0f, keyY, keyWidth, 24.0f};
        ui_.roundRect(keycap, 6.0f, theme.panelStrong);
        ui_.roundRectOutline(keycap, 6.0f, withAlpha(theme.inputBorder, 190), 1.0f);
        ui_.text(key, keycap, 8, theme.textSecondary, TextAlign::Center, VAlign::Middle,
                 false, true, 1.0f, false);
        ui_.text(shortcut.label, Rect{keycap.right() + 12.0f, keyY, keysCard.w - keyWidth -
                                                                       48.0f, 24.0f},
                 9, theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false,
                 1.0f, true);
        keyY += 35.0f;
    }
    ui_.text("提示：点击名字舞台不会触发抽取，请使用按钮或空格键。",
             Rect{keysCard.x + 18.0f, keysCard.bottom() - 38.0f, keysCard.w - 36.0f,
                  20.0f},
             8, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);

    const Rect dataCard{right.x, right.y + 312.0f, right.w, 318.0f};
    ui_.card(dataCard, 14.0f, true);
    ui_.text("数据与版本", Rect{dataCard.x + 18.0f, dataCard.y + 16.0f, 200.0f, 22.0f},
             15, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
             false);
    ui_.text("所有信息都保存在本地，不会上传到网络。",
             Rect{dataCard.x + 18.0f, dataCard.y + 44.0f, dataCard.w - 36.0f, 20.0f}, 9,
             theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
    const Rect pathBox{dataCard.x + 18.0f, dataCard.y + 76.0f, dataCard.w - 36.0f,
                       74.0f};
    ui_.subCard(pathBox, 9.0f, true);
    ui_.text("数据目录", Rect{pathBox.x + 12.0f, pathBox.y + 8.0f, 100.0f, 16.0f}, 8,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    ui_.paragraph(dataDir_, Rect{pathBox.x + 12.0f, pathBox.y + 26.0f,
                                  pathBox.w - 24.0f, 40.0f},
                  8, theme.textSecondary, false, true, 1.0f, 1.0f);
    ButtonOptions openData;
    openData.style = ButtonStyle::Secondary;
    openData.icon = Icon::Folder;
    openData.fontSize = 9;
    if (ui_.button("about.opendata",
                   Rect{dataCard.x + 18.0f, dataCard.y + 164.0f,
                        dataCard.w - 36.0f, 34.0f},
                   "打开数据目录", openData)) {
        if (!openFolderInExplorer(dataDir_)) {
            toast("无法打开数据目录，请检查路径是否存在以及访问权限", kToneWarning);
        }
    }
    ButtonOptions screenshotButton;
    screenshotButton.style = ButtonStyle::Secondary;
    screenshotButton.icon = Icon::Image;
    screenshotButton.fontSize = 9;
    if (ui_.button("about.screenshot",
                   Rect{dataCard.x + 18.0f, dataCard.y + 208.0f,
                        dataCard.w - 36.0f, 34.0f},
                   "保存当前界面截图", screenshotButton)) {
        pendingScreenshotPath_ = screenshot();
    }
    ui_.text("截图会保存到 data/screenshots。",
             Rect{dataCard.x + 18.0f, dataCard.y + 252.0f, dataCard.w - 36.0f, 18.0f}, 8,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
    ui_.text("点名器 v1.2.0 · 2026",
             Rect{dataCard.x + 18.0f, dataCard.bottom() - 36.0f, dataCard.w - 36.0f,
                  18.0f},
             8, theme.textMuted, TextAlign::Center, VAlign::Middle, false, true, 1.0f,
             false);
}

void App::drawWindowSettings(const Rect &area)
{
    const UITheme &theme = ui_.theme();
    constexpr float rightWidth = 358.0f;
    const Rect left{area.x, area.y, area.w - rightWidth - 12.0f, area.h};
    const Rect right{left.right() + 12.0f, area.y, rightWidth, area.h};

    SDL_Rect usable{0, 0, 0, 0};
    const bool hasUsable = displayUsableBounds(usable);
    int actualW = 0;
    int actualH = 0;
    SDL_GetWindowSize(window_, &actualW, &actualH);

    ui_.card(left, 14.0f, true);
    ui_.text("窗口与分辨率", Rect{left.x + 20.0f, left.y + 16.0f, 220.0f, 22.0f}, 15,
             theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
    ui_.text("窗口大小固定，不允许拖拽缩放；在这里切换分辨率即可。",
             Rect{left.x + 20.0f, left.y + 42.0f, left.w - 40.0f, 20.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);

    const Rect autoCard{left.x + 18.0f, left.y + 70.0f, left.w - 36.0f, 56.0f};
    const bool autoSelected = data_.settings.windowPreset == 0;
    const bool autoHover = ui_.hovered(autoCard);
    ui_.roundRect(autoCard, 10.0f,
                  autoSelected ? withAlpha(theme.accent, theme.dark ? 32 : 22)
                               : (autoHover ? withAlpha(theme.hover, 110)
                                            : theme.input));
    ui_.roundRectOutline(autoCard, 10.0f,
                         autoSelected ? withAlpha(theme.accent, 120)
                                      : withAlpha(theme.inputBorder, 180),
                         autoSelected ? 1.8f : 1.0f);
    ui_.roundRect(Rect{autoCard.x + 12.0f, autoCard.y + 14.0f, 28.0f, 28.0f}, 8.0f,
                  withAlpha(theme.accent, autoSelected ? 28 : 16));
    ui_.icon(Icon::Monitor,
             Rect{autoCard.x + 18.0f, autoCard.y + 20.0f, 16.0f, 16.0f},
             autoSelected ? theme.accent : theme.textSecondary, 1.4f);
    ui_.text("自动适配", Rect{autoCard.x + 50.0f, autoCard.y + 9.0f, 220.0f, 20.0f}, 11,
             autoSelected ? theme.accent : theme.text, TextAlign::Left, VAlign::Middle,
             true, false, 1.0f, false);
    ui_.text("自动选择当前屏幕可容纳的最大推荐固定尺寸",
             Rect{autoCard.x + 50.0f, autoCard.y + 29.0f, autoCard.w - 150.0f, 18.0f}, 8,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
    ui_.text(std::to_string(actualW) + " × " + std::to_string(actualH),
             Rect{autoCard.right() - 132.0f, autoCard.y + 9.0f, 118.0f, 20.0f}, 9,
             autoSelected ? theme.accent : theme.textSecondary, TextAlign::Right,
             VAlign::Middle, true, true, 1.0f, false);
    ui_.text(autoSelected ? "当前" : "切换",
             Rect{autoCard.right() - 132.0f, autoCard.y + 29.0f, 118.0f, 18.0f}, 8,
             autoSelected ? theme.success : theme.textMuted, TextAlign::Right,
             VAlign::Middle, false, false, 1.0f, false);
    if (autoHover) {
        ui_.setPointerCursor();
        if (ui_.mousePressed() && !autoSelected) {
            applyWindowResolution(0, false);
        }
    }

    const int availablePresets = [&]() {
        int count = 0;
        for (int i = 1; i < kWindowPresetCount; ++i) {
            if (hasUsable && windowPresetFits(i, usable)) {
                ++count;
            }
        }
        return count;
    }();

    const float gap = 10.0f;
    const float tileW = (left.w - 36.0f - gap) * 0.5f;
    const float tileH = 56.0f;
    const float gridTop = autoCard.bottom() + 12.0f;
    for (int i = 1; i < kWindowPresetCount; ++i) {
        const int slot = i - 1;
        const int col = slot % 2;
        const int row = slot / 2;
        const Rect tile{left.x + 18.0f + static_cast<float>(col) * (tileW + gap),
                        gridTop + static_cast<float>(row) * (tileH + gap), tileW,
                        tileH};
        const bool fits = hasUsable && windowPresetFits(i, usable);
        const bool selected = data_.settings.windowPreset == i;
        const bool hover = fits && ui_.hovered(tile);
        ui_.roundRect(tile, 10.0f,
                      selected ? withAlpha(theme.accent, theme.dark ? 32 : 22)
                               : (hover ? withAlpha(theme.hover, 110) : theme.input));
        ui_.roundRectOutline(tile, 10.0f,
                             selected ? withAlpha(theme.accent, 120)
                                      : withAlpha(theme.inputBorder, 180),
                             selected ? 1.8f : 1.0f);
        ui_.text(windowPresetLabel(i), Rect{tile.x + 12.0f, tile.y + 7.0f,
                                            tile.w - 70.0f, 20.0f},
                 11, !fits ? withAlpha(theme.textMuted, 150)
                           : (selected ? theme.accent : theme.text),
                 TextAlign::Left, VAlign::Middle, true, false, 1.0f, false);
        ui_.text(windowPresetAspectLabel(i),
                 Rect{tile.right() - 54.0f, tile.y + 7.0f, 42.0f, 20.0f}, 8,
                 fits ? theme.textMuted : withAlpha(theme.textMuted, 120),
                 TextAlign::Right, VAlign::Middle, false, false, 1.0f, false);
        ui_.text(!fits ? "超出屏幕" : (selected ? "当前使用" : "可用"),
                 Rect{tile.x + 12.0f, tile.y + 30.0f, tile.w - 24.0f, 16.0f}, 8,
                 !fits ? theme.danger : (selected ? theme.success : theme.textMuted),
                 TextAlign::Left, VAlign::Middle, false, false, 1.0f, false);
        if (selected) {
            ui_.icon(Icon::Check,
                     Rect{tile.right() - 22.0f, tile.bottom() - 22.0f, 12.0f, 12.0f},
                     theme.accent, 1.4f);
        }
        if (hover) {
            ui_.setPointerCursor();
            if (ui_.mousePressed() && !selected) {
                applyWindowResolution(i, false);
            }
        }
    }

    const float gridBottom =
        gridTop + 5.0f * (tileH + gap) - gap;
    ui_.fill(Rect{left.x + 18.0f, gridBottom + 14.0f, left.w - 36.0f, 1.0f},
             theme.divider);
    ui_.icon(Icon::Info,
             Rect{left.x + 20.0f, gridBottom + 26.0f, 14.0f, 14.0f}, theme.textMuted,
             1.3f);
    ui_.text("窗口尺寸固定后不能拖动边缘缩放。切换分辨率会立即居中并自动保存。",
             Rect{left.x + 42.0f, gridBottom + 22.0f, left.w - 62.0f, 24.0f}, 9,
             theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);

    const Rect adaptCard{left.x + 18.0f, left.bottom() - 112.0f, left.w - 36.0f,
                         94.0f};
    ui_.subCard(adaptCard, 11.0f, true);
    ui_.icon(Icon::Monitor,
             Rect{adaptCard.x + 16.0f, adaptCard.y + 16.0f, 18.0f, 18.0f},
             theme.accent, 1.4f);
    ui_.text("分辨率切换后", Rect{adaptCard.x + 44.0f, adaptCard.y + 12.0f, 180.0f,
                                  24.0f},
             10, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
             false);
    ui_.text("界面会立即按新的窗口宽度重新排布，不会拉伸文字或裁切卡片。",
             Rect{adaptCard.x + 16.0f, adaptCard.y + 40.0f, adaptCard.w - 32.0f, 18.0f},
             9, theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false,
             1.0f, true);
    ui_.text("16:9 使用更宽的横向画布，16:10 保持经典布局。",
             Rect{adaptCard.x + 16.0f, adaptCard.y + 60.0f, adaptCard.w - 32.0f, 18.0f},
             8, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);
    ui_.text("教室触摸屏建议选择 1920×1080 或 2560×1440。",
             Rect{adaptCard.x + 16.0f, adaptCard.y + 78.0f, adaptCard.w - 32.0f, 14.0f},
             8, theme.accent, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             true);

    // Right: current window / display.
    const Rect currentCard{right.x, right.y, right.w, 300.0f};
    ui_.card(currentCard, 14.0f, true);
    ui_.text("当前窗口", Rect{currentCard.x + 18.0f, currentCard.y + 16.0f, 160.0f,
                               22.0f},
             15, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
             false);
    ui_.roundRect(Rect{currentCard.x + 18.0f, currentCard.y + 56.0f, 38.0f, 38.0f},
                  11.0f, withAlpha(theme.accent, 18));
    ui_.icon(Icon::Monitor,
             Rect{currentCard.x + 27.0f, currentCard.y + 65.0f, 20.0f, 20.0f},
             theme.accent, 1.5f);
    ui_.text("固定窗口尺寸", Rect{currentCard.x + 68.0f, currentCard.y + 56.0f,
                                  currentCard.w - 86.0f, 16.0f},
             9, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);
    ui_.text(std::to_string(actualW) + " × " + std::to_string(actualH),
             Rect{currentCard.x + 68.0f, currentCard.y + 72.0f,
                  currentCard.w - 86.0f, 22.0f},
             16, theme.text, TextAlign::Left, VAlign::Middle, true, true, 1.0f,
             false);
    ui_.fill(Rect{currentCard.x + 18.0f, currentCard.y + 112.0f,
                  currentCard.w - 36.0f, 1.0f},
             theme.divider);
    const auto infoRow = [&](float y, const std::string &label,
                             const std::string &value) {
        ui_.text(label, Rect{currentCard.x + 18.0f, y, 100.0f, 20.0f}, 9,
                 theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
                 false);
        ui_.text(value, Rect{currentCard.x + 108.0f, y, currentCard.w - 126.0f, 20.0f},
                 9, theme.textSecondary, TextAlign::Right, VAlign::Middle, true, true,
                 1.0f, true);
    };
    infoRow(currentCard.y + 126.0f, "逻辑画布",
            std::to_string(static_cast<int>(std::lround(canvasWidth_))) + " × 800");
    infoRow(currentCard.y + 152.0f, "宽高比",
            std::to_string(actualW) + " : " + std::to_string(actualH));
    infoRow(currentCard.y + 178.0f, "当前方案",
            data_.settings.windowPreset == 0 ? "自动适配"
                                             : windowPresetLabel(data_.settings.windowPreset));
    ButtonOptions center;
    center.style = ButtonStyle::Secondary;
    center.icon = Icon::Monitor;
    center.fontSize = 9;
    if (ui_.button("window.center",
                   Rect{currentCard.x + 18.0f, currentCard.bottom() - 54.0f,
                        currentCard.w - 36.0f, 36.0f},
                   "窗口居中", center)) {
        centerWindow();
        toast("窗口已居中", kToneInfo);
    }

    const Rect displayCard{right.x, right.y + 312.0f, right.w, 318.0f};
    ui_.card(displayCard, 14.0f, true);
    ui_.text("显示器与可用尺寸", Rect{displayCard.x + 18.0f,
                                       displayCard.y + 16.0f, 220.0f, 22.0f},
             15, theme.text, TextAlign::Left, VAlign::Middle, true, false, 1.0f,
             false);
    ui_.text(hasUsable ? std::to_string(usable.w) + " × " + std::to_string(usable.h)
                       : "无法读取屏幕信息",
             Rect{displayCard.x + 18.0f, displayCard.y + 46.0f,
                  displayCard.w - 36.0f, 22.0f},
             12, hasUsable ? theme.accent : theme.textMuted, TextAlign::Left,
             VAlign::Middle, true, true, 1.0f, false);
    ui_.text("桌面可用区域（已扣除任务栏，预设判断预留标题栏）", Rect{displayCard.x + 18.0f,
                                                                     displayCard.y + 68.0f,
                                                                     displayCard.w - 36.0f,
                                                                     18.0f},
             8, theme.textMuted, TextAlign::Left, VAlign::Middle, false, false, 1.0f,
             false);

    const Rect screen{displayCard.x + 18.0f, displayCard.y + 96.0f,
                      displayCard.w - 36.0f, 104.0f};
    ui_.roundRect(screen, 10.0f, theme.input);
    ui_.roundRectOutline(screen, 10.0f, withAlpha(theme.inputBorder, 180), 1.0f);
    if (hasUsable) {
        const float innerW = screen.w - 20.0f;
        const float innerH = screen.h - 20.0f;
        const float scale =
            std::min(innerW / static_cast<float>(usable.w),
                     innerH / static_cast<float>(usable.h));
        const float monitorW = static_cast<float>(usable.w) * scale;
        const float monitorH = static_cast<float>(usable.h) * scale;
        const Rect monitor{screen.cx() - monitorW * 0.5f,
                           screen.cy() - monitorH * 0.5f, monitorW, monitorH};
        ui_.roundRect(monitor, 4.0f, withAlpha(theme.panelStrong, 210));
        ui_.roundRectOutline(monitor, 4.0f, withAlpha(theme.inputBorder, 210), 1.0f);
        const float winW = std::min(monitor.w, actualW * scale);
        const float winH = std::min(monitor.h, actualH * scale);
        const Rect win{monitor.cx() - winW * 0.5f, monitor.cy() - winH * 0.5f, winW,
                       winH};
        ui_.roundRect(win, 3.0f, withAlpha(theme.accent, theme.dark ? 55 : 35));
        ui_.roundRectOutline(win, 3.0f, theme.accent, 1.4f);
        ui_.text("窗口", win, 7, theme.accent, TextAlign::Center, VAlign::Middle,
                 true, false, 1.0f, false);
    }
    ui_.fill(Rect{displayCard.x + 18.0f, displayCard.y + 216.0f,
                  displayCard.w - 36.0f, 1.0f},
             theme.divider);
    ui_.text("可用固定分辨率：" + std::to_string(availablePresets) + " / " +
                 std::to_string(kWindowPresetCount - 1),
             Rect{displayCard.x + 18.0f, displayCard.y + 230.0f,
                  displayCard.w - 36.0f, 18.0f},
             9, theme.textSecondary, TextAlign::Left, VAlign::Middle, false, false,
             1.0f, false);
    ui_.text("窗口大小保存在 config.json 中，下次启动会沿用；若超出当前屏幕，启动时会自动回退。",
             Rect{displayCard.x + 18.0f, displayCard.y + 254.0f,
                  displayCard.w - 36.0f, 44.0f},
             8, theme.textMuted, TextAlign::Left, VAlign::Top, false, false, 1.0f,
             true);
}

} // namespace cp
