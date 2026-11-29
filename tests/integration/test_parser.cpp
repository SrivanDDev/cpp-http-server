#include "../request_cases.h"
#include "harness.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("Strict parser errors are returned over a real socket")
{
    TestServer server;
    for (const auto &example : strictRequestCases())
    {
        DYNAMIC_SECTION(example.name)
        {
            const auto responses = parseResponses(sendRaw(server.port(), example.head));
            REQUIRE(responses.size() == 1);
            const auto &response = responses.front();
            CHECK(response.status == (example.errorStatus == 0 ? 200 : example.errorStatus));
            CHECK(response.headers.at("connection") == "close");
            if (example.errorStatus == 405)
                CHECK(response.headers.at("allow") == "GET, HEAD, POST, OPTIONS");
        }
    }
}

TEST_CASE("Header validation does not inspect body bytes received with the head")
{
    TestServer server;
    auto responses = parseResponses(sendRaw(
        server.port(), "GET /health HTTP/1.1\r\nHost: x\r\nContent-Length: 4\r\n\r\na\nb\r"));
    REQUIRE(responses.size() == 1);
    CHECK(responses.front().status == 200);
    CHECK(responses.front().body == "ok\n");
}

TEST_CASE("Recognized chunked bodies are explicitly rejected until M5 decoding")
{
    TestServer server;
    const auto responses = parseResponses(sendRaw(
        server.port(), "POST /echo HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\n"));
    REQUIRE(responses.size() == 1);
    CHECK(responses.front().status == 501);
}
