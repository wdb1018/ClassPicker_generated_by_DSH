#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace cp {

class Formula {
public:
    Formula();
    Formula(const Formula &other);
    Formula(Formula &&other) noexcept;
    Formula &operator=(const Formula &other);
    Formula &operator=(Formula &&other) noexcept;
    ~Formula();

    bool compile(const std::string &expression, std::string &error);
    double evaluate(double seed, double index, double poolSize, double factor = 1.0) const;
    bool valid() const;
    const std::string &expression() const;

    static const char *presetName(int index);
    static std::string presetExpression(int index);
    static int presetCount();
    static int mapToIndex(double value, int poolSize, std::uint64_t fallback);

private:
    struct Impl;
    Impl *impl_ = nullptr;
};

} // namespace cp
