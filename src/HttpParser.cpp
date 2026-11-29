#include "HttpParser.h"
#include "Utils.h"

#include <algorithm>
#include <charconv>
#include <cstdint>

static bool isToken(unsigned char c)
{
    constexpr std::string_view punctuation = "!#$%&'*+-.^_`|~";
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           punctuation.find(c) != std::string_view::npos;
}

static std::string_view trimOws(std::string_view value)
{
    const auto first = value.find_first_not_of(" \t");
    if (first == std::string_view::npos)
        return {};
    const auto last = value.find_last_not_of(" \t");
    return value.substr(first, last - first + 1);
}

static bool decodeTarget(Request &request, std::string_view target)
{
    const auto question = target.find('?');
    if (!urlDecode(std::string(target.substr(0, question)), request.path, false))
        return false;
    for (unsigned char c : request.path)
        if (c < 0x20 || c == 0x7f)
            return false;
    if (question == std::string_view::npos)
        return true;

    auto query = target.substr(question + 1);
    while (!query.empty())
    {
        const auto ampersand = query.find('&');
        const auto parameter = query.substr(0, ampersand);
        if (!parameter.empty())
        {
            const auto equal = parameter.find('=');
            std::string key, value;
            if (!urlDecode(std::string(parameter.substr(0, equal)), key, true))
                return false;
            if (equal != std::string_view::npos &&
                !urlDecode(std::string(parameter.substr(equal + 1)), value, true))
                return false;
            request.queryParameters.emplace(std::move(key), std::move(value));
        }
        if (ampersand == std::string_view::npos)
            break;
        query.remove_prefix(ampersand + 1);
    }
    return true;
}

ParseResult parseRequestHead(std::string_view head)
{
    ParseResult result;
    auto fail = [&](int status)
    {
        result.errorStatus = status;
        return result;
    };
    const auto lineEnd = head.find("\r\n");
    if (lineEnd == std::string_view::npos)
        return fail(400);
    const auto line = head.substr(0, lineEnd);
    const auto first = line.find(' ');
    const auto second = first == std::string_view::npos ? first : line.find(' ', first + 1);
    if (first == std::string_view::npos || second == std::string_view::npos || first == 0 ||
        second == first + 1 || line.find(' ', second + 1) != std::string_view::npos)
        return fail(400);
    const auto method = line.substr(0, first);
    const auto target = line.substr(first + 1, second - first - 1);
    const auto version = line.substr(second + 1);
    if (!std::all_of(method.begin(), method.end(), isToken))
        return fail(400);
    if (target.size() > MAX_REQUEST_TARGET_BYTES)
        return fail(414);
    if (target.empty() || (target.front() != '/' && !(method == "OPTIONS" && target == "*")))
        return fail(400);
    for (unsigned char c : target)
        if (c <= 0x20 || c == 0x7f)
            return fail(400);
    if (version.size() != 8 || version.substr(0, 5) != "HTTP/" || version[6] != '.' ||
        version[5] < '0' || version[5] > '9' || version[7] < '0' || version[7] > '9')
        return fail(400);
    if (version != "HTTP/1.0" && version != "HTTP/1.1")
        return fail(505);

    // The header-block limit excludes the request line so an 8192-byte target
    // is representable independently of the 8192-byte header limit.
    if (head.size() - lineEnd - 2 > MAX_REQUEST_HEADER_BYTES)
        return fail(431);
    if (head.size() < 4 || head.substr(head.size() - 4) != "\r\n\r\n")
        return fail(400);
    result.request.method = std::string(method);
    result.request.version = std::string(version);
    if (!decodeTarget(result.request, target))
        return fail(400);

    size_t position = lineEnd + 2;
    size_t count = 0;
    while (position < head.size())
    {
        const auto end = head.find("\r\n", position);
        if (end == std::string_view::npos)
            return fail(400);
        const auto header = head.substr(position, end - position);
        position = end + 2;
        if (header.empty())
        {
            if (position != head.size())
                return fail(400);
            break;
        }
        if (++count > MAX_REQUEST_HEADER_LINES)
            return fail(431);
        const auto colon = header.find(':');
        if (colon == std::string_view::npos || colon == 0 ||
            !std::all_of(header.begin(), header.begin() + colon, isToken))
            return fail(400);
        const auto rawValue = header.substr(colon + 1);
        for (unsigned char c : rawValue)
            if ((c < 0x20 && c != '\t') || c == 0x7f)
                return fail(400);
        const auto name = toLower(std::string(header.substr(0, colon)));
        const auto value = trimOws(rawValue);
        auto existing = result.request.headers.find(name);
        if (name == "host" && (value.empty() || existing != result.request.headers.end()))
            return fail(400);
        if (existing == result.request.headers.end())
            result.request.headers.emplace(name, std::string(value));
        else
            existing->second += ", " + std::string(value);
    }
    const auto &headers = result.request.headers;
    if (version == "HTTP/1.1" && headers.count("host") == 0)
        return fail(400);
    const auto length = headers.find("content-length");
    const auto transfer = headers.find("transfer-encoding");
    if (length != headers.end() && transfer != headers.end())
        return fail(400);
    if (length != headers.end())
    {
        const auto &value = length->second;
        if (value.empty() || !std::all_of(value.begin(), value.end(),
                                          [](unsigned char c) { return c >= '0' && c <= '9'; }))
            return fail(400);
        std::uint64_t parsed = 0;
        const auto converted = std::from_chars(value.data(), value.data() + value.size(), parsed);
        if (converted.ec != std::errc{} || converted.ptr != value.data() + value.size())
            return fail(400);
    }
    if (transfer != headers.end() && toLower(transfer->second) != "chunked")
        return fail(501);
    if (method == "POST" && length == headers.end() && transfer == headers.end())
        return fail(411);
    if (method != "GET" && method != "HEAD" && method != "POST" && method != "OPTIONS")
    {
        if (method == "PUT" || method == "DELETE" || method == "PATCH" || method == "CONNECT" ||
            method == "TRACE")
            return fail(405);
        return fail(501);
    }
    result.request.isValid = true;
    return result;
}
