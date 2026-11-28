#pragma once

#include "formula.h"
#include "model.h"
#include "ui.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace cp {

struct LaunchOptions {
    std::string dataDir;
    std::string capturePath;
    bool offscreen = false;
    bool demo = false;
    int page = -1;
    int settingsTab = -1;
    int mode = -1;
    int modal = 0;
    bool drawSelfTest = false;
    int windowWidth = 0;  // debug capture override
    int windowHeight = 0;
    int applyWindowPreset = -1;
    int clickX = -1;  // debug click injection, logical coordinates
    int clickY = -1;
    int dragX1 = -1;  // debug drag injection, logical coordinates
    int dragY1 = -1;
    int dragX2 = -1;
    int dragY2 = -1;
};

LaunchOptions parseLaunchOptions(int argc, char **argv);
int runApplication(const LaunchOptions &options);

class App {
public:
    App();
    ~App();

    int run(const LaunchOptions &options);

private:
    struct DrawResult {
        bool valid = false;
        int mode = 0;
        int round = 1;
        std::vector<int> personIds;
        std::vector<std::string> names;
        std::vector<int> tableCells;
        std::vector<double> formulaValues;
        std::uint64_t seed = 0;
        std::string detail;
        double revealTime = 0.0;
    };

    struct Toast {
        std::string text;
        int tone = 0; // 0 info, 1 success, 2 warning, 3 error
        double createdAt = 0.0;
        double duration = 3.0;
    };

    struct Particle {
        float x = 0.0f;
        float y = 0.0f;
        float vx = 0.0f;
        float vy = 0.0f;
        float size = 3.0f;
        float life = 1.0f;
        float maxLife = 1.0f;
        SDL_Color color = rgba(255, 255, 255);
    };

    struct NumberTable {
        std::vector<int> values;
        std::uint64_t seed = 0;
        int cursor = 0;
        std::vector<int> lastUsedCells;
        int lastStartCursor = -1;
        int factor = -1;
    };

    struct RollingState {
        bool rolling = false;
        std::vector<int> ids;
        int index = 0;
        double nextTick = 0.0;
        double tickInterval = 0.085;
        double animStart = 0.0;
        std::string previousName;
        std::string currentName;
    };

    enum class ModalKind { None, Confirm, Table, FormulaEditor, BatchPaste };
    enum class ConfirmAction {
        None,
        EndRound,
        ClearRoster,
        ClearHistory,
        ResetAppearance
    };

    struct ModalState {
        ModalKind kind = ModalKind::None;
        std::string title;
        std::string message;
        std::string confirmLabel;
        bool danger = false;
        ConfirmAction action = ConfirmAction::None;
    };

    struct FileDialogResult {
        int action = 0;
        std::string path;
        std::string error;
        bool canceled = false;
    };

    enum FileAction {
        FileActionWallpaper = 1,
        FileActionImportRoster = 2,
        FileActionExportRoster = 3,
        FileActionExportHistory = 4,
        FileActionExportRosterTxt = 5,
    };

    struct DialogUserData {
        App *app = nullptr;
        int action = 0;
    };

    static void SDLCALL fileDialogCallback(void *userdata, const char *const *filelist,
                                           int filter);

    bool initialize(const LaunchOptions &options);
    void shutdown();
    bool runDrawSelfTest();
    void loadOrCreateData();
    void createWindowAndRenderer();
    void updateLogicalPresentation();
    void centerWindow();
    bool displayUsableBounds(SDL_Rect &usable) const;
    bool windowPresetFits(int presetIndex, const SDL_Rect &usable) const;
    int chooseAutoWindowPreset(const SDL_Rect &usable) const;
    void resolveWindowSize(int presetIndex, int &width, int &height) const;
    void applyWindowResolution(int presetIndex, bool startup);
    float contentRight() const;
    float contentWidth() const;
    float rightColumnWidth() const;
    Rect drawHeroRect() const;
    Rect drawStageRect() const;
    void applyLaunchOverrides();
    void populateDemo();
    void pollEvents();
    void update(double dt);
    void draw();
    void drawBackground();
    void drawSidebar();
    void drawHeader();
    void drawDrawPage();
    void drawHeroCard(const Rect &rect);
    void drawProgressCard(const Rect &rect);
    void drawRecentCard(const Rect &rect);
    void drawModeConfigCard(const Rect &rect);
    void drawSimpleConfig(const Rect &content);
    void drawTableConfig(const Rect &content);
    void drawFormulaConfig(const Rect &content);
    void drawSimpleStage(const Rect &stage);
    void drawResultStage(const Rect &stage);
    void drawRecordsPage();
    void drawSettingsPage();
    void drawRosterSettings(const Rect &area);
    void drawRulesSettings(const Rect &area);
    void drawAppearanceSettings(const Rect &area);
    void drawAboutSettings(const Rect &area);
    void drawWindowSettings(const Rect &area);
    void drawModal();
    void drawConfirmModal(const Rect &rect);
    void drawTableModal(const Rect &rect);
    void drawFormulaModal(const Rect &rect);
    void drawBatchPasteModal(const Rect &rect);
    void drawToasts();
    void drawConfetti(const Rect &clipRect);

    void switchPage(int page);
    void switchMode(int mode);
    void startRolling();
    void stopRolling();
    void cancelRolling();
    void performMultiDraw();
    void drawFromNumberTable();
    void drawFromFormula();
    void commitDrawResult(DrawResult result);
    void finishRoundNow(bool askConfirmation);
    void performConfirmAction();
    void openConfirm(ConfirmAction action, const std::string &title,
                     const std::string &message, const std::string &confirmLabel,
                     bool danger);
    void openTableModal();
    void openFormulaEditor();
    void saveFormulaEditor();
    void openBatchPaste();
    void closeBatchPaste();
    void handleBatchPasteKey(const SDL_KeyboardEvent &event);
    void insertBatchPasteText(std::string_view text);
    void pasteClipboardToBatch();
    std::vector<std::string> batchPasteNames() const;
    void importBatchPaste();
    bool ensureFormulaValid();
    void generateNumberTable(bool notify);
    void addNameFromInput();
    void importNamesFromText(const std::string &text);
    void removeRosterIndex(std::size_t index);
    void clearRosterNow();
    void saveNow(bool notifyOnError = true);
    void markDirty();
    void toast(std::string text, int tone = 0);
    void spawnConfetti(const Rect &area, int count);
    void updateConfetti(double dt);
    void processFileResults();
    void openFileDialog(int action);
    void setWallpaper(int index);
    bool setCustomWallpaper(const std::string &path, bool notify);
    void ensureWallpaperReady();
    SDL_Texture *getBuiltinWallpaper(int index);
    void destroyWallpapers();
    void resetAppearance();
    std::string currentFormulaExpression() const;
    std::string currentPageTitle() const;
    std::string currentPageSubtitle() const;
    std::string dataPathText() const;
    std::string screenshot();
    bool saveScreenshotTo(const std::string &path);
    int drawIntervalMs() const;
    float scrollValue(const std::string &key) const;
    void setScrollValue(const std::string &key, float value);
    void clampScroll(const std::string &key, float contentHeight, float viewHeight);
    void handleListDragScroll(const std::string &key, const Rect &viewport,
                              float contentHeight, float excludeRight = 0.0f);
    std::vector<const HistoryEntry *> filteredHistory() const;
    void enqueueFileResult(int action, std::string path, std::string error, bool canceled);
    bool isImagePath(const std::string &path) const;

    // Platform resources
    SDL_Window *window_ = nullptr;
    SDL_Renderer *renderer_ = nullptr;
    UI ui_;
    FILE *logFile_ = nullptr;
    float canvasWidth_ = 1280.0f;

    // Application state
    AppData data_;
    LaunchOptions options_;
    std::string dataDir_;
    std::string configPath_;
    std::string assetDir_;
    std::string logPath_;
    std::string startupError_;
    std::string startupNotice_;
    bool firstRun_ = false;
    bool dirty_ = false;
    double saveAt_ = 0.0;
    bool saveErrorShown_ = false;
    bool running_ = true;

    double now_ = 0.0;
    double lastFrameTime_ = 0.0;
    std::uint64_t lastTicks_ = 0;
    double startTime_ = 0.0;

    int page_ = 0;
    int settingsTab_ = 0;
    int mode_ = 0;
    int historyFilter_ = -1;
    int captureFrame_ = 0;
    int captureWaitFrames_ = 6;

    std::string addNameBuffer_;
    std::string formulaEditBuffer_;
    std::string formulaEditError_;
    bool formulaEditOpened_ = false;
    std::string batchPasteBuffer_;
    std::string batchPasteComposition_;
    int batchPasteCursor_ = 0;
    float batchPasteScroll_ = 0.0f;
    Rect batchPasteArea_{};
    double batchPasteCursorMovedAt_ = 0.0;
    bool batchPasteDragActive_ = false;
    bool batchPasteDragScrolling_ = false;
    float batchPasteDragLastY_ = 0.0f;
    float batchPasteDragTotal_ = 0.0f;

    ModalState modal_;
    bool modalOpenedThisFrame_ = false;
    std::vector<Toast> toasts_;
    std::vector<Particle> confetti_;
    std::unordered_map<std::string, float> scrolls_;

    struct DragScrollState {
        bool active = false;
        bool scrolling = false;
        std::string key;
        float startX = 0.0f;
        float startY = 0.0f;
        float lastY = 0.0f;
        float total = 0.0f;
    };
    DragScrollState dragScroll_;

    DrawResult lastResult_;
    RollingState rolling_;
    NumberTable numberTable_;
    Formula activeFormula_;
    std::string compiledFormulaExpression_;
    std::string formulaError_;

    SDL_Texture *builtinWallpapers_[4] = {nullptr, nullptr, nullptr, nullptr};
    SDL_Texture *customWallpaperTexture_ = nullptr;
    std::string customWallpaperLoadedPath_;
    bool customWallpaperLoadFailed_ = false;

    std::mutex dialogMutex_;
    std::vector<FileDialogResult> dialogResults_;

    bool captureRequested_ = false;
    std::string pendingCapturePath_;
    std::string pendingScreenshotPath_;
    std::uint64_t rngState_ = 0;

    int eventFrameCounter_ = 0;
};

} // namespace cp
