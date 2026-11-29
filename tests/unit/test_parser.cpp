#include "../request_cases.h"
#include "HttpParser.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("HTTP requests are parsed and decoded")
{
    auto parsed = parseRequestHead("GET /a%20b.html?q=hello+world&flag&x=%41 HTTP/1.1\r\n"
                                   "Host: localhost\r\n"
                                   "Accept: text/html\r\n"
                                   "accept: text/plain\r\n"
                                   "\r\n");
    REQUIRE(parsed.errorStatus == 0);
    const Request &r = parsed.request;
    CHECK(r.isValid);
    CHECK(r.method == "GET");
    CHECK(r.path == "/a b.html");
    CHECK(r.version == "HTTP/1.1");
    CHECK(r.headers.at("host") == "localhost");
    CHECK(r.headers.at("accept") == "text/html, text/plain"); // duplicates combined
    CHECK(r.queryParameters.at("q") == "hello world");
    CHECK(r.queryParameters.count("flag") == 1);
    CHECK(r.queryParameters.at("x") == "A");

    CHECK(parseRequestHead("GET /\r\n\r\n").errorStatus == 400);                   // no version
    CHECK(parseRequestHead("GET / FTP/1.0\r\n\r\n").errorStatus == 400);           // wrong protocol
    CHECK(parseRequestHead("GET index.html HTTP/1.1\r\n\r\n").errorStatus == 400); // not a /path
    CHECK(parseRequestHead("GET /%zz HTTP/1.1\r\n\r\n").errorStatus == 400);       // bad escape
    CHECK(parseRequestHead("GET / HTTP/1.1\r\nNoColon\r\n\r\n").errorStatus == 400); // bad header
}

TEST_CASE("Strict request head rules return precise error statuses")
{
    for (const auto &example : strictRequestCases())
    {
        DYNAMIC_SECTION(example.name)
        {
            const auto parsed = parseRequestHead(example.head);
            CHECK(parsed.errorStatus == example.errorStatus);
            CHECK(parsed.request.isValid == (example.errorStatus == 0));
        }
    }
}

TEST_CASE("Request size and header count boundaries are independent")
{
    CHECK(parseRequestHead("GET /" + std::string(8191, 'a') + " HTTP/1.1\r\nHost: x\r\n\r\n")
              .errorStatus == 0);
    std::string headers = "Host: x\r\nX: ";
    headers += std::string(MAX_REQUEST_HEADER_BYTES - headers.size() - 4, 'a');
    headers += "\r\n\r\n";
    REQUIRE(headers.size() == MAX_REQUEST_HEADER_BYTES);
    CHECK(parseRequestHead("GET / HTTP/1.1\r\n" + headers).errorStatus == 0);
    headers.insert(headers.size() - 4, "a");
    CHECK(parseRequestHead("GET / HTTP/1.1\r\n" + headers).errorStatus == 431);

    std::string head = "GET / HTTP/1.1\r\nHost: x\r\n";
    for (int i = 0; i < 99; ++i)
        head += "X: a\r\n";
    CHECK(parseRequestHead(head + "\r\n").errorStatus == 0);
    CHECK(parseRequestHead(head + "X: a\r\n\r\n").errorStatus == 431);
}

TEST_CASE("Body framing is validated without consuming a body")
{
    const auto length =
        parseRequestHead("POST /echo HTTP/1.1\r\nHost: x\r\nContent-Length: 0005\r\n\r\n");
    REQUIRE(length.errorStatus == 0);
    CHECK(length.request.body.empty());
    CHECK(length.request.headers.at("content-length") == "0005");
    CHECK(parseRequestHead("POST /echo HTTP/1.1\r\nHost: x\r\n"
                           "Transfer-Encoding: ChUnKeD\r\n\r\n")
              .errorStatus == 0);
    CHECK(parseRequestHead("GET / HTTP/1.1\r\nHost: x\r\n"
                           "Content-Length: 18446744073709551615\r\n\r\n")
              .errorStatus == 0);
}

TEST_CASE("Headers accept tokens and tabs without accepting controls")
{
    const auto parsed = parseRequestHead("GET / HTTP/1.1\r\nHost: x\r\n"
                                         "!#$%&'*+-.^_`|~012Az: \ta\tb\t \r\n\r\n");
    REQUIRE(parsed.errorStatus == 0);
    CHECK(parsed.request.headers.at("!#$%&'*+-.^_`|~012az") == "a\tb");
    CHECK(parseRequestHead("BR!W / HTTP/1.1\r\nHost: x\r\n\r\n").errorStatus == 501);
}

TEST_CASE("Query flags, empty fields, duplicate keys and malformed escapes are preserved")
{
    const auto parsed =
        parseRequestHead("GET /a+b?x=one&x=two&&flag&empty=&=v HTTP/1.1\r\nHost: x\r\n\r\n");
    REQUIRE(parsed.errorStatus == 0);
    CHECK(parsed.request.path == "/a+b");
    CHECK(parsed.request.queryParameters.at("x") == "one");
    CHECK(parsed.request.queryParameters.at("flag").empty());
    CHECK(parsed.request.queryParameters.at("empty").empty());
    CHECK(parsed.request.queryParameters.at("") == "v");
    for (const auto *target : {"/%zz", "/?x=%4", "/?%zz=x", "/%00", "/%0d"})
    {
        INFO(target);
        CHECK(parseRequestHead(std::string("GET ") + target + " HTTP/1.1\r\nHost: x\r\n\r\n")
                  .errorStatus == 400);
    }
}

TEST_CASE("Only OPTIONS can use the asterisk target")
{
    const auto parsed = parseRequestHead("OPTIONS * HTTP/1.1\r\nHost: x\r\n\r\n");
    REQUIRE(parsed.errorStatus == 0);
    CHECK(parsed.request.path == "*");
    CHECK(parseRequestHead("GET * HTTP/1.1\r\nHost: x\r\n\r\n").errorStatus == 400);
}
