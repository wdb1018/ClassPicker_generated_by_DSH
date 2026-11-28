#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace cp::json {

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    using Array = std::vector<Value>;
    using Object = std::map<std::string, Value>;

    Value();
    Value(std::nullptr_t);
    Value(bool value);
    Value(int value);
    Value(std::int64_t value);
    Value(double value);
    Value(const char *value);
    Value(std::string value);

    static Value array();
    static Value object();

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    bool asBool(bool fallback = false) const;
    double asNumber(double fallback = 0.0) const;
    std::int64_t asInt(std::int64_t fallback = 0) const;
    const std::string &asString() const;
    std::string asString(const std::string &fallback) const;

    bool contains(const std::string &key) const;
    Value &operator[](const std::string &key);
    const Value &operator[](const std::string &key) const;
    Value &operator[](std::size_t index);
    const Value &operator[](std::size_t index) const;

    void pushBack(Value value);
    const Array &items() const { return array_; }
    Array &items() { return array_; }
    const Object &fields() const { return object_; }
    Object &fields() { return object_; }
    std::size_t size() const;

    std::string dump(int indent = 2) const;
    static Value parse(std::string_view text, std::string &error);

private:
    void dumpTo(std::string &out, int indent, int depth) const;

    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0.0;
    std::string string_;
    Array array_;
    Object object_;
};

std::string escape(std::string_view text);

} // namespace cp::json
