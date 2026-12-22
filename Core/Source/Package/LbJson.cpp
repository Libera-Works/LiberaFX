#include "liberafx/engine/Package/LbJson.h"

#include <cmath>
#include <cstring>
#include <locale>
#include <sstream>

namespace liberafx::json {

namespace json_detail {
constexpr std::size_t maxDepth = 64;
constexpr std::size_t maxBytes = 64u * 1024u * 1024u;
const Value nullValue{};
} // namespace json_detail
using namespace json_detail;

auto Value::integer(std::int64_t fallback) const noexcept -> std::int64_t
{
    if (kind_ != Kind::Number || !(std::fabs(number_) <= 9007199254740992.0) || std::floor(number_) != number_)
        return fallback;
    return static_cast<std::int64_t>(number_);
}

auto Value::at(std::size_t index) const noexcept -> const Value&
{
    if (kind_ == Kind::Array && index < items_.size()) return items_[index];
    if (kind_ == Kind::Object && index < members_.size()) return members_[index].second;
    return nullValue;
}

auto Value::operator[](std::string_view name) const noexcept -> const Value&
{
    if (kind_ != Kind::Object) return nullValue;
    for (const auto& member : members_)
        if (member.first == name) return member.second;
    return nullValue;
}

class Parser final {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    auto document(Value& out) -> bool
    {
        if (text_.size() > maxBytes) return fail("document too large");
        if (!value(out, 0)) return false;
        skip();
        return pos_ == text_.size() || fail("unexpected text after the document");
    }

    ParseError error;

private:
    std::string_view text_;
    std::size_t pos_ = 0;

    auto fail(const char* message) -> bool
    {
        if (!error.message) error = {pos_, message};
        return false;
    }
    void skip() noexcept
    {
        while (pos_ < text_.size() &&
            (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\r' || text_[pos_] == '\n'))
            ++pos_;
    }
    auto literal(const char* word) noexcept -> bool
    {
        const auto length = std::strlen(word);
        if (text_.size() - pos_ < length || text_.compare(pos_, length, word) != 0) return false;
        pos_ += length;
        return true;
    }

    auto value(Value& out, std::size_t depth) -> bool
    {
        if (depth >= maxDepth) return fail("nested too deeply"); // at most 64 levels
        skip();
        if (pos_ >= text_.size()) return fail("unexpected end");
        switch (text_[pos_])
        {
        case '{': return object(out, depth);
        case '[': return array(out, depth);
        case '"': out.kind_ = Kind::String; return string(out.string_);
        case 't': if (literal("true")) { out.kind_ = Kind::Bool; out.bool_ = true; return true; } break;
        case 'f': if (literal("false")) { out.kind_ = Kind::Bool; out.bool_ = false; return true; } break;
        case 'n': if (literal("null")) { out.kind_ = Kind::Null; return true; } break;
        default: if (text_[pos_] == '-' || (text_[pos_] >= '0' && text_[pos_] <= '9')) return number(out); break;
        }
        return fail("unexpected character");
    }

    auto object(Value& out, std::size_t depth) -> bool
    {
        ++pos_;
        out.kind_ = Kind::Object;
        skip();
        if (pos_ < text_.size() && text_[pos_] == '}') { ++pos_; return true; }
        for (;;)
        {
            skip();
            if (pos_ >= text_.size() || text_[pos_] != '"') return fail("expected a member name");
            auto member = std::pair<std::string, Value>{};
            if (!string(member.first)) return false;
            skip();
            if (pos_ >= text_.size() || text_[pos_] != ':') return fail("expected ':'");
            ++pos_;
            if (!value(member.second, depth + 1)) return false;
            // A repeated member name is ambiguous (readers disagree on which one wins), so it is malformed.
            for (const auto& existing : out.members_)
                if (existing.first == member.first) return fail("duplicate member name");
            out.members_.push_back(std::move(member));
            skip();
            if (pos_ < text_.size() && text_[pos_] == ',') { ++pos_; continue; }
            if (pos_ < text_.size() && text_[pos_] == '}') { ++pos_; return true; }
            return fail("expected ',' or '}'");
        }
    }

    auto array(Value& out, std::size_t depth) -> bool
    {
        ++pos_;
        out.kind_ = Kind::Array;
        skip();
        if (pos_ < text_.size() && text_[pos_] == ']') { ++pos_; return true; }
        for (;;)
        {
            out.items_.emplace_back();
            if (!value(out.items_.back(), depth + 1)) return false;
            skip();
            if (pos_ < text_.size() && text_[pos_] == ',') { ++pos_; continue; }
            if (pos_ < text_.size() && text_[pos_] == ']') { ++pos_; return true; }
            return fail("expected ',' or ']'");
        }
    }

    auto hex4(std::uint32_t& out) noexcept -> bool
    {
        if (text_.size() - pos_ < 4) return false;
        out = 0;
        for (auto index = 0; index < 4; ++index)
        {
            const auto ch = text_[pos_++];
            out <<= 4;
            if (ch >= '0' && ch <= '9') out |= static_cast<std::uint32_t>(ch - '0');
            else if (ch >= 'a' && ch <= 'f') out |= static_cast<std::uint32_t>(ch - 'a' + 10);
            else if (ch >= 'A' && ch <= 'F') out |= static_cast<std::uint32_t>(ch - 'A' + 10);
            else return false;
        }
        return true;
    }
    static void utf8(std::string& out, std::uint32_t code)
    {
        if (code < 0x80) out += static_cast<char>(code);
        else if (code < 0x800)
        {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
        else if (code < 0x10000)
        {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
        else
        {
            out += static_cast<char>(0xF0 | (code >> 18));
            out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }

    auto string(std::string& out) -> bool
    {
        ++pos_; // opening quote
        for (;;)
        {
            if (pos_ >= text_.size()) return fail("unterminated string");
            const auto ch = static_cast<unsigned char>(text_[pos_]);
            if (ch == '"') { ++pos_; return true; }
            if (ch < 0x20) return fail("control character in a string");
            if (ch != '\\') { out += static_cast<char>(ch); ++pos_; continue; }
            if (++pos_ >= text_.size()) return fail("unterminated escape");
            switch (text_[pos_++])
            {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u':
            {
                auto code = std::uint32_t{};
                if (!hex4(code)) return fail("bad \\u escape");
                if (code >= 0xD800 && code <= 0xDBFF)
                {
                    auto low = std::uint32_t{};
                    if (!literal("\\u") || !hex4(low) || low < 0xDC00 || low > 0xDFFF)
                        return fail("unpaired surrogate");
                    code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                }
                else if (code >= 0xDC00 && code <= 0xDFFF) return fail("unpaired surrogate");
                utf8(out, code);
                break;
            }
            default: return fail("bad escape");
            }
        }
    }

    auto number(Value& out) -> bool
    {
        const auto start = pos_;
        auto digits = [&]() {
            const auto first = pos_;
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
            return pos_ - first;
        };
        if (text_[pos_] == '-') ++pos_;
        const auto intStart = pos_;
        const auto intDigits = digits();
        if (intDigits == 0 || (intDigits > 1 && text_[intStart] == '0')) return fail("bad number");
        if (pos_ < text_.size() && text_[pos_] == '.')
        {
            ++pos_;
            if (digits() == 0) return fail("bad number");
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E'))
        {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
            if (digits() == 0) return fail("bad number");
        }
        // Classic-locale stream: floating-point std::from_chars is missing on some standard libraries.
        auto stream = std::istringstream(std::string(text_.substr(start, pos_ - start)));
        stream.imbue(std::locale::classic());
        auto value = 0.0;
        stream >> value;
        if (stream.fail() || !std::isfinite(value)) return fail("number out of range");
        out.kind_ = Kind::Number;
        out.number_ = value;
        return true;
    }
};

auto parse(std::string_view text, Value& out, ParseError* error) -> bool
{
    auto parser = Parser(text);
    auto value = Value{};
    auto ok = false;
    try
    {
        ok = parser.document(value);
    }
    catch (...)
    {
        parser.error = {0, "out of memory"};
    }
    if (error) *error = parser.error;
    out = ok ? std::move(value) : Value{};
    return ok;
}

} // namespace liberafx::json
