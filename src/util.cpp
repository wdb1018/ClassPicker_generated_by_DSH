#include "util.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace cp {

namespace {

bool asciiSpace(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

bool isDelimiterAt(std::string_view text, size_t pos)
{
    const unsigned char c = static_cast<unsigned char>(text[pos]);
    if (c == ',' || c == ';' || c == '\n' || c == '\r' || c == '\t') {
        return true;
    }
    if (pos + 2 < text.size()) {
        const unsigned char c1 = static_cast<unsigned char>(text[pos + 1]);
        const unsigned char c2 = static_cast<unsigned char>(text[pos + 2]);
        // U+FF0C fullwidth comma, U+FF1B fullwidth semicolon, U+3000 ideographic space.
        if (c == 0xEF && c1 == 0xBC && (c2 == 0x8C || c2 == 0x9B)) {
            return true;
        }
        if (c == 0xE3 && c1 == 0x80 && c2 == 0x80) {
            return true;
        }
    }
    return false;
}

size_t delimiterLengthAt(std::string_view text, size_t pos)
{
    if (pos + 2 < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[pos]);
        const unsigned char c1 = static_cast<unsigned char>(text[pos + 1]);
        const unsigned char c2 = static_cast<unsigned char>(text[pos + 2]);
        if ((c == 0xEF && c1 == 0xBC && (c2 == 0x8C || c2 == 0x9B)) ||
            (c == 0xE3 && c1 == 0x80 && c2 == 0x80)) {
            return 3;
        }
    }
    return 1;
}

std::string trimAsciiAndUnicode(std::string_view text)
{
    size_t begin = 0;
    while (begin < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[begin]);
        if (asciiSpace(c)) {
            ++begin;
            continue;
        }
        if (begin + 2 < text.size() && c == 0xE3 &&
            static_cast<unsigned char>(text[begin + 1]) == 0x80 &&
            static_cast<unsigned char>(text[begin + 2]) == 0x80) {
            begin += 3;
            continue;
        }
        break;
    }
    size_t end = text.size();
    while (end > begin) {
        const unsigned char c = static_cast<unsigned char>(text[end - 1]);
        if (asciiSpace(c)) {
            --end;
            continue;
        }
        if (end >= begin + 3 && static_cast<unsigned char>(text[end - 3]) == 0xE3 &&
            static_cast<unsigned char>(text[end - 2]) == 0x80 &&
            static_cast<unsigned char>(text[end - 1]) == 0x80) {
            end -= 3;
            continue;
        }
        break;
    }
    return std::string(text.substr(begin, end - begin));
}

std::tm localTm(std::int64_t unixSeconds)
{
    std::time_t t = static_cast<std::time_t>(unixSeconds);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    return tm;
}

} // namespace

std::string trim(std::string_view text)
{
    return trimAsciiAndUnicode(text);
}

std::string trimName(std::string_view text)
{
    std::string result = trim(text);
    // Remove invisible BOM and zero-width characters that often survive copy/paste.
    if (result.rfind("\xEF\xBB\xBF", 0) == 0) {
        result.erase(0, 3);
    }
    return result;
}

std::string toLowerAscii(std::string_view text)
{
    std::string out(text);
    for (char &c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

bool startsWith(std::string_view text, std::string_view prefix)
{
    return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

bool endsWith(std::string_view text, std::string_view suffix)
{
    return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
}

std::string replaceAll(std::string text, std::string_view from, std::string_view to)
{
    if (from.empty()) {
        return text;
    }
    size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
    return text;
}

int utf8Length(std::string_view text)
{
    int count = 0;
    for (size_t i = 0; i < text.size();) {
        ++count;
        i = utf8Next(text, i);
    }
    return count;
}

size_t utf8Next(std::string_view text, size_t bytePos)
{
    if (bytePos >= text.size()) {
        return text.size();
    }
    ++bytePos;
    while (bytePos < text.size() &&
           (static_cast<unsigned char>(text[bytePos]) & 0xC0) == 0x80) {
        ++bytePos;
    }
    return bytePos;
}

size_t utf8Prev(std::string_view text, size_t bytePos)
{
    if (bytePos == 0) {
        return 0;
    }
    if (bytePos > text.size()) {
        bytePos = text.size();
    }
    --bytePos;
    while (bytePos > 0 && (static_cast<unsigned char>(text[bytePos]) & 0xC0) == 0x80) {
        --bytePos;
    }
    return bytePos;
}

std::string utf8Truncate(std::string_view text, int maxCodepoints)
{
    if (maxCodepoints <= 0) {
        return {};
    }
    size_t pos = 0;
    int count = 0;
    while (pos < text.size() && count < maxCodepoints) {
        pos = utf8Next(text, pos);
        ++count;
    }
    return std::string(text.substr(0, pos));
}

std::string utf8EllipsisSimple(std::string_view text, int maxCodepoints)
{
    if (utf8Length(text) <= maxCodepoints) {
        return std::string(text);
    }
    if (maxCodepoints <= 1) {
        return "…";
    }
    return utf8Truncate(text, maxCodepoints - 1) + "…";
}

std::vector<std::string> splitNames(std::string_view text)
{
    std::vector<std::string> names;
    size_t start = 0;
    size_t i = 0;
    while (i <= text.size()) {
        const bool atEnd = i == text.size();
        const bool delimiter = !atEnd && isDelimiterAt(text, i);
        if (atEnd || delimiter) {
            std::string token = trimName(text.substr(start, i - start));
            if (!token.empty()) {
                names.push_back(std::move(token));
            }
            if (atEnd) {
                break;
            }
            i += delimiterLengthAt(text, i);
            start = i;
            continue;
        }
        if (static_cast<unsigned char>(text[i]) == 0xE3 && i + 2 < text.size() &&
            static_cast<unsigned char>(text[i + 1]) == 0x80 &&
            static_cast<unsigned char>(text[i + 2]) == 0x80) {
            i += 3;
        } else {
            ++i;
        }
    }
    return names;
}

bool readTextFile(const std::filesystem::path &path, std::string &out, std::string &error)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "无法打开文件（文件不存在、正被占用或没有读取权限）";
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    if (in.bad()) {
        error = "读取文件失败（文件可能已损坏或设备不可用）";
        return false;
    }
    out = ss.str();
    return true;
}

bool writeTextFile(const std::filesystem::path &path, std::string_view text, std::string &error)
{
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "无法写入文件（目标目录没有写入权限，或文件正被其他程序占用）";
        return false;
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!out) {
        error = "写入文件失败（磁盘可能已满，或目标文件被占用）";
        return false;
    }
    return true;
}

bool ensureDirectory(const std::filesystem::path &path, std::string &error)
{
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    if (ec) {
        error = ec.message();
        return false;
    }
    return true;
}

bool directoryWritable(const std::filesystem::path &path, std::string &error)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(path, ec) || ec) {
        error = ec ? ec.message() : "不是有效目录";
        return false;
    }

    const auto stamp = std::chrono::duration_cast<std::chrono::microseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    const std::filesystem::path probe =
        path / (".cp_write_probe_" + std::to_string(stamp) + ".tmp");
    {
        std::ofstream out(probe, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "目录没有写入权限";
            return false;
        }
        out.put('0');
        out.flush();
        if (!out) {
            out.close();
            std::filesystem::remove(probe, ec);
            error = "目录写入测试失败";
            return false;
        }
    }
    std::filesystem::remove(probe, ec);
    if (ec) {
        // A failed cleanup is not a permission failure for normal use; the
        // file can be left behind without affecting config saves.
        ec.clear();
    }
    return true;
}

namespace {

bool validUtf8(std::string_view bytes)
{
    size_t i = 0;
    while (i < bytes.size()) {
        const unsigned char c = static_cast<unsigned char>(bytes[i]);
        if (c < 0x80) {
            ++i;
            continue;
        }
        int continuation = 0;
        unsigned int codepoint = 0;
        if ((c & 0xE0) == 0xC0) {
            continuation = 1;
            codepoint = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            continuation = 2;
            codepoint = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            continuation = 3;
            codepoint = c & 0x07;
        } else {
            return false;
        }
        if (i + static_cast<size_t>(continuation) >= bytes.size()) {
            return false;
        }
        for (int j = 1; j <= continuation; ++j) {
            const unsigned char cc =
                static_cast<unsigned char>(bytes[i + static_cast<size_t>(j)]);
            if ((cc & 0xC0) != 0x80) {
                return false;
            }
            codepoint = (codepoint << 6) | (cc & 0x3F);
        }
        if ((continuation == 1 && codepoint < 0x80) ||
            (continuation == 2 && codepoint < 0x800) ||
            (continuation == 3 && codepoint < 0x10000) ||
            codepoint > 0x10FFFF ||
            (codepoint >= 0xD800 && codepoint <= 0xDFFF)) {
            return false;
        }
        i += static_cast<size_t>(continuation + 1);
    }
    return true;
}

} // namespace

bool decodeTextBytes(std::string_view bytes, std::string &out)
{
    out.clear();
    if (bytes.empty()) {
        return true;
    }
#ifdef _WIN32
    if (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFF &&
        static_cast<unsigned char>(bytes[1]) == 0xFE) {
        std::wstring wide;
        wide.reserve((bytes.size() - 2) / 2);
        for (size_t i = 2; i + 1 < bytes.size(); i += 2) {
            wide.push_back(static_cast<wchar_t>(
                static_cast<unsigned char>(bytes[i]) |
                (static_cast<unsigned char>(bytes[i + 1]) << 8)));
        }
        out = wideToUtf8(wide);
        return true;
    }
    if (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFE &&
        static_cast<unsigned char>(bytes[1]) == 0xFF) {
        std::wstring wide;
        wide.reserve((bytes.size() - 2) / 2);
        for (size_t i = 2; i + 1 < bytes.size(); i += 2) {
            wide.push_back(static_cast<wchar_t>(
                (static_cast<unsigned char>(bytes[i]) << 8) |
                static_cast<unsigned char>(bytes[i + 1])));
        }
        out = wideToUtf8(wide);
        return true;
    }
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB &&
        static_cast<unsigned char>(bytes[2]) == 0xBF) {
        out.assign(bytes.data() + 3, bytes.size() - 3);
        return true;
    }
    if (validUtf8(bytes)) {
        out.assign(bytes.data(), bytes.size());
        return true;
    }
    const int length = MultiByteToWideChar(CP_ACP, 0, bytes.data(),
                                           static_cast<int>(bytes.size()), nullptr, 0);
    if (length <= 0) {
        return false;
    }
    std::wstring wide(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_ACP, 0, bytes.data(), static_cast<int>(bytes.size()),
                        wide.data(), length);
    out = wideToUtf8(wide);
    return !out.empty();
#else
    out.assign(bytes.data(), bytes.size());
    return true;
#endif
}

std::filesystem::path pathFromUtf8(std::string_view text)
{
#ifdef _WIN32
    return std::filesystem::path(utf8ToWide(text));
#else
    return std::filesystem::path(std::string(text));
#endif
}

std::string pathToUtf8(const std::filesystem::path &path)
{
#ifdef _WIN32
    return wideToUtf8(path.wstring());
#else
    return path.string();
#endif
}

std::wstring utf8ToWide(std::string_view text)
{
#ifdef _WIN32
    if (text.empty()) {
        return {};
    }
    int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                  static_cast<int>(text.size()), nullptr, 0);
    if (len <= 0) {
        len = MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()),
                                  nullptr, 0);
        if (len <= 0) {
            return {};
        }
        std::wstring result(static_cast<size_t>(len), L'\0');
        MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()),
                            result.data(), len);
        return result;
    }
    std::wstring result(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                        static_cast<int>(text.size()), result.data(), len);
    return result;
#else
    return std::wstring(text.begin(), text.end());
#endif
}

std::string wideToUtf8(std::wstring_view text)
{
#ifdef _WIN32
    if (text.empty()) {
        return {};
    }
    int len = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                                  static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) {
        return {};
    }
    std::string result(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                        static_cast<int>(text.size()), result.data(), len, nullptr, nullptr);
    return result;
#else
    return std::string(text.begin(), text.end());
#endif
}

bool openFolderInExplorer(const std::string &utf8Path)
{
#ifdef _WIN32
    const std::wstring path = utf8ToWide(utf8Path);
    if (path.empty()) {
        return false;
    }
    HINSTANCE result = ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr,
                                     SW_SHOWNORMAL);
    return reinterpret_cast<std::intptr_t>(result) > 32;
#else
    (void)utf8Path;
    return false;
#endif
}

std::string formatDateCN(std::int64_t unixSeconds)
{
    std::tm tm = localTm(unixSeconds);
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%d年%d月%d日", tm.tm_year + 1900, tm.tm_mon + 1,
                  tm.tm_mday);
    return buffer;
}

std::string formatDateShortCN(std::int64_t unixSeconds)
{
    std::tm tm = localTm(unixSeconds);
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%d月%d日", tm.tm_mon + 1, tm.tm_mday);
    return buffer;
}

std::string formatClock(std::int64_t unixSeconds)
{
    std::tm tm = localTm(unixSeconds);
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%02d:%02d", tm.tm_hour, tm.tm_min);
    return buffer;
}

std::string formatFullDateTime(std::int64_t unixSeconds)
{
    std::tm tm = localTm(unixSeconds);
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d %02d:%02d:%02d",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min,
                  tm.tm_sec);
    return buffer;
}

std::string formatWeekdayCN(std::int64_t unixSeconds)
{
    static const std::array<const char *, 7> weekdays = {"周日", "周一", "周二", "周三",
                                                        "周四", "周五", "周六"};
    std::tm tm = localTm(unixSeconds);
    return weekdays[static_cast<size_t>(tm.tm_wday % 7)];
}

std::int64_t nowSeconds()
{
    return static_cast<std::int64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
}

std::string formatSeedHex(std::uint64_t seed)
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%08llX",
                  static_cast<unsigned long long>(seed & 0xFFFFFFFFULL));
    return buffer;
}

std::string csvEscape(std::string_view text)
{
    const bool needsQuotes = text.find_first_of(",\"\r\n") != std::string_view::npos;
    if (!needsQuotes) {
        return std::string(text);
    }
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (char c : text) {
        if (c == '"') {
            out += "\"\"";
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
    return out;
}

} // namespace cp
