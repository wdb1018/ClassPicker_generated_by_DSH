#include "json.h"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <sstream>

namespace cp::json {

Value::Value() = default;
Value::Value(std::nullptr_t) : type_(Type::Null) {}
Value::Value(bool value) : type_(Type::Bool), bool_(value) {}
Value::Value(int value) : type_(Type::Number), number_(static_cast<double>(value)) {}
Value::Value(std::int64_t value) : type_(Type::Number), number_(static_cast<double>(value)) {}
Value::Value(double value) : type_(Type::Number), number_(value) {}
Value::Value(const char *value) : type_(Type::String), string_(value ? value : "") {}
Value::Value(std::string value) : type_(Type::String), string_(std::move(value)) {}

Value Value::array()
{
    Value value;
    value.type_ = Type::Array;
    return value;
}

Value Value::object()
{
    Value value;
    value.type_ = Type::Object;
    return value;
}

bool Value::asBool(bool fallback) const
{
    if (type_ == Type::Bool) {
        return bool_;
    }
    if (type_ == Type::Number) {
        return number_ != 0.0;
    }
    return fallback;
}

double Value::asNumber(double fallback) const
{
    return type_ == Type::Number ? number_ : fallback;
}

std::int64_t Value::asInt(std::int64_t fallback) const
{
    if (type_ != Type::Number) {
        return fallback;
    }
    if (number_ >= static_cast<double>(std::numeric_limits<std::int64_t>::max())) {
        return std::numeric_limits<std::int64_t>::max();
    }
    if (number_ <= static_cast<double>(std::numeric_limits<std::int64_t>::min())) {
        return std::numeric_limits<std::int64_t>::min();
    }
    return static_cast<std::int64_t>(std::llround(number_));
}

const std::string &Value::asString() const
{
    static const std::string empty;
    return type_ == Type::String ? string_ : empty;
}

std::string Value::asString(const std::string &fallback) const
{
    return type_ == Type::String ? string_ : fallback;
}

bool Value::contains(const std::string &key) const
{
    return type_ == Type::Object && object_.find(key) != object_.end();
}

Value &Value::operator[](const std::string &key)
{
    if (type_ != Type::Object) {
        type_ = Type::Object;
        array_.clear();
        object_.clear();
    }
    return object_[key];
}

const Value &Value::operator[](const std::string &key) const
{
    static const Value nullValue;
    if (type_ != Type::Object) {
        return nullValue;
    }
    auto it = object_.find(key);
    return it == object_.end() ? nullValue : it->second;
}

Value &Value::operator[](std::size_t index)
{
    if (type_ != Type::Array) {
        type_ = Type::Array;
        object_.clear();
        array_.clear();
    }
    if (index >= array_.size()) {
        array_.resize(index + 1);
    }
    return array_[index];
}

const Value &Value::operator[](std::size_t index) const
{
    static const Value nullValue;
    return index < array_.size() ? array_[index] : nullValue;
}

void Value::pushBack(Value value)
{
    if (type_ != Type::Array) {
        type_ = Type::Array;
        object_.clear();
    }
    array_.push_back(std::move(value));
}

std::size_t Value::size() const
{
    if (type_ == Type::Array) {
        return array_.size();
    }
    if (type_ == Type::Object) {
        return object_.size();
    }
    return 0;
}

std::string escape(std::string_view text)
{
    std::string out;
    out.reserve(text.size() + 8);
    for (unsigned char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04X", c);
                out += buffer;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

void Value::dumpTo(std::string &out, int indent, int depth) const
{
    const auto newlineIndent = [&](int currentDepth) {
        if (indent <= 0) {
            return;
        }
        out.push_back('\n');
        out.append(static_cast<std::size_t>(indent * currentDepth), ' ');
    };

    switch (type_) {
    case Type::Null:
        out += "null";
        break;
    case Type::Bool:
        out += bool_ ? "true" : "false";
        break;
    case Type::Number: {
        if (!std::isfinite(number_)) {
            out += "0";
        } else if (std::floor(number_) == number_ &&
                   std::abs(number_) < 9.0e15) {
            char buffer[48];
            std::snprintf(buffer, sizeof(buffer), "%lld",
                          static_cast<long long>(number_));
            out += buffer;
        } else {
            char buffer[48];
            std::snprintf(buffer, sizeof(buffer), "%.17g", number_);
            out += buffer;
        }
        break;
    }
    case Type::String:
        out.push_back('"');
        out += escape(string_);
        out.push_back('"');
        break;
    case Type::Array:
        out.push_back('[');
        if (!array_.empty()) {
            for (std::size_t i = 0; i < array_.size(); ++i) {
                if (i != 0) {
                    out.push_back(',');
                }
                newlineIndent(depth + 1);
                array_[i].dumpTo(out, indent, depth + 1);
            }
            newlineIndent(depth);
        }
        out.push_back(']');
        break;
    case Type::Object:
        out.push_back('{');
        if (!object_.empty()) {
            bool first = true;
            for (const auto &[key, value] : object_) {
                if (!first) {
                    out.push_back(',');
                }
                first = false;
                newlineIndent(depth + 1);
                out.push_back('"');
                out += escape(key);
                out += "\":";
                if (indent > 0) {
                    out.push_back(' ');
                }
                value.dumpTo(out, indent, depth + 1);
            }
            newlineIndent(depth);
        }
        out.push_back('}');
        break;
    }
}

std::string Value::dump(int indent) const
{
    std::string out;
    out.reserve(512);
    dumpTo(out, indent, 0);
    return out;
}

namespace {

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    Value parse(std::string &error)
    {
        skipWhitespace();
        Value value = parseValue(0);
        skipWhitespace();
        if (!error_.empty()) {
            error = error_;
            return Value();
        }
        if (pos_ != text_.size()) {
            setError("JSON 末尾存在多余内容");
            error = error_;
            return Value();
        }
        return value;
    }

private:
    void setError(const std::string &message)
    {
        if (!error_.empty()) {
            return;
        }
        int line = 1;
        int column = 1;
        for (std::size_t i = 0; i < pos_ && i < text_.size(); ++i) {
            if (text_[i] == '\n') {
                ++line;
                column = 1;
            } else {
                ++column;
            }
        }
        error_ = message + " (" + std::to_string(line) + ":" + std::to_string(column) + ")";
    }

    void skipWhitespace()
    {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool consume(char expected)
    {
        if (pos_ < text_.size() && text_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    Value parseValue(int depth)
    {
        if (depth > 64) {
            setError("JSON 嵌套层级过深");
            return Value();
        }
        if (pos_ >= text_.size()) {
            setError("JSON 意外结束");
            return Value();
        }
        const char c = text_[pos_];
        if (c == '{') {
            return parseObject(depth);
        }
        if (c == '[') {
            return parseArray(depth);
        }
        if (c == '"') {
            std::string value;
            if (!parseString(value)) {
                return Value();
            }
            return Value(std::move(value));
        }
        if (c == 't') {
            if (text_.substr(pos_, 4) == "true") {
                pos_ += 4;
                return Value(true);
            }
            setError("无效的 JSON 字面量");
            return Value();
        }
        if (c == 'f') {
            if (text_.substr(pos_, 5) == "false") {
                pos_ += 5;
                return Value(false);
            }
            setError("无效的 JSON 字面量");
            return Value();
        }
        if (c == 'n') {
            if (text_.substr(pos_, 4) == "null") {
                pos_ += 4;
                return Value();
            }
            setError("无效的 JSON 字面量");
            return Value();
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return parseNumber();
        }
        setError("无法识别的 JSON 值");
        return Value();
    }

    Value parseObject(int depth)
    {
        consume('{');
        Value object = Value::object();
        skipWhitespace();
        if (consume('}')) {
            return object;
        }
        while (true) {
            skipWhitespace();
            if (pos_ >= text_.size() || text_[pos_] != '"') {
                setError("对象的键必须是字符串");
                return Value();
            }
            std::string key;
            if (!parseString(key)) {
                return Value();
            }
            skipWhitespace();
            if (!consume(':')) {
                setError("对象键后缺少冒号");
                return Value();
            }
            skipWhitespace();
            Value child = parseValue(depth + 1);
            if (!error_.empty()) {
                return Value();
            }
            object[key] = std::move(child);
            skipWhitespace();
            if (consume('}')) {
                break;
            }
            if (!consume(',')) {
                setError("对象成员之间缺少逗号");
                return Value();
            }
        }
        return object;
    }

    Value parseArray(int depth)
    {
        consume('[');
        Value array = Value::array();
        skipWhitespace();
        if (consume(']')) {
            return array;
        }
        while (true) {
            skipWhitespace();
            Value child = parseValue(depth + 1);
            if (!error_.empty()) {
                return Value();
            }
            array.pushBack(std::move(child));
            skipWhitespace();
            if (consume(']')) {
                break;
            }
            if (!consume(',')) {
                setError("数组元素之间缺少逗号");
                return Value();
            }
        }
        return array;
    }

    Value parseNumber()
    {
        const std::size_t start = pos_;
        if (text_[pos_] == '-') {
            ++pos_;
        }
        while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
            ++pos_;
        }
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                ++pos_;
            }
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) {
                ++pos_;
            }
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                ++pos_;
            }
        }
        std::string token(text_.substr(start, pos_ - start));
        errno = 0;
        char *end = nullptr;
        const double value = std::strtod(token.c_str(), &end);
        if (end == token.c_str() || errno == ERANGE) {
            setError("无效的数字");
            return Value();
        }
        return Value(value);
    }

    static void appendUtf8(std::string &out, unsigned int codepoint)
    {
        if (codepoint <= 0x7F) {
            out.push_back(static_cast<char>(codepoint));
        } else if (codepoint <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
            out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        } else if (codepoint <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
            out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (codepoint >> 18)));
            out.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        }
    }

    bool parseHex4(unsigned int &value)
    {
        if (pos_ + 4 > text_.size()) {
            setError("Unicode 转义不完整");
            return false;
        }
        value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[pos_++];
            value <<= 4;
            if (c >= '0' && c <= '9') {
                value |= static_cast<unsigned int>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                value |= static_cast<unsigned int>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                value |= static_cast<unsigned int>(c - 'A' + 10);
            } else {
                setError("无效的 Unicode 转义");
                return false;
            }
        }
        return true;
    }

    bool parseString(std::string &out)
    {
        if (!consume('"')) {
            setError("字符串缺少引号");
            return false;
        }
        out.clear();
        while (pos_ < text_.size()) {
            const unsigned char c = static_cast<unsigned char>(text_[pos_++]);
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (pos_ >= text_.size()) {
                    setError("字符串转义不完整");
                    return false;
                }
                const char esc = text_[pos_++];
                switch (esc) {
                case '"':
                    out.push_back('"');
                    break;
                case '\\':
                    out.push_back('\\');
                    break;
                case '/':
                    out.push_back('/');
                    break;
                case 'b':
                    out.push_back('\b');
                    break;
                case 'f':
                    out.push_back('\f');
                    break;
                case 'n':
                    out.push_back('\n');
                    break;
                case 'r':
                    out.push_back('\r');
                    break;
                case 't':
                    out.push_back('\t');
                    break;
                case 'u': {
                    unsigned int codepoint = 0;
                    if (!parseHex4(codepoint)) {
                        return false;
                    }
                    if (codepoint >= 0xD800 && codepoint <= 0xDBFF) {
                        if (pos_ + 1 < text_.size() && text_[pos_] == '\\' &&
                            text_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            unsigned int low = 0;
                            if (!parseHex4(low)) {
                                return false;
                            }
                            if (low >= 0xDC00 && low <= 0xDFFF) {
                                codepoint = 0x10000 + ((codepoint - 0xD800) << 10) +
                                            (low - 0xDC00);
                            } else {
                                setError("无效的 Unicode 代理对");
                                return false;
                            }
                        } else {
                            setError("残缺的 Unicode 代理对");
                            return false;
                        }
                    }
                    appendUtf8(out, codepoint);
                    break;
                }
                default:
                    setError("未知的字符串转义");
                    return false;
                }
            } else if (c < 0x20) {
                setError("字符串中包含未转义的控制字符");
                return false;
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
        setError("字符串没有结束引号");
        return false;
    }

    std::string_view text_;
    std::size_t pos_ = 0;
    std::string error_;
};

} // namespace

Value Value::parse(std::string_view text, std::string &error)
{
    Parser parser(text);
    return parser.parse(error);
}

} // namespace cp::json
