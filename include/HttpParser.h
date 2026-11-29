#pragma once

#include "Request.h"

#include <cstddef>
#include <string_view>

inline constexpr std::size_t MAX_REQUEST_TARGET_BYTES = 8192;
inline constexpr std::size_t MAX_REQUEST_HEADER_BYTES = 8192;
inline constexpr std::size_t MAX_REQUEST_HEADER_LINES = 100;

struct ParseResult
{
    Request request;
    int errorStatus = 0; // 0 means success; otherwise the HTTP error to send.
};

// Expects exactly the request line and headers, including the final CRLF CRLF.
ParseResult parseRequestHead(std::string_view head);
