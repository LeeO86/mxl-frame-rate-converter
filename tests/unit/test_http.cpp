#include "ops/httpserver.hpp"

#include <doctest/doctest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <string>
#include <vector>

namespace {
int connectTo(int port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    timeval tv{5, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons((uint16_t)port);
    REQUIRE(::connect(fd, (sockaddr*)&addr, sizeof(addr)) == 0);
    return fd;
}
void request(int fd, const std::string& path) {
    const std::string r = "GET " + path + " HTTP/1.1\r\nHost: x\r\nSec-WebSocket-Key: x\r\n\r\n";
    REQUIRE(::send(fd, r.data(), r.size(), MSG_NOSIGNAL) == (ssize_t)r.size());
}
// Reads until `text` was seen, the connection ends or 5 s without data.
bool receives(int fd, const std::string& text) {
    std::string got;
    char buf[4096];
    for (ssize_t n; got.find(text) == std::string::npos && (n = ::recv(fd, buf, sizeof(buf), 0)) > 0;) got.append(buf, (size_t)n);
    return got.find(text) != std::string::npos;
}
}  // namespace

TEST_CASE("http: idle connections make room, a WebSocket in use stays") {
    frc::HttpServer server;
    server.start(0, [](const frc::HttpRequest& r) {
        frc::HttpResponse response;
        response.websocket = r.path == "/ws";
        return response;
    });
    const int ws = connectTo(server.port());
    request(ws, "/ws");
    CHECK(receives(ws, "101 Switching"));

    std::vector<int> idle;
    for (int i = 0; i < 400; ++i) idle.push_back(connectTo(server.port()));
    const int probe = connectTo(server.port());
    request(probe, "/livez");
    CHECK(receives(probe, "HTTP/1.1 200"));
    char c;
    CHECK(::recv(idle.front(), &c, 1, 0) == 0);                  // the quietest was closed
    CHECK(::recv(idle.back(), &c, 1, MSG_DONTWAIT) == -1);       // the newest is still open
    server.broadcast("still here");
    CHECK(receives(ws, "still here"));

    ::close(probe);
    ::close(ws);
    for (int fd : idle) ::close(fd);
    server.stop();
}
