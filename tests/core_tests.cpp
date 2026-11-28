#include "formula.h"
#include "model.h"
#include "util.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>

using namespace cp;

namespace {

int failures = 0;

void expect(bool condition, const std::string &message)
{
    if (condition) {
        std::cout << "[ok]   " << message << '\n';
    } else {
        std::cout << "[FAIL] " << message << '\n';
        ++failures;
    }
}

void testThresholds()
{
    AppData data = makeDefaultData();
    expect(data.roster.size() == 24, "default roster has 24 people");
    expect(enabledRosterCount(data) == 24, "default enabled count is 24");
    data.settings.roundLimitEnabled = true;
    data.settings.maxPicksPerRound = 8;
    expect(roundGoal(data) == 8, "round goal respects max picks");
    expect(remainingPickedSlots(data) == 8, "remaining slots starts at 8");

    std::vector<int> eligible = eligiblePersonIds(data);
    expect(eligible.size() == 24, "all enabled people are eligible");
    for (int i = 0; i < 8 && i < static_cast<int>(eligible.size()); ++i) {
        recordRoundPicks(data, {eligible[static_cast<std::size_t>(i)]});
    }
    expect(isRoundComplete(data), "round completes at max picks");
    expect(remainingPickedSlots(data) == 0, "no slots remain after completion");
    const int oldRound = data.round.number;
    expect(prepareRoundForDraw(data), "prepare succeeds with an enabled roster");
    expect(data.round.number == oldRound + 1, "new round starts on next draw");
    expect(data.round.picked.empty(), "new round clears picked ids");
    expect(eligiblePersonIds(data).size() == 24, "all people return in a new round");
}

void testDisabledMembers()
{
    AppData data = makeDefaultData();
    data.settings.maxPicksPerRound = 99;
    const int id = data.roster[0].id;
    const int secondId = data.roster[1].id;
    recordRoundPicks(data, {id, secondId});
    expect(data.round.picked.size() == 2, "picks recorded before disabling");

    expect(setPersonEnabled(data, 0, false), "disable member updates state");
    expect(!findPersonById(data, id)->enabled, "disabled member keeps state");
    expect(data.round.picked.count(id) == 0, "disabling removes the member's round mark");
    expect(enabledRosterCount(data) == 23, "enabled count decreases");
    expect(eligiblePersonIds(data).size() == 22, "disabled member is not eligible");
    expect(roundGoal(data) == 23, "round goal is based on enabled members");

    for (const auto &person : data.roster) {
        if (person.enabled) {
            recordRoundPicks(data, {person.id});
        }
    }
    expect(isRoundComplete(data), "round completes when all enabled members are picked");
    expect(setPersonEnabled(data, 0, true), "re-enable member");
    expect(enabledRosterCount(data) == 24, "enabled count returns to 24");
}

void testRoundLimitOff()
{
    AppData data = makeDefaultData();
    data.settings.roundLimitEnabled = false;
    data.settings.maxPicksPerRound = 3;
    recordRoundPicks(data, {data.roster[0].id});
    expect(!isRoundComplete(data), "round limit off never completes by count");
    expect(data.round.picked.empty(), "round picks are not tracked while limit is off");
    expect(eligiblePersonIds(data).size() == 24,
           "all people remain eligible while round limit is off");
    expect(remainingPickedSlots(data) > 100, "limit-off remaining slots is unbounded");
}

void testPersistence()
{
    AppData data = makeDefaultData();
    data.settings.maxPicksPerRound = 12;
    data.settings.roundLimitEnabled = true;
    data.settings.theme = 1;
    data.settings.accent = 2;
    data.settings.allowRepeat = true;
    data.settings.randomFactor = 314159;
    data.settings.customFormula = "frac(seed * 0.5 + i)";
    data.settings.wallpaper = 3;
    data.settings.wallpaperOpacity = 73;
    data.settings.panelOpacity = 82;
    data.settings.windowPreset = 3;
    data.settings.windowW = 1600;
    data.settings.windowH = 900;
    data.settings.settingsTab = 4;
    setPersonEnabled(data, 2, false);
    recordRoundPicks(data, {data.roster[0].id, data.roster[1].id});
    HistoryEntry entry;
    entry.time = 1799999999;
    entry.round = data.round.number;
    entry.mode = 1;
    entry.names = {"陈子墨", "林清越"};
    entry.detail = "号码 36 · 84";
    appendHistory(data, entry);

    // The DSH/CI sandbox can deny writes to the real user TEMP directory, so
    // keep the test workspace local and clean it up afterwards.
    const std::filesystem::path directory =
        std::filesystem::current_path() / L"ClassPickerSelftest";
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    const std::filesystem::path path = directory / L"config.json";
    std::string error;
    const bool saved = saveData(path, data, error);
    expect(saved, "saveData writes config: " + error);

    AppData loaded;
    std::string loadError;
    const bool loadedOk = loadData(path, loaded, loadError);
    expect(loadedOk, "loadData reads config: " + loadError);
    if (!saved || !loadedOk) {
        std::filesystem::remove_all(directory, ec);
        return;
    }
    expect(loaded.settings.maxPicksPerRound == 12, "max picks persisted");
    expect(loaded.settings.theme == 1, "theme persisted");
    expect(loaded.settings.accent == 2, "accent persisted");
    expect(loaded.settings.allowRepeat, "repeat setting persisted");
    expect(loaded.settings.randomFactor == 314159, "random factor persisted");
    expect(loaded.settings.wallpaper == 3, "wallpaper persisted");
    expect(loaded.settings.wallpaperOpacity == 73, "wallpaper opacity persisted");
    expect(loaded.settings.panelOpacity == 82, "panel opacity persisted");
    expect(loaded.settings.windowPreset == 3, "window resolution preset persisted");
    expect(loaded.settings.windowW == 1600 && loaded.settings.windowH == 900,
           "fixed window size persisted");
    expect(loaded.settings.settingsTab == 4, "window settings tab persisted");
    expect(loaded.roster.size() == 24, "roster size persisted");
    expect(!loaded.roster[2].enabled, "disabled state persisted");
    expect(enabledRosterCount(loaded) == 23, "enabled count persisted");
    expect(loaded.round.picked.count(data.roster[0].id) == 1,
           "round picked ids persisted");
    expect(loaded.history.size() == 1, "history persisted");
    expect(loaded.history.front().names.size() == 2, "history names persisted");
    expect(loaded.history.front().detail == "号码 36 · 84", "history detail persisted");
    std::filesystem::remove_all(directory, ec);
}

void testFormulaEngine()
{
    for (int i = 0; i < Formula::presetCount() - 1; ++i) {
        Formula formula;
        std::string error;
        const std::string expression = Formula::presetExpression(i);
        const bool compiled = formula.compile(expression, error);
        expect(compiled, "formula preset compiles: " + std::string(Formula::presetName(i)));
        if (!compiled) {
            continue;
        }
        bool allFinite = true;
        for (int n = 0; n < 20; ++n) {
            const double value = formula.evaluate(123456.0, n * 7, 17.0, 1.0);
            allFinite = allFinite && std::isfinite(value);
            const int index = Formula::mapToIndex(value, 17, static_cast<uint64_t>(n));
            allFinite = allFinite && index >= 0 && index < 17;
        }
        expect(allFinite, "formula preset produces valid indexes");
    }

    Formula invalid;
    std::string error;
    expect(!invalid.compile("sin(seed) +", error), "invalid formula is rejected");
    expect(!error.empty(), "invalid formula provides an error");

    Formula custom;
    expect(custom.compile("clamp(frac(seed * 0.3 + i), 0, 1)", error),
           "custom formula with clamp compiles");
    const int mapped = Formula::mapToIndex(custom.evaluate(42, 3, 10, 1), 10, 0);
    expect(mapped >= 0 && mapped < 10, "custom formula maps into range");
}

void testTextDecoding()
{
    std::string decoded;
    const std::string plain = "张三\n李四";
    expect(decodeTextBytes(plain, decoded), "UTF-8 text decoding succeeds");
    expect(decoded == plain, "UTF-8 text is preserved");

    const std::string bom = "\xEF\xBB\xBF" + plain;
    expect(decodeTextBytes(bom, decoded), "UTF-8 BOM text decoding succeeds");
    expect(decoded == plain, "UTF-8 BOM is removed");

    const std::string utf16le = std::string("\xFF\xFE", 2) +
                                std::string("\x20\x5F\x09\x4E", 4);
    expect(decodeTextBytes(utf16le, decoded), "UTF-16LE text decoding succeeds");
    expect(decoded == "张三", "UTF-16LE Chinese name is converted to UTF-8");

    const auto names = splitNames("张三\n李四，王五;赵六");
    expect(names.size() == 4, "splitNames handles newline and common delimiters");
    expect(names.front() == "张三" && names.back() == "赵六",
           "splitNames preserves order and trims names");
}

} // namespace

int main()
{
    std::cout << std::unitbuf;
    testThresholds();
    testDisabledMembers();
    testRoundLimitOff();
    testPersistence();
    testFormulaEngine();
    testTextDecoding();
    if (failures == 0) {
        std::cout << "\nAll core tests passed.\n";
        return 0;
    }
    std::cout << "\n" << failures << " test(s) failed.\n";
    return 1;
}
