#pragma once

// A small strict JSON reader for Core (#139): what an editor or a project gives as text, Live Game
// descriptors. RFC 8259 values, UTF-8 input, \u escapes (surrogate pairs joined), no comments or trailing commas.
// Limits: depth 64, 64 MiB input. Numbers are doubles; integer() refuses fractions and values past 2^53.
// Not an exported API: adapters read the structs built from it, not JSON. The scopes of a package are blocks (LbPackageBlock.h).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::json {

enum class Kind : std::uint8_t { Null, Bool, Number, String, Array, Object };

class Value final {
public:
    Value() = default;

    auto kind() const noexcept -> Kind { return kind_; }
    auto isNull() const noexcept -> bool { return kind_ == Kind::Null; }
    auto isObject() const noexcept -> bool { return kind_ == Kind::Object; }
    auto isArray() const noexcept -> bool { return kind_ == Kind::Array; }
    auto isString() const noexcept -> bool { return kind_ == Kind::String; }
    auto isNumber() const noexcept -> bool { return kind_ == Kind::Number; }
    auto isBool() const noexcept -> bool { return kind_ == Kind::Bool; }

    // Typed reads with a fallback for a missing value or another kind.
    auto boolean(bool fallback = false) const noexcept -> bool { return kind_ == Kind::Bool ? bool_ : fallback; }
    auto number(double fallback = 0) const noexcept -> double { return kind_ == Kind::Number ? number_ : fallback; }
    auto string(std::string_view fallback = {}) const noexcept -> std::string_view
    {
        return kind_ == Kind::String ? std::string_view(string_) : fallback;
    }
    // Whole numbers only (|x| <= 2^53); fallback otherwise.
    LIBERA_RUNTIME_CORE_API auto integer(std::int64_t fallback = 0) const noexcept -> std::int64_t;

    // Arrays: size() and at(); objects: size(), member names and values in document order, and find().
    auto size() const noexcept -> std::size_t { return kind_ == Kind::Object ? members_.size() : items_.size(); }
    LIBERA_RUNTIME_CORE_API auto at(std::size_t index) const noexcept -> const Value&;
    auto items() const noexcept -> const std::vector<Value>& { return items_; }
    auto members() const noexcept -> const std::vector<std::pair<std::string, Value>>& { return members_; }
    // The first member called name; a shared Null value when absent or not an object.
    LIBERA_RUNTIME_CORE_API auto operator[](std::string_view name) const noexcept -> const Value&;
    auto has(std::string_view name) const noexcept -> bool { return !(*this)[name].isNull(); }

private:
    friend class Parser;
    Kind kind_ = Kind::Null;
    bool bool_ = false;
    double number_ = 0;
    std::string string_;
    std::vector<Value> items_;
    std::vector<std::pair<std::string, Value>> members_;
};

struct ParseError final {
    std::size_t offset = 0;
    const char* message = nullptr; // static string; nullptr on success
};

// Parses one JSON document (surrounding whitespace allowed). On failure out is left Null and error says where.
LIBERA_RUNTIME_CORE_API auto parse(std::string_view text, Value& out, ParseError* error = nullptr) -> bool;

} // namespace liberafx::json
