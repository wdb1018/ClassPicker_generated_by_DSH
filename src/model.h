#pragma once

#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace cp {

struct Person {
    int id = 0;
    std::string name;
    bool enabled = true;
};

struct HistoryEntry {
    std::int64_t time = 0;
    int round = 1;
    int mode = 0;
    std::vector<std::string> names;
    std::string detail;
};

struct Settings {
    bool roundLimitEnabled = true;
    int maxPicksPerRound = 8;

    int drawCount = 3;
    int randomFactor = 2026;
    bool allowRepeat = false;
    int formulaPreset = 0;
    std::string customFormula;
    int simpleSpeed = 1;

    int theme = 0; // 0 = light, 1 = dark
    int accent = 0;
    int wallpaper = 0; // 0..3 built-in, 4 = custom image
    std::string customWallpaper;
    int wallpaperOpacity = 100;
    int panelOpacity = 94;

    int page = 0;
    int mode = 0;
    int settingsTab = 0;
    // 0 = auto (largest stable preset that fits the display), 1..9 = fixed
    // window presets. The window itself is never user-resizable.
    int windowPreset = 0;
    int windowW = 1280;
    int windowH = 800;
};

struct RoundState {
    int number = 1;
    std::set<int> picked;
    std::int64_t startedAt = 0;
};

struct AppData {
    int version = 1;
    Settings settings;
    std::vector<Person> roster;
    int nextPersonId = 1;
    RoundState round;
    std::vector<HistoryEntry> history;
};

constexpr int kHistoryLimit = 200;
constexpr int kMaxRoster = 500;
constexpr int kMaxNameCodepoints = 24;
constexpr int kMinDrawCount = 1;
constexpr int kMaxDrawCount = 30;
constexpr int kMaxRandomFactor = 9999999;
// auto + nine fixed sizes (16:9 and 16:10); see app.cpp for the preset table.
constexpr int kMaxWindowPreset = 9;

AppData makeDefaultData();
bool loadData(const std::filesystem::path &path, AppData &data, std::string &error);
bool saveData(const std::filesystem::path &path, const AppData &data, std::string &error);
void sanitizeData(AppData &data);
std::string defaultFormulaExpression();

Person *findPersonByName(AppData &data, const std::string &name);
const Person *findPersonById(const AppData &data, int id);
bool addRosterName(AppData &data, std::string name, std::string &reason);
bool removeRosterAt(AppData &data, std::size_t index);
bool setPersonEnabled(AppData &data, std::size_t index, bool enabled);
void clearRoster(AppData &data);
int importRosterNames(AppData &data, const std::vector<std::string> &names, int &skipped,
                      int &tooLong);
void appendHistory(AppData &data, HistoryEntry entry);
void clearHistory(AppData &data);

int enabledRosterCount(const AppData &data);
std::vector<int> eligiblePersonIds(const AppData &data);
int remainingPickedSlots(const AppData &data);
int roundGoal(const AppData &data);
bool isRoundComplete(const AppData &data);
void advanceRound(AppData &data);
bool prepareRoundForDraw(AppData &data);
void recordRoundPicks(AppData &data, const std::vector<int> &personIds);
int countPickedInRound(const AppData &data);
int todayDrawCount(const AppData &data);
int todayPersonCount(const AppData &data);
std::string modeName(int mode);
std::string roundSummaryText(const AppData &data);

} // namespace cp
