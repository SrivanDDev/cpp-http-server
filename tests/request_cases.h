#pragma once

#include <string>
#include <vector>

struct RequestCase
{
    std::string name;
    std::string head;
    int errorStatus;
};

inline std::vector<RequestCase> strictRequestCases()
{
    const std::string start = "GET / HTTP/1.1\r\nHost: localhost\r\n";
    std::vector<RequestCase> cases = {
        {"HTTP/1.1 with Host", start + "\r\n", 0},
        {"double space", "GET  / HTTP/1.1\r\nHost: localhost\r\n\r\n", 400},
        {"extra request line token", "GET / HTTP/1.1 extra\r\nHost: localhost\r\n\r\n", 400},
        {"missing version", "GET /\r\n\r\n", 400},
        {"HTTP/2.0", "GET / HTTP/2.0\r\nHost: localhost\r\n\r\n", 505},
        {"HTTP/1.2", "GET / HTTP/1.2\r\nHost: localhost\r\n\r\n", 505},
        {"wrong protocol", "GET / FTP/1.0\r\n\r\n", 400},
        {"non-token method", "GE(T / HTTP/1.1\r\nHost: localhost\r\n\r\n", 400},
        {"unknown method", "BREW / HTTP/1.1\r\nHost: localhost\r\n\r\n", 501},
        {"unsupported PUT", "PUT / HTTP/1.1\r\nHost: localhost\r\n\r\n", 405},
        {"unsupported DELETE", "DELETE / HTTP/1.1\r\nHost: localhost\r\n\r\n", 405},
        {"unsupported PATCH", "PATCH / HTTP/1.1\r\nHost: localhost\r\n\r\n", 405},
        {"long target", "GET /" + std::string(8192, 'a') + " HTTP/1.1\r\nHost: x\r\n\r\n", 414},
        {"missing Host", "GET / HTTP/1.1\r\n\r\n", 400},
        {"duplicate Host", start + "hOsT: localhost\r\n\r\n", 400},
        {"HTTP/1.0 without Host", "GET / HTTP/1.0\r\n\r\n", 0},
        {"space before colon", "GET / HTTP/1.1\r\nHost : x\r\n\r\n", 400},
        {"non-token header name", start + "Bad(Name: x\r\n\r\n", 400},
        {"empty header name", start + ": x\r\n\r\n", 400},
        {"space obs-fold", start + " Continued: x\r\n\r\n", 400},
        {"tab obs-fold", start + "\tContinued: x\r\n\r\n", 400},
        {"NUL header value", start + "X: a" + std::string(1, '\0') + "b\r\n\r\n", 400},
        {"bare CR value", start + "X: a\rb\r\n\r\n", 400},
        {"control header value",
         start + "X: a\x01"
                 "b\r\n\r\n",
         400},
        {"DEL header value",
         start + "X: a\x7f"
                 "b\r\n\r\n",
         400},
        {"oversized headers", start + "X: " + std::string(8192, 'a') + "\r\n\r\n", 431},
        {"bare LF lines", "GET / HTTP/1.1\nHost: localhost\n\n", 400},
        {"bare LF value", start + "X: a\nb\r\n\r\n", 400},
        {"alphabetic length", start + "Content-Length: abc\r\n\r\n", 400},
        {"length list", start + "Content-Length: 5, 10\r\n\r\n", 400},
        {"negative length", start + "Content-Length: -5\r\n\r\n", 400},
        {"length overflow", start + "Content-Length: 18446744073709551616\r\n\r\n", 400},
        {"duplicated length", start + "Content-Length: 5\r\nContent-Length: 5\r\n\r\n", 400},
        {"length and transfer encoding",
         start + "Content-Length: 5\r\nTransfer-Encoding: chunked\r\n\r\n", 400},
        {"unsupported encoding", start + "Transfer-Encoding: gzip\r\n\r\n", 501},
        {"encoding list", start + "Transfer-Encoding: gzip, chunked\r\n\r\n", 501},
        {"POST without length", "POST / HTTP/1.1\r\nHost: localhost\r\n\r\n", 411},
        {"empty Host", "GET / HTTP/1.1\r\nHost: \t\r\n\r\n", 400}};
    std::string many = start;
    for (int i = 0; i < 100; ++i)
        many += "X: a\r\n";
    cases.push_back({"101 header lines", many + "\r\n", 431});
    return cases;
}
