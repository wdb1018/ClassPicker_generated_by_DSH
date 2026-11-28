#include "formula.h"

#include "model.h"
#include "util.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <memory>
#include <numbers>
#include <string_view>

namespace cp {

namespace {

struct Node {
    enum class Kind { Number, Variable, Unary, Binary, Function };
    Kind kind = Kind::Number;
    double number = 0.0;
    char op = 0;
    std::string name;
    std::vector<std::unique_ptr<Node>> children;
};

std::unique_ptr<Node> cloneNode(const Node *node)
{
    if (!node) {
        return nullptr;
    }
    auto copy = std::make_unique<Node>();
    copy->kind = node->kind;
    copy->number = node->number;
    copy->op = node->op;
    copy->name = node->name;
    for (const auto &child : node->children) {
        copy->children.push_back(cloneNode(child.get()));
    }
    return copy;
}

double safeDivide(double a, double b)
{
    if (b == 0.0) {
        return 0.0;
    }
    return a / b;
}

double safeModulo(double a, double b)
{
    if (b == 0.0) {
        return 0.0;
    }
    return std::fmod(a, b);
}

double evaluateNode(const Node *node, double seed, double index, double poolSize,
                    double factor)
{
    if (!node) {
        return 0.0;
    }
    switch (node->kind) {
    case Node::Kind::Number:
        return node->number;
    case Node::Kind::Variable:
        if (node->name == "seed" || node->name == "x") {
            return seed;
        }
        if (node->name == "i" || node->name == "index") {
            return index;
        }
        if (node->name == "n" || node->name == "count") {
            return poolSize;
        }
        if (node->name == "factor") {
            return factor;
        }
        if (node->name == "pi") {
            return std::numbers::pi;
        }
        if (node->name == "e") {
            return std::numbers::e;
        }
        if (node->name == "tau") {
            return std::numbers::pi * 2.0;
        }
        return 0.0;
    case Node::Kind::Unary: {
        const double value = evaluateNode(node->children[0].get(), seed, index, poolSize, factor);
        return node->op == '-' ? -value : value;
    }
    case Node::Kind::Binary: {
        const double a = evaluateNode(node->children[0].get(), seed, index, poolSize, factor);
        const double b = evaluateNode(node->children[1].get(), seed, index, poolSize, factor);
        switch (node->op) {
        case '+':
            return a + b;
        case '-':
            return a - b;
        case '*':
            return a * b;
        case '/':
            return safeDivide(a, b);
        case '%':
            return safeModulo(a, b);
        case '^':
            return std::pow(a, b);
        default:
            return 0.0;
        }
    }
    case Node::Kind::Function: {
        std::vector<double> args;
        args.reserve(node->children.size());
        for (const auto &child : node->children) {
            args.push_back(evaluateNode(child.get(), seed, index, poolSize, factor));
        }
        const auto arg = [&](std::size_t i) {
            return i < args.size() ? args[i] : 0.0;
        };
        if (node->name == "sin") {
            return std::sin(arg(0));
        }
        if (node->name == "cos") {
            return std::cos(arg(0));
        }
        if (node->name == "tan") {
            return std::tan(arg(0));
        }
        if (node->name == "asin") {
            return std::asin(arg(0));
        }
        if (node->name == "acos") {
            return std::acos(arg(0));
        }
        if (node->name == "atan") {
            return std::atan(arg(0));
        }
        if (node->name == "atan2") {
            return std::atan2(arg(0), arg(1));
        }
        if (node->name == "abs") {
            return std::fabs(arg(0));
        }
        if (node->name == "floor") {
            return std::floor(arg(0));
        }
        if (node->name == "ceil") {
            return std::ceil(arg(0));
        }
        if (node->name == "round") {
            return std::round(arg(0));
        }
        if (node->name == "sqrt") {
            return std::sqrt(arg(0));
        }
        if (node->name == "exp") {
            return std::exp(arg(0));
        }
        if (node->name == "log" || node->name == "ln") {
            return std::log(arg(0));
        }
        if (node->name == "log10") {
            return std::log10(arg(0));
        }
        if (node->name == "sign") {
            const double value = arg(0);
            return (value > 0.0) - (value < 0.0);
        }
        if (node->name == "frac") {
            const double value = arg(0);
            return value - std::floor(value);
        }
        if (node->name == "clamp") {
            return std::clamp(arg(0), arg(1), arg(2));
        }
        if (node->name == "min") {
            double value = arg(0);
            for (std::size_t i = 1; i < args.size(); ++i) {
                value = std::min(value, args[i]);
            }
            return value;
        }
        if (node->name == "max") {
            double value = arg(0);
            for (std::size_t i = 1; i < args.size(); ++i) {
                value = std::max(value, args[i]);
            }
            return value;
        }
        if (node->name == "pow") {
            return std::pow(arg(0), arg(1));
        }
        return 0.0;
    }
    }
    return 0.0;
}

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    std::unique_ptr<Node> parse(std::string &error)
    {
        skipWhitespace();
        auto root = parseExpression();
        skipWhitespace();
        if (!error_.empty()) {
            error = error_;
            return nullptr;
        }
        if (pos_ != text_.size()) {
            setError("公式中存在无法识别的内容");
            error = error_;
            return nullptr;
        }
        if (!root) {
            error = "公式为空";
            return nullptr;
        }
        return root;
    }

private:
    void setError(const std::string &message)
    {
        if (!error_.empty()) {
            return;
        }
        error_ = message + "（位置 " + std::to_string(pos_ + 1) + "）";
    }

    void skipWhitespace()
    {
        while (pos_ < text_.size() && (text_[pos_] == ' ' || text_[pos_] == '\t' ||
                                       text_[pos_] == '\r' || text_[pos_] == '\n')) {
            ++pos_;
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

    std::unique_ptr<Node> parseExpression()
    {
        auto left = parseTerm();
        while (left) {
            skipWhitespace();
            if (pos_ >= text_.size() || (text_[pos_] != '+' && text_[pos_] != '-')) {
                break;
            }
            const char op = text_[pos_++];
            auto right = parseTerm();
            if (!right) {
                return nullptr;
            }
            auto node = std::make_unique<Node>();
            node->kind = Node::Kind::Binary;
            node->op = op;
            node->children.push_back(std::move(left));
            node->children.push_back(std::move(right));
            left = std::move(node);
        }
        return left;
    }

    std::unique_ptr<Node> parseTerm()
    {
        auto left = parseUnary();
        while (left) {
            skipWhitespace();
            if (pos_ >= text_.size() ||
                (text_[pos_] != '*' && text_[pos_] != '/' && text_[pos_] != '%')) {
                break;
            }
            const char op = text_[pos_++];
            auto right = parseUnary();
            if (!right) {
                return nullptr;
            }
            auto node = std::make_unique<Node>();
            node->kind = Node::Kind::Binary;
            node->op = op;
            node->children.push_back(std::move(left));
            node->children.push_back(std::move(right));
            left = std::move(node);
        }
        return left;
    }

    std::unique_ptr<Node> parseUnary()
    {
        skipWhitespace();
        if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) {
            const char op = text_[pos_++];
            auto child = parseUnary();
            if (!child) {
                return nullptr;
            }
            auto node = std::make_unique<Node>();
            node->kind = Node::Kind::Unary;
            node->op = op;
            node->children.push_back(std::move(child));
            return node;
        }
        return parsePower();
    }

    std::unique_ptr<Node> parsePower()
    {
        auto left = parsePrimary();
        skipWhitespace();
        if (left && pos_ < text_.size() && text_[pos_] == '^') {
            ++pos_;
            auto right = parseUnary();
            if (!right) {
                return nullptr;
            }
            auto node = std::make_unique<Node>();
            node->kind = Node::Kind::Binary;
            node->op = '^';
            node->children.push_back(std::move(left));
            node->children.push_back(std::move(right));
            return node;
        }
        return left;
    }

    std::unique_ptr<Node> parsePrimary()
    {
        skipWhitespace();
        if (pos_ >= text_.size()) {
            setError("公式意外结束");
            return nullptr;
        }
        if (consume('(')) {
            auto node = parseExpression();
            skipWhitespace();
            if (!consume(')')) {
                setError("缺少右括号");
                return nullptr;
            }
            return node;
        }
        if (text_[pos_] >= '0' && text_[pos_] <= '9' ||
            (text_[pos_] == '.' && pos_ + 1 < text_.size())) {
            return parseNumber();
        }
        if (std::isalpha(static_cast<unsigned char>(text_[pos_])) || text_[pos_] == '_') {
            return parseIdentifier();
        }
        setError("此处需要一个数字、变量或括号");
        return nullptr;
    }

    std::unique_ptr<Node> parseNumber()
    {
        const std::size_t start = pos_;
        bool sawDot = false;
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c >= '0' && c <= '9') {
                ++pos_;
            } else if (c == '.' && !sawDot) {
                sawDot = true;
                ++pos_;
            } else if (c == 'e' || c == 'E') {
                ++pos_;
                if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) {
                    ++pos_;
                }
            } else {
                break;
            }
        }
        try {
            const std::string token(text_.substr(start, pos_ - start));
            const double value = std::stod(token);
            auto node = std::make_unique<Node>();
            node->kind = Node::Kind::Number;
            node->number = value;
            return node;
        } catch (...) {
            setError("无效的数字");
            return nullptr;
        }
    }

    std::unique_ptr<Node> parseIdentifier()
    {
        const std::size_t start = pos_;
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') {
                ++pos_;
            } else {
                break;
            }
        }
        std::string name = toLowerAscii(text_.substr(start, pos_ - start));
        skipWhitespace();
        if (consume('(')) {
            static const char *knownFunctions[] = {
                "sin",   "cos",  "tan",   "asin", "acos", "atan", "atan2", "abs",
                "floor", "ceil", "round", "sqrt", "exp",  "log",  "ln",    "log10",
                "sign",  "frac", "clamp", "min",  "max",  "pow",
            };
            bool known = false;
            for (const char *fn : knownFunctions) {
                if (name == fn) {
                    known = true;
                    break;
                }
            }
            if (!known) {
                setError("未知函数 " + name);
                return nullptr;
            }
            std::vector<std::unique_ptr<Node>> args;
            skipWhitespace();
            if (!consume(')')) {
                while (true) {
                    auto arg = parseExpression();
                    if (!arg) {
                        return nullptr;
                    }
                    args.push_back(std::move(arg));
                    skipWhitespace();
                    if (consume(')')) {
                        break;
                    }
                    if (!consume(',')) {
                        setError("函数参数之间缺少逗号");
                        return nullptr;
                    }
                }
            }
            std::size_t minArgs = 1;
            std::size_t maxArgs = 1;
            if (name == "atan2" || name == "pow") {
                minArgs = maxArgs = 2;
            } else if (name == "clamp") {
                minArgs = maxArgs = 3;
            } else if (name == "min" || name == "max") {
                minArgs = 1;
                maxArgs = 32;
            }
            if (args.size() < minArgs || args.size() > maxArgs) {
                setError("函数 " + name + " 的参数数量不正确");
                return nullptr;
            }
            auto node = std::make_unique<Node>();
            node->kind = Node::Kind::Function;
            node->name = name;
            node->children = std::move(args);
            return node;
        }

        static const char *variables[] = {"seed", "i", "index", "n", "count", "factor",
                                          "x",    "pi", "e",     "tau"};
        bool known = false;
        for (const char *var : variables) {
            if (name == var) {
                known = true;
                break;
            }
        }
        if (!known) {
            setError("未知变量 " + name);
            return nullptr;
        }
        auto node = std::make_unique<Node>();
        node->kind = Node::Kind::Variable;
        node->name = name;
        return node;
    }

    std::string_view text_;
    std::size_t pos_ = 0;
    std::string error_;
};

std::uint64_t splitMix64(std::uint64_t value)
{
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

} // namespace

struct Formula::Impl {
    std::unique_ptr<Node> root;
    std::string expression;
};

Formula::Formula() : impl_(new Impl()) {}
Formula::Formula(const Formula &other) : impl_(new Impl())
{
    if (other.impl_) {
        impl_->expression = other.impl_->expression;
        impl_->root = cloneNode(other.impl_->root.get());
    }
}
Formula::Formula(Formula &&other) noexcept : impl_(other.impl_) { other.impl_ = nullptr; }
Formula &Formula::operator=(const Formula &other)
{
    if (this != &other) {
        Impl *next = new Impl();
        if (other.impl_) {
            next->expression = other.impl_->expression;
            next->root = cloneNode(other.impl_->root.get());
        }
        delete impl_;
        impl_ = next;
    }
    return *this;
}
Formula &Formula::operator=(Formula &&other) noexcept
{
    if (this != &other) {
        delete impl_;
        impl_ = other.impl_;
        other.impl_ = nullptr;
    }
    return *this;
}
Formula::~Formula() { delete impl_; }

bool Formula::compile(const std::string &expression, std::string &error)
{
    if (!impl_) {
        impl_ = new Impl();
    }
    if (trim(expression).empty()) {
        error = "公式不能为空";
        impl_->root.reset();
        impl_->expression = expression;
        return false;
    }
    if (expression.size() > 512) {
        error = "公式太长";
        impl_->root.reset();
        impl_->expression = expression;
        return false;
    }
    Parser parser(expression);
    std::string parseError;
    auto root = parser.parse(parseError);
    if (!root) {
        error = parseError.empty() ? "公式解析失败" : parseError;
        impl_->root.reset();
        impl_->expression = expression;
        return false;
    }
    impl_->root = std::move(root);
    impl_->expression = expression;
    return true;
}

double Formula::evaluate(double seed, double index, double poolSize, double factor) const
{
    if (!impl_ || !impl_->root) {
        return 0.0;
    }
    return evaluateNode(impl_->root.get(), seed, index, poolSize, factor);
}

bool Formula::valid() const
{
    return impl_ != nullptr && impl_->root != nullptr;
}

const std::string &Formula::expression() const
{
    static const std::string empty;
    return impl_ ? impl_->expression : empty;
}

const char *Formula::presetName(int index)
{
    switch (index) {
    case 0:
        return "正弦散列";
    case 1:
        return "线性同余";
    case 2:
        return "黄金分割";
    case 3:
        return "自定义";
    default:
        return "正弦散列";
    }
}

std::string Formula::presetExpression(int index)
{
    switch (index) {
    case 1:
        return "((1103515245 * seed + 12345 + 7919 * i) % 2147483647) / 2147483647";
    case 2:
        return "frac(seed * 0.61803398875 + i * 0.38196601125)";
    case 0:
    case 3:
    default:
        return defaultFormulaExpression();
    }
}

int Formula::presetCount()
{
    return 4;
}

int Formula::mapToIndex(double value, int poolSize, std::uint64_t fallback)
{
    if (poolSize <= 1) {
        return 0;
    }
    if (!std::isfinite(value)) {
        return static_cast<int>(fallback % static_cast<std::uint64_t>(poolSize));
    }
    const double magnitude = std::fabs(value);
    double fraction = magnitude - std::floor(magnitude);
    if (!std::isfinite(fraction) || fraction < 1.0e-9) {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof(double));
        bits ^= fallback;
        const std::uint64_t mixed = splitMix64(bits);
        return static_cast<int>(mixed % static_cast<std::uint64_t>(poolSize));
    }
    fraction = std::clamp(fraction, 0.0, 0.999999999999);
    return static_cast<int>(fraction * static_cast<double>(poolSize)) % poolSize;
}

} // namespace cp
