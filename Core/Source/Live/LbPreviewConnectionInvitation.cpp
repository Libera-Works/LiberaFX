#include "liberafx/engine/Live/LbPreviewConnectionInvitation.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <unordered_set>
#include <vector>

namespace liberafx::host {

static constexpr std::size_t kMaximumInvitationBytes = 4096;
static constexpr const char* kDefaultInvitationError =
    "Invalid connection invitation. Copy connection information from LIBERA FX Connections, then Connect.";

static auto isHexChar(char value) noexcept -> bool
{
    return (value >= '0' && value <= '9') ||
        (value >= 'a' && value <= 'f') ||
        (value >= 'A' && value <= 'F');
}

static auto isHex64(const std::string& value) noexcept -> bool
{
    if (value.size() != 64)
    {
        return false;
    }
    for (const char ch : value)
    {
        if (!isHexChar(ch))
        {
            return false;
        }
    }
    return true;
}

static auto isIpv4(const std::string& host) noexcept -> bool
{
    std::vector<std::string> groups;
    std::size_t start = 0;
    while (start <= host.size())
    {
        const auto dot = host.find('.', start);
        if (dot == std::string::npos)
        {
            groups.push_back(host.substr(start));
            break;
        }
        groups.push_back(host.substr(start, dot - start));
        start = dot + 1;
    }
    if (groups.size() != 4)
    {
        return false;
    }
    for (const auto& group : groups)
    {
        if (group.empty() || group.size() > 3)
        {
            return false;
        }
        int value = 0;
        for (const char ch : group)
        {
            if (ch < '0' || ch > '9')
            {
                return false;
            }
            value = value * 10 + (ch - '0');
        }
        if (value > 255)
        {
            return false;
        }
    }
    return true;
}

static auto isInvitationHost(const std::string& host) noexcept -> bool
{
    if (host.empty() || host.size() > 253)
    {
        return false;
    }
    if (host.find(':') != std::string::npos)
    {
        const auto compressed = host.find("::");
        if (host.find(":::") != std::string::npos ||
            (compressed != std::string::npos && host.find("::", compressed + 2) != std::string::npos) ||
            (host.front() == ':' && host.rfind("::", 0) != 0) ||
            (host.back() == ':' && (host.size() < 2 || host.compare(host.size() - 2, 2, "::") != 0)))
        {
            return false;
        }
        std::vector<std::string> groups;
        std::size_t start = 0;
        while (start <= host.size())
        {
            const auto colon = host.find(':', start);
            if (colon == std::string::npos)
            {
                groups.push_back(host.substr(start));
                break;
            }
            groups.push_back(host.substr(start, colon - start));
            start = colon + 1;
        }
        int words = 0;
        for (std::size_t index = 0; index < groups.size(); ++index)
        {
            const auto& group = groups[index];
            if (group.find('.') != std::string::npos)
            {
                if (index + 1 != groups.size() || !isIpv4(group))
                {
                    return false;
                }
                words += 2;
            }
            else
            {
                if (group.size() > 4)
                {
                    return false;
                }
                for (const char ch : group)
                {
                    if (!isHexChar(ch))
                    {
                        return false;
                    }
                }
                ++words;
            }
        }
        return compressed == std::string::npos ? words == 8 : words < 8;
    }

    bool numeric = true;
    for (const char ch : host)
    {
        numeric &= (ch >= '0' && ch <= '9') || ch == '.';
    }
    if (numeric && host.find('.') != std::string::npos)
    {
        return isIpv4(host);
    }

    const auto domain = host.back() == '.' ? host.substr(0, host.size() - 1) : host;
    if (domain.empty())
    {
        return false;
    }
    std::size_t start = 0;
    while (start <= domain.size())
    {
        const auto dot = domain.find('.', start);
        const auto label = dot == std::string::npos ? domain.substr(start) : domain.substr(start, dot - start);
        if (label.empty() || label.size() > 63 || label.front() == '-' || label.back() == '-')
        {
            return false;
        }
        for (const char ch : label)
        {
            if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') ||
                  (ch >= 'A' && ch <= 'Z') || ch == '-'))
            {
                return false;
            }
        }
        if (dot == std::string::npos)
        {
            break;
        }
        start = dot + 1;
    }
    return true;
}

class InvitationJsonCursor final {
public:
    InvitationJsonCursor(const char* data, std::size_t length) noexcept
        : data_(data), length_(length), pos_(0)
    {
    }

    auto skipWhitespace() noexcept -> void
    {
        while (pos_ < length_)
        {
            const char ch = data_[pos_];
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')
            {
                ++pos_;
            }
            else
            {
                break;
            }
        }
    }

    auto consume(char expected) noexcept -> bool
    {
        skipWhitespace();
        if (pos_ >= length_ || data_[pos_] != expected)
        {
            return false;
        }
        ++pos_;
        return true;
    }

    auto peek(char& out) noexcept -> bool
    {
        skipWhitespace();
        if (pos_ >= length_)
        {
            return false;
        }
        out = data_[pos_];
        return true;
    }

    auto atEnd() noexcept -> bool
    {
        skipWhitespace();
        return pos_ == length_;
    }

    auto readString(std::string& out) -> bool
    {
        skipWhitespace();
        if (pos_ >= length_ || data_[pos_] != '"')
        {
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < length_)
        {
            const unsigned char ch = static_cast<unsigned char>(data_[pos_++]);
            if (ch == '"')
            {
                return true;
            }
            if (ch < 0x20)
            {
                return false;
            }
            if (ch != '\\')
            {
                out.push_back(static_cast<char>(ch));
                continue;
            }
            if (pos_ >= length_)
            {
                return false;
            }
            const char esc = data_[pos_++];
            switch (esc)
            {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u':
            {
                std::uint32_t codepoint = 0;
                if (!readHex4(codepoint))
                {
                    return false;
                }
                if (codepoint >= 0xD800 && codepoint <= 0xDBFF)
                {
                    if (pos_ + 2 > length_ || data_[pos_] != '\\' || data_[pos_ + 1] != 'u')
                    {
                        return false;
                    }
                    pos_ += 2;
                    std::uint32_t low = 0;
                    if (!readHex4(low) || low < 0xDC00 || low > 0xDFFF)
                    {
                        return false;
                    }
                    codepoint = 0x10000 + (((codepoint - 0xD800) << 10) | (low - 0xDC00));
                }
                else if (codepoint >= 0xDC00 && codepoint <= 0xDFFF)
                {
                    return false;
                }
                appendUtf8(codepoint, out);
                break;
            }
            default:
                return false;
            }
        }
        return false;
    }

    auto readNumber(double& out) noexcept -> bool
    {
        skipWhitespace();
        const std::size_t start = pos_;
        if (pos_ < length_ && data_[pos_] == '-')
        {
            ++pos_;
        }
        if (pos_ >= length_)
        {
            return false;
        }
        if (data_[pos_] == '0')
        {
            ++pos_;
            if (pos_ < length_ && data_[pos_] >= '0' && data_[pos_] <= '9')
            {
                return false;
            }
        }
        else if (data_[pos_] >= '1' && data_[pos_] <= '9')
        {
            while (pos_ < length_ && data_[pos_] >= '0' && data_[pos_] <= '9')
            {
                ++pos_;
            }
        }
        else
        {
            return false;
        }
        if (pos_ < length_ && data_[pos_] == '.')
        {
            ++pos_;
            if (pos_ >= length_ || data_[pos_] < '0' || data_[pos_] > '9')
            {
                return false;
            }
            while (pos_ < length_ && data_[pos_] >= '0' && data_[pos_] <= '9')
            {
                ++pos_;
            }
        }
        if (pos_ < length_ && (data_[pos_] == 'e' || data_[pos_] == 'E'))
        {
            ++pos_;
            if (pos_ < length_ && (data_[pos_] == '+' || data_[pos_] == '-'))
            {
                ++pos_;
            }
            if (pos_ >= length_ || data_[pos_] < '0' || data_[pos_] > '9')
            {
                return false;
            }
            while (pos_ < length_ && data_[pos_] >= '0' && data_[pos_] <= '9')
            {
                ++pos_;
            }
        }
        std::string token(data_ + start, pos_ - start);
        char* endPtr = nullptr;
        const double value = std::strtod(token.c_str(), &endPtr);
        if (endPtr != token.c_str() + token.size() || !std::isfinite(value))
        {
            return false;
        }
        out = value;
        return true;
    }

private:
    auto readHex4(std::uint32_t& out) noexcept -> bool
    {
        if (pos_ + 4 > length_)
        {
            return false;
        }
        std::uint32_t value = 0;
        for (int i = 0; i < 4; ++i)
        {
            const char ch = data_[pos_++];
            value <<= 4;
            if (ch >= '0' && ch <= '9')
            {
                value |= static_cast<std::uint32_t>(ch - '0');
            }
            else if (ch >= 'a' && ch <= 'f')
            {
                value |= static_cast<std::uint32_t>(ch - 'a' + 10);
            }
            else if (ch >= 'A' && ch <= 'F')
            {
                value |= static_cast<std::uint32_t>(ch - 'A' + 10);
            }
            else
            {
                return false;
            }
        }
        out = value;
        return true;
    }

    static auto appendUtf8(std::uint32_t cp, std::string& out) -> void
    {
        if (cp <= 0x7F)
        {
            out.push_back(static_cast<char>(cp));
        }
        else if (cp <= 0x7FF)
        {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else if (cp <= 0xFFFF)
        {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else
        {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    const char* data_;
    std::size_t length_;
    std::size_t pos_;
};

auto parsePreviewConnectionInvitation(
    const char* jsonUtf8,
    std::size_t length,
    PreviewConnectionInvitation& outInvitation,
    std::string& outError) -> bool
{
    outError = kDefaultInvitationError;
    if (!jsonUtf8 || length == 0 || length > kMaximumInvitationBytes)
    {
        return false;
    }

    InvitationJsonCursor cursor(jsonUtf8, length);
    if (!cursor.consume('{'))
    {
        return false;
    }

    PreviewConnectionInvitation candidate;
    std::unordered_set<std::string> fields;
    std::string type;
    double version = 0.0;
    double port = 0.0;

    char next = '\0';
    if (!cursor.peek(next))
    {
        return false;
    }
    if (next == '}')
    {
        return false;
    }

    while (true)
    {
        std::string key;
        if (!cursor.readString(key) || !cursor.consume(':'))
        {
            return false;
        }
        if (!fields.insert(key).second)
        {
            return false;
        }

        if (key == "version" || key == "port")
        {
            double number = 0.0;
            if (!cursor.readNumber(number))
            {
                return false;
            }
            if (key == "version")
            {
                version = number;
            }
            else
            {
                port = number;
            }
        }
        else
        {
            std::string value;
            if (!cursor.readString(value))
            {
                return false;
            }
            if (key == "type")
            {
                type = std::move(value);
            }
            else if (key == "host")
            {
                candidate.host = std::move(value);
            }
            else if (key == "accessToken")
            {
                candidate.accessToken = std::move(value);
            }
            else if (key == "certificateFingerprint")
            {
                candidate.certificateFingerprint = std::move(value);
            }
            else
            {
                return false;
            }
        }

        if (!cursor.peek(next))
        {
            return false;
        }
        if (next == ',')
        {
            cursor.consume(',');
            continue;
        }
        if (next == '}')
        {
            cursor.consume('}');
            break;
        }
        return false;
    }

    if (!cursor.atEnd() ||
        fields.size() != 6 ||
        type != "liberafx_preview_connection" ||
        version != 1.0 ||
        !std::isfinite(port) ||
        port < 1.0 ||
        port > 65535.0 ||
        std::floor(port) != port ||
        !isInvitationHost(candidate.host) ||
        !isHex64(candidate.accessToken) ||
        !isHex64(candidate.certificateFingerprint))
    {
        return false;
    }

    candidate.port = static_cast<std::int32_t>(port);
    outInvitation = std::move(candidate);
    outError.clear();
    return true;
}

} // namespace liberafx::host
