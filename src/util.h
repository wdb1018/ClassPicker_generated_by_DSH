#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace cp {

std::string trim(std::string_view text);
std::string toLowerAscii(std::string_view text);
bool startsWith(std::string_view text, std::string_view prefix);
bool endsWith(std::string_view text, std::string_view suffix);
std::string replaceAll(std::string text, std::string_view from, std::string_view to);

// UTF-8 helpers. Cursors are always byte offsets on codepoint boundaries.
int utf8Length(std::string_view text);
size_t utf8Next(std::string_view text, size_t bytePos);
size_t utf8Prev(std::string_view text, size_t bytePos);
std::string utf8Truncate(std::string_view text, int maxCodepoints);
std::string utf8EllipsisSimple(std::string_view text, int maxCodepoints);

std::vector<std::string> splitNames(std::string_view text);
std::string trimName(std::string_view text);

bool readTextFile(const std::filesystem::path &path, std::string &out, std::string &error);
bool writeTextFile(const std::filesystem::path &path, std::string_view text, std::string &error);
bool decodeTextBytes(std::string_view bytes, std::string &out);
bool ensureDirectory(const std::filesystem::path &path, std::string &error);
bool directoryWritable(const std::filesystem::path &path, std::string &error);
std::filesystem::path pathFromUtf8(std::string_view text);
std::string pathToUtf8(const std::filesystem::path &path);
std::wstring utf8ToWide(std::string_view text);
std::string wideToUtf8(std::wstring_view text);
bool openFolderInExplorer(const std::string &utf8Path);

std::string formatDateCN(std::int64_t unixSeconds);
std::string formatDateShortCN(std::int64_t unixSeconds);
std::string formatClock(std::int64_t unixSeconds);
std::string formatFullDateTime(std::int64_t unixSeconds);
std::string formatWeekdayCN(std::int64_t unixSeconds);
std::int64_t nowSeconds();
std::string formatSeedHex(std::uint64_t seed);
std::string csvEscape(std::string_view text);

} // namespace cp
