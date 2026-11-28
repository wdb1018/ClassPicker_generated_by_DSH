#include "model.h"

#include "json.h"
#include "util.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <set>
#include <sstream>

namespace cp {

namespace {

const char *kDefaultNames[] = {
    "陈子墨", "林清越", "沈知夏", "周亦辰", "苏念安", "许星辞",
    "顾言川", "江晚晴", "温以宁", "陆时屿", "唐予安", "叶南乔",
    "宋知遇", "程稚初", "韩明轩", "白若溪", "邵云舟", "夏栀",
    "秦昭",   "何与时", "方语迟", "罗一诺", "高远",   "谢知微",
};

int clampInt(int value, int low, int high)
{
    return std::max(low, std::min(high, value));
}

bool isDuplicate(const AppData &data, const std::string &name, int ignoreIndex = -1)
{
    for (std::size_t i = 0; i < data.roster.size(); ++i) {
        if (static_cast<int>(i) == ignoreIndex) {
            continue;
        }
        if (data.roster[i].name == name) {
            return true;
        }
    }
    return false;
}

json::Value historyToJson(const HistoryEntry &entry)
{
    json::Value item = json::Value::object();
    item["time"] = entry.time;
    item["round"] = entry.round;
    item["mode"] = entry.mode;
    json::Value names = json::Value::array();
    for (const auto &name : entry.names) {
        names.pushBack(name);
    }
    item["names"] = std::move(names);
    item["detail"] = entry.detail;
    return item;
}

HistoryEntry historyFromJson(const json::Value &item)
{
    HistoryEntry entry;
    entry.time = static_cast<std::int64_t>(item["time"].asInt(0));
    entry.round = static_cast<int>(item["round"].asInt(1));
    entry.mode = clampInt(static_cast<int>(item["mode"].asInt(0)), 0, 2);
    if (item["names"].isArray()) {
        for (const auto &name : item["names"].items()) {
            std::string text = trimName(name.asString());
            if (!text.empty()) {
                entry.names.push_back(std::move(text));
            }
        }
    }
    entry.detail = item["detail"].asString();
    return entry;
}

} // namespace

std::string defaultFormulaExpression()
{
    return "frac(abs(sin(seed * 0.017 + i * 12.9898) * 43758.5453))";
}

AppData makeDefaultData()
{
    AppData data;
    data.version = 1;
    data.settings.customFormula = defaultFormulaExpression();
    data.settings.roundLimitEnabled = true;
    data.settings.maxPicksPerRound = 8;
    data.settings.drawCount = 3;
    data.settings.randomFactor = 2026;
    data.settings.allowRepeat = false;
    data.settings.formulaPreset = 0;
    data.settings.simpleSpeed = 1;
    data.settings.theme = 0;
    data.settings.accent = 0;
    data.settings.wallpaper = 0;
    data.settings.wallpaperOpacity = 100;
    data.settings.panelOpacity = 94;
    data.settings.settingsTab = 0;
    data.settings.windowPreset = 0;
    data.settings.windowW = 1280;
    data.settings.windowH = 800;
    data.round.number = 1;
    data.round.startedAt = nowSeconds();

    int id = 1;
    for (const char *name : kDefaultNames) {
        data.roster.push_back(Person{id++, name, true});
    }
    data.nextPersonId = id;
    return data;
}

void sanitizeData(AppData &data)
{
    if (data.version < 1) {
        data.version = 1;
    }

    Settings &s = data.settings;
    s.maxPicksPerRound = clampInt(s.maxPicksPerRound, 1, 999);
    s.drawCount = clampInt(s.drawCount, kMinDrawCount, kMaxDrawCount);
    s.randomFactor = clampInt(s.randomFactor, 0, kMaxRandomFactor);
    s.formulaPreset = clampInt(s.formulaPreset, 0, 3);
    s.simpleSpeed = clampInt(s.simpleSpeed, 0, 2);
    s.theme = clampInt(s.theme, 0, 1);
    s.accent = clampInt(s.accent, 0, 4);
    s.wallpaper = clampInt(s.wallpaper, 0, 4);
    s.wallpaperOpacity = clampInt(s.wallpaperOpacity, 20, 100);
    s.panelOpacity = clampInt(s.panelOpacity, 60, 100);
    s.page = clampInt(s.page, 0, 2);
    s.mode = clampInt(s.mode, 0, 2);
    s.settingsTab = clampInt(s.settingsTab, 0, 4);
    s.windowPreset = clampInt(s.windowPreset, 0, kMaxWindowPreset);
    s.windowW = clampInt(s.windowW, 900, 3840);
    s.windowH = clampInt(s.windowH, 563, 2400);
    if (s.customFormula.empty()) {
        s.customFormula = defaultFormulaExpression();
    }
    if (s.customFormula.size() > 512) {
        s.customFormula.resize(512);
    }
    if (s.wallpaper != 4) {
        s.customWallpaper.clear();
    }

    // Normalize roster, keeping the first occurrence of every name.
    std::vector<Person> roster;
    roster.reserve(data.roster.size());
    std::set<int> usedIds;
    std::set<std::string> usedNames;
    int maxId = 0;
    for (auto &person : data.roster) {
        person.name = trimName(person.name);
        if (person.name.empty()) {
            continue;
        }
        person.name = utf8Truncate(person.name, kMaxNameCodepoints);
        if (usedNames.count(person.name) != 0) {
            continue;
        }
        usedNames.insert(person.name);
        if (person.id <= 0 || usedIds.count(person.id) != 0) {
            person.id = 1;
            while (usedIds.count(person.id) != 0) {
                ++person.id;
            }
        }
        usedIds.insert(person.id);
        maxId = std::max(maxId, person.id);
        roster.push_back(person);
        if (roster.size() >= static_cast<std::size_t>(kMaxRoster)) {
            break;
        }
    }
    data.roster = std::move(roster);
    data.nextPersonId = std::max(data.nextPersonId, maxId + 1);
    if (data.nextPersonId < 1) {
        data.nextPersonId = 1;
    }

    data.round.number = std::max(1, data.round.number);
    if (data.round.startedAt <= 0) {
        data.round.startedAt = nowSeconds();
    }
    std::set<int> validPicked;
    for (int id : data.round.picked) {
        const Person *person = findPersonById(data, id);
        if (person != nullptr && person->enabled) {
            validPicked.insert(id);
        }
    }
    data.round.picked = std::move(validPicked);

    if (data.history.size() > static_cast<std::size_t>(kHistoryLimit)) {
        data.history.erase(data.history.begin(),
                           data.history.end() - static_cast<std::ptrdiff_t>(kHistoryLimit));
    }
    for (auto &entry : data.history) {
        entry.round = std::max(1, entry.round);
        entry.mode = clampInt(entry.mode, 0, 2);
        if (entry.names.size() > 64) {
            entry.names.resize(64);
        }
        if (entry.detail.size() > 512) {
            entry.detail.resize(512);
        }
    }
}

bool loadData(const std::filesystem::path &path, AppData &data, std::string &error)
{
    std::string text;
    if (!readTextFile(path, text, error)) {
        return false;
    }
    if (text.rfind("\xEF\xBB\xBF", 0) == 0) {
        text.erase(0, 3);
    }
    std::string parseError;
    json::Value root = json::Value::parse(text, parseError);
    if (!parseError.empty() || !root.isObject()) {
        error = "配置文件解析失败：" + (parseError.empty() ? "根节点不是对象" : parseError);
        return false;
    }

    AppData loaded = makeDefaultData();
    // A saved roster may legitimately be empty, so start from a clean object when
    // the roster field exists.
    if (root.contains("roster")) {
        loaded.roster.clear();
    }
    loaded.version = static_cast<int>(root["version"].asInt(1));
    if (root.contains("nextPersonId")) {
        loaded.nextPersonId = static_cast<int>(root["nextPersonId"].asInt(1));
    }

    if (root["roster"].isArray()) {
        for (const auto &personValue : root["roster"].items()) {
            Person person;
            person.id = static_cast<int>(personValue["id"].asInt(0));
            person.name = personValue["name"].asString();
            person.enabled = personValue["enabled"].asBool(true);
            if (!person.name.empty()) {
                loaded.roster.push_back(std::move(person));
            }
        }
    }

    if (root.contains("settings")) {
        const json::Value &s = root["settings"];
        loaded.settings.roundLimitEnabled = s["roundLimitEnabled"].asBool(true);
        loaded.settings.maxPicksPerRound = static_cast<int>(s["maxPicksPerRound"].asInt(8));
        loaded.settings.drawCount = static_cast<int>(s["drawCount"].asInt(3));
        loaded.settings.randomFactor = static_cast<int>(s["randomFactor"].asInt(2026));
        loaded.settings.allowRepeat = s["allowRepeat"].asBool(false);
        loaded.settings.formulaPreset = static_cast<int>(s["formulaPreset"].asInt(0));
        loaded.settings.customFormula = s["customFormula"].asString(defaultFormulaExpression());
        loaded.settings.simpleSpeed = static_cast<int>(s["simpleSpeed"].asInt(1));
        loaded.settings.theme = static_cast<int>(s["theme"].asInt(0));
        loaded.settings.accent = static_cast<int>(s["accent"].asInt(0));
        loaded.settings.wallpaper = static_cast<int>(s["wallpaper"].asInt(0));
        loaded.settings.customWallpaper = s["customWallpaper"].asString();
        loaded.settings.wallpaperOpacity =
            static_cast<int>(s["wallpaperOpacity"].asInt(100));
        loaded.settings.panelOpacity = static_cast<int>(s["panelOpacity"].asInt(94));
        loaded.settings.page = static_cast<int>(s["page"].asInt(0));
        loaded.settings.mode = static_cast<int>(s["mode"].asInt(0));
        loaded.settings.settingsTab = static_cast<int>(s["settingsTab"].asInt(0));
        loaded.settings.windowPreset = static_cast<int>(s["windowPreset"].asInt(0));
        loaded.settings.windowW = static_cast<int>(s["windowW"].asInt(1280));
        loaded.settings.windowH = static_cast<int>(s["windowH"].asInt(800));
    }

    loaded.round.number = static_cast<int>(root["round"]["number"].asInt(1));
    loaded.round.startedAt =
        static_cast<std::int64_t>(root["round"]["startedAt"].asInt(nowSeconds()));
    if (root["round"]["picked"].isArray()) {
        for (const auto &item : root["round"]["picked"].items()) {
            const int id = static_cast<int>(item.asInt(0));
            if (id > 0) {
                loaded.round.picked.insert(id);
            }
        }
    }

    if (root["history"].isArray()) {
        for (const auto &item : root["history"].items()) {
            if (!item.isObject()) {
                continue;
            }
            loaded.history.push_back(historyFromJson(item));
        }
    }

    sanitizeData(loaded);
    data = std::move(loaded);
    return true;
}

bool saveData(const std::filesystem::path &path, const AppData &data, std::string &error)
{
    json::Value root = json::Value::object();
    root["version"] = 1;
    root["nextPersonId"] = data.nextPersonId;

    json::Value settingsValue = json::Value::object();
    const Settings &s = data.settings;
    settingsValue["roundLimitEnabled"] = s.roundLimitEnabled;
    settingsValue["maxPicksPerRound"] = s.maxPicksPerRound;
    settingsValue["drawCount"] = s.drawCount;
    settingsValue["randomFactor"] = s.randomFactor;
    settingsValue["allowRepeat"] = s.allowRepeat;
    settingsValue["formulaPreset"] = s.formulaPreset;
    settingsValue["customFormula"] = s.customFormula;
    settingsValue["simpleSpeed"] = s.simpleSpeed;
    settingsValue["theme"] = s.theme;
    settingsValue["accent"] = s.accent;
    settingsValue["wallpaper"] = s.wallpaper;
    settingsValue["customWallpaper"] = s.customWallpaper;
    settingsValue["wallpaperOpacity"] = s.wallpaperOpacity;
    settingsValue["panelOpacity"] = s.panelOpacity;
    settingsValue["page"] = s.page;
    settingsValue["mode"] = s.mode;
    settingsValue["settingsTab"] = s.settingsTab;
    settingsValue["windowPreset"] = s.windowPreset;
    settingsValue["windowW"] = s.windowW;
    settingsValue["windowH"] = s.windowH;
    root["settings"] = std::move(settingsValue);

    json::Value rosterValue = json::Value::array();
    for (const auto &person : data.roster) {
        json::Value item = json::Value::object();
        item["id"] = person.id;
        item["name"] = person.name;
        item["enabled"] = person.enabled;
        rosterValue.pushBack(std::move(item));
    }
    root["roster"] = std::move(rosterValue);

    json::Value roundValue = json::Value::object();
    roundValue["number"] = data.round.number;
    roundValue["startedAt"] = data.round.startedAt;
    json::Value pickedValue = json::Value::array();
    for (int id : data.round.picked) {
        pickedValue.pushBack(id);
    }
    roundValue["picked"] = std::move(pickedValue);
    root["round"] = std::move(roundValue);

    json::Value historyValue = json::Value::array();
    for (const auto &entry : data.history) {
        historyValue.pushBack(historyToJson(entry));
    }
    root["history"] = std::move(historyValue);

    const std::string text = root.dump(2) + "\n";
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    if (!writeTextFile(temporary, text, error)) {
        return false;
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    ec.clear();
    std::filesystem::rename(temporary, path, ec);
    if (ec) {
        std::filesystem::remove(temporary, ec);
        error = "保存配置文件失败";
        return false;
    }
    return true;
}

Person *findPersonByName(AppData &data, const std::string &name)
{
    for (auto &person : data.roster) {
        if (person.name == name) {
            return &person;
        }
    }
    return nullptr;
}

const Person *findPersonById(const AppData &data, int id)
{
    for (const auto &person : data.roster) {
        if (person.id == id) {
            return &person;
        }
    }
    return nullptr;
}

bool addRosterName(AppData &data, std::string name, std::string &reason)
{
    name = trimName(name);
    if (name.empty()) {
        reason = "名字不能为空";
        return false;
    }
    if (utf8Length(name) > kMaxNameCodepoints) {
        reason = "名字太长了，最多 24 个字符";
        return false;
    }
    if (isDuplicate(data, name)) {
        reason = "名单中已经有「" + name + "」了";
        return false;
    }
    if (data.roster.size() >= static_cast<std::size_t>(kMaxRoster)) {
        reason = "名单最多支持 500 人";
        return false;
    }
    data.roster.push_back(Person{data.nextPersonId++, name, true});
    return true;
}

bool removeRosterAt(AppData &data, std::size_t index)
{
    if (index >= data.roster.size()) {
        return false;
    }
    const int id = data.roster[index].id;
    data.round.picked.erase(id);
    data.roster.erase(data.roster.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

bool setPersonEnabled(AppData &data, std::size_t index, bool enabled)
{
    if (index >= data.roster.size()) {
        return false;
    }
    Person &person = data.roster[index];
    if (person.enabled == enabled) {
        return false;
    }
    person.enabled = enabled;
    if (!enabled) {
        // A disabled member is no longer part of this round's candidate pool.
        // Clearing the mark lets a re-enabled member participate again.
        data.round.picked.erase(person.id);
    }
    return true;
}

void clearRoster(AppData &data)
{
    data.roster.clear();
    data.nextPersonId = 1;
    data.round = RoundState{};
    data.round.number = 1;
    data.round.startedAt = nowSeconds();
}

int importRosterNames(AppData &data, const std::vector<std::string> &names, int &skipped,
                      int &tooLong)
{
    int imported = 0;
    skipped = 0;
    tooLong = 0;
    for (const auto &raw : names) {
        std::string name = trimName(raw);
        if (name.empty()) {
            continue;
        }
        if (utf8Length(name) > kMaxNameCodepoints) {
            ++tooLong;
            continue;
        }
        std::string reason;
        if (!addRosterName(data, name, reason)) {
            ++skipped;
            continue;
        }
        ++imported;
    }
    return imported;
}

void appendHistory(AppData &data, HistoryEntry entry)
{
    if (entry.names.size() > 64) {
        entry.names.resize(64);
    }
    data.history.push_back(std::move(entry));
    if (data.history.size() > static_cast<std::size_t>(kHistoryLimit)) {
        data.history.erase(data.history.begin(),
                           data.history.end() - static_cast<std::ptrdiff_t>(kHistoryLimit));
    }
}

void clearHistory(AppData &data)
{
    data.history.clear();
}

int enabledRosterCount(const AppData &data)
{
    int count = 0;
    for (const auto &person : data.roster) {
        if (person.enabled) {
            ++count;
        }
    }
    return count;
}

std::vector<int> eligiblePersonIds(const AppData &data)
{
    std::vector<int> ids;
    ids.reserve(data.roster.size());
    for (const auto &person : data.roster) {
        if (!person.enabled) {
            continue;
        }
        if (data.settings.roundLimitEnabled &&
            data.round.picked.count(person.id) != 0) {
            continue;
        }
        ids.push_back(person.id);
    }
    return ids;
}

int roundGoal(const AppData &data)
{
    const int active = enabledRosterCount(data);
    if (active <= 0) {
        return 0;
    }
    return std::min(data.settings.maxPicksPerRound, active);
}

bool isRoundComplete(const AppData &data)
{
    if (!data.settings.roundLimitEnabled) {
        return false;
    }
    const int goal = roundGoal(data);
    if (goal <= 0) {
        return false;
    }
    return static_cast<int>(data.round.picked.size()) >= goal;
}

int remainingPickedSlots(const AppData &data)
{
    if (!data.settings.roundLimitEnabled) {
        return 999999;
    }
    return std::max(0, roundGoal(data) - static_cast<int>(data.round.picked.size()));
}

void advanceRound(AppData &data)
{
    data.round.number += 1;
    data.round.picked.clear();
    data.round.startedAt = nowSeconds();
}

bool prepareRoundForDraw(AppData &data)
{
    if (data.roster.empty() || enabledRosterCount(data) <= 0) {
        return false;
    }
    if (data.settings.roundLimitEnabled && isRoundComplete(data)) {
        advanceRound(data);
    }
    return true;
}

void recordRoundPicks(AppData &data, const std::vector<int> &personIds)
{
    if (!data.settings.roundLimitEnabled) {
        return;
    }
    for (int id : personIds) {
        const Person *person = findPersonById(data, id);
        if (person != nullptr && person->enabled) {
            data.round.picked.insert(id);
        }
    }
}

int countPickedInRound(const AppData &data)
{
    return static_cast<int>(data.round.picked.size());
}

int todayDrawCount(const AppData &data)
{
    const std::string today = formatDateCN(nowSeconds());
    int count = 0;
    for (const auto &entry : data.history) {
        if (formatDateCN(entry.time) == today) {
            ++count;
        }
    }
    return count;
}

int todayPersonCount(const AppData &data)
{
    const std::string today = formatDateCN(nowSeconds());
    int count = 0;
    for (const auto &entry : data.history) {
        if (formatDateCN(entry.time) == today) {
            count += static_cast<int>(entry.names.size());
        }
    }
    return count;
}

std::string modeName(int mode)
{
    switch (mode) {
    case 0:
        return "简单抽取";
    case 1:
        return "随机数表";
    case 2:
        return "公式随机";
    default:
        return "抽取";
    }
}

std::string roundSummaryText(const AppData &data)
{
    if (!data.settings.roundLimitEnabled) {
        return "自由模式";
    }
    return "第 " + std::to_string(data.round.number) + " 轮 · " +
           std::to_string(data.round.picked.size()) + " / " +
           std::to_string(roundGoal(data));
}

} // namespace cp
