#include "ClientHandler.h"
#include "HttpParser.h"
#include "HttpResponse.h"
#include "Router.h"

#include <cerrno>
#include <iostream>
#include <string>
#include <sys/socket.h> // Core socket functions and structures
#include <sys/time.h>   // timeval for socket timeouts

// Limits so one client can't make us buffer unlimited data.
static const size_t MAX_BODY_BYTES = 1024 * 1024;
static const int SOCKET_TIMEOUT_SECONDS = 10;

// send() may write only part of the buffer, so keep going until it's all out.
static bool sendAll(int clientSocket, const std::string &data)
{
    size_t totalSent = 0;
    while (totalSent < data.size())
    {
        // MSG_NOSIGNAL: if the client hung up, return an error instead of
        // killing the whole server with SIGPIPE.
        ssize_t sent =
            send(clientSocket, data.data() + totalSent, data.size() - totalSent, MSG_NOSIGNAL);
        if (sent == -1)
        {
            if (errno == EINTR)
                continue;
            return false;
        }
        if (sent == 0)
            return false;
        totalSent += sent;
    }
    return true;
}

// Reads once from the socket and appends to `buffer`.
// Returns bytes read, 0 if the client closed, -1 on error or timeout.
static ssize_t receiveMore(int clientSocket, std::string &buffer)
{
    char chunk[4096];
    ssize_t bytesReceived;
    do
    {
        bytesReceived = recv(clientSocket, chunk, sizeof(chunk), 0);
    } while (bytesReceived == -1 && errno == EINTR);

    if (bytesReceived > 0)
        buffer.append(chunk, bytesReceived);
    return bytesReceived;
}

static void sendError(int clientSocket, int status, const ServerConfig &config)
{
    auto response = errorResponse(status, config);
    if (status == 405)
        response.headers.emplace_back("Allow", "GET, HEAD, POST, OPTIONS");
    sendAll(clientSocket, serialize(response, false));
}

void handleClient(int clientSocket, const ServerConfig &config)
{
    // Without a timeout, a client that connects and sends nothing would hold
    // this thread forever.
    timeval timeout{SOCKET_TIMEOUT_SECONDS, 0};
    setsockopt(clientSocket, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(clientSocket, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    // 1. Keep reading until we have the full header block (ends with a blank line).
    std::string rawRequest;
    size_t headerEnd = std::string::npos;
    size_t validated = 0;
    while (true)
    {
        headerEnd = rawRequest.find("\r\n\r\n");
        const size_t headSize = headerEnd == std::string::npos ? rawRequest.size() : headerEnd + 4;
        // Validate only head bytes: a recv() can also deliver arbitrary binary body data.
        while (validated < headSize)
        {
            const char c = rawRequest[validated];
            if ((c == '\n' && (validated == 0 || rawRequest[validated - 1] != '\r')) ||
                (c == '\r' && validated + 1 < headSize && rawRequest[validated + 1] != '\n'))
            {
                sendError(clientSocket, 400, config);
                return;
            }
            if (c == '\r' && validated + 1 == headSize)
                break; // The LF may arrive in the next recv().
            ++validated;
        }
        const auto lineEnd = rawRequest.find("\r\n");
        const auto firstSpace = rawRequest.find(' ');
        if (firstSpace != std::string::npos &&
            (lineEnd == std::string::npos || firstSpace < lineEnd))
        {
            auto targetEnd = rawRequest.find(' ', firstSpace + 1);
            if (targetEnd == std::string::npos ||
                (lineEnd != std::string::npos && targetEnd > lineEnd))
                targetEnd = lineEnd == std::string::npos ? headSize : lineEnd;
            if (targetEnd - firstSpace - 1 > MAX_REQUEST_TARGET_BYTES)
            {
                sendError(clientSocket, 414, config);
                return;
            }
        }
        if (lineEnd == std::string::npos)
        {
            if (headSize > MAX_REQUEST_TARGET_BYTES + 256)
            {
                sendError(clientSocket, 400, config);
                return;
            }
        }
        else if (headSize - lineEnd - 2 > MAX_REQUEST_HEADER_BYTES)
        {
            sendError(clientSocket, 431, config);
            return;
        }
        if (headerEnd != std::string::npos)
            break;
        const auto received = receiveMore(clientSocket, rawRequest);
        if (received == 0)
            return;
        if (received == -1)
        {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                sendError(clientSocket, 408, config);
            return;
        }
    }

    auto parsed = parseRequestHead(std::string_view(rawRequest).substr(0, headerEnd + 4));
    if (parsed.errorStatus != 0)
    {
        sendError(clientSocket, parsed.errorStatus, config);
        return;
    }
    Request request = std::move(parsed.request);
    // M3 recognizes chunked framing but decoding arrives in M5. Never silently
    // treat an undecoded chunked request as a bodyless request.
    if (request.headers.count("transfer-encoding") != 0)
    {
        sendError(clientSocket, 501, config);
        return;
    }

    // 3. Read the body, if the client said it is sending one.
    size_t contentLength = 0;
    auto lengthHeader = request.headers.find("content-length");
    if (lengthHeader != request.headers.end())
    {
        // Syntax and uint64_t overflow were already checked by parseRequestHead.
        const auto declaredLength = std::stoull(lengthHeader->second);
        if (declaredLength > MAX_BODY_BYTES)
        {
            sendError(clientSocket, 413, config);
            return;
        }
        contentLength = static_cast<size_t>(declaredLength);
    }
    size_t bodyStart = headerEnd + 4;
    while (rawRequest.size() - bodyStart < contentLength)
    {
        if (receiveMore(clientSocket, rawRequest) <= 0)
        {
            std::cerr << "[-] Client stopped before sending the full body\n";
            return;
        }
    }
    request.body = rawRequest.substr(bodyStart, contentLength);

    const Response response = route(request, config);
    std::cout << "[+] " << request.method << ' ' << request.path << " -> " << response.status << ' '
              << reasonPhrase(response.status) << '\n';

    // Persistent connections arrive in M4; M2 keeps one response per connection.
    if (!sendAll(clientSocket, serialize(response, false)))
        std::cerr << "[-] Failed in sending response\n";
}
