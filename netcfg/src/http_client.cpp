#include <cctype>
#include <cstdio>
#include <cstring>
#include <memory>
#include <netdb.h>
#include <arpa/inet.h>
#include <string>
#include <vector>

#include "ip.h"
#include "pktlog.h"
#include "rawsock.h"
#include "tcp_conn.h"

namespace {

constexpr int readTimeoutMs = 10000;

struct Url {
    std::string authority;
    std::string host;
    std::string path;
    uint16_t port = 80;
};

bool parseUrl(const std::string& text, Url& url) {
    const std::string scheme = "http://";
    if (text.size() < scheme.size()) return false;
    for (size_t i = 0; i < scheme.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(text[i])) != scheme[i]) return false;

    std::string rest = text.substr(scheme.size());
    size_t slash = rest.find('/');
    url.authority = rest.substr(0, slash);
    url.path = slash == std::string::npos ? "/" : rest.substr(slash);
    size_t hash = url.path.find('#');
    if (hash != std::string::npos) url.path.erase(hash); // fragment is never sent

    if (url.authority.empty() || url.authority.find_first_of("?#@ \t") != std::string::npos)
        return false;
    size_t colon = url.authority.find(':');
    url.host = url.authority.substr(0, colon);
    if (url.host.empty()) return false;
    if (colon != std::string::npos) {
        std::string port = url.authority.substr(colon + 1);
        if (port.empty() || port.size() > 5) return false;
        for (char character : port)
            if (!std::isdigit(static_cast<unsigned char>(character))) return false;
        unsigned long value = std::stoul(port);
        if (value == 0 || value > 65535) return false;
        url.port = uint16_t(value);
    }
    return true;
}

bool resolve(const std::string& host, uint32_t& ip) {
    if (ipv4FromString(host, ip)) return true;
    addrinfo hints{};
    hints.ai_family = AF_INET;
    addrinfo* result = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || !result) return false;
    ip = ntohl(reinterpret_cast<sockaddr_in*>(result->ai_addr)->sin_addr.s_addr);
    freeaddrinfo(result);
    return true;
}

std::string lower(std::string text) {
    for (char& character : text) character = char(std::tolower(static_cast<unsigned char>(character)));
    return text;
}

std::string trim(const std::string& text) {
    size_t start = text.find_first_not_of(" \t");
    if (start == std::string::npos) return "";
    size_t finish = text.find_last_not_of(" \t");
    return text.substr(start, finish - start + 1);
}

class Reader {
public:
    explicit Reader(TcpConnection& connection) : connection(connection) {}

    bool closedCleanly() const { return eof; }

    bool line(std::string& out) {
        for (;;) {
            size_t newlineAt = buffer.find('\n', position);
            if (newlineAt != std::string::npos) {
                size_t end = (newlineAt > position && buffer[newlineAt - 1] == '\r') ? newlineAt - 1 : newlineAt;
                out.assign(buffer, position, end - position);
                position = newlineAt + 1;
                return true;
            }
            if (!fill()) return false;
        }
    }

    bool exact(size_t count, std::string& out) {
        while (buffer.size() - position < count)
            if (!fill()) return false;
        out.append(buffer, position, count);
        position += count;
        return true;
    }

    bool rest(std::string& out) {
        for (;;) {
            out.append(buffer, position, std::string::npos);
            position = buffer.size();
            if (!fill()) return eof;
        }
    }

private:
    bool fill() {
        if (eof || failed) return false;
        if (position > (1u << 20)) {
            buffer.erase(0, position);
            position = 0;
        }
        uint8_t chunk[65536];
        long bytesRead = connection.receive(chunk, sizeof chunk, readTimeoutMs);
        if (bytesRead > 0) {
            buffer.append(reinterpret_cast<char*>(chunk), size_t(bytesRead));
            return true;
        }
        if (bytesRead == 0)
            eof = true;
        else
            failed = true;
        return false;
    }

    TcpConnection& connection;
    std::string buffer;
    size_t position = 0;
    bool eof = false, failed = false;
};

struct Response {
    int status = 0;
    std::string statusLine;
    std::vector<std::pair<std::string, std::string>> headers;

    const std::string* header(const std::string& name) const {
        for (const auto& field : headers)
            if (field.first == name) return &field.second;
        return nullptr;
    }
};

bool readHead(Reader& reader, Response& response) {
    for (;;) {
        response.headers.clear();
        if (!reader.line(response.statusLine)) return false;

        if (response.statusLine.compare(0, 5, "HTTP/") != 0) return false;
        size_t spaceAt = response.statusLine.find(' ');
        if (spaceAt == std::string::npos || response.statusLine.size() < spaceAt + 4) return false;
        for (size_t index = spaceAt + 1; index < spaceAt + 4; ++index)
            if (!std::isdigit(static_cast<unsigned char>(response.statusLine[index]))) return false;
        response.status = std::stoi(response.statusLine.substr(spaceAt + 1, 3));

        std::string line;
        for (;;) {
            if (!reader.line(line)) return false;
            if (line.empty()) break;
            size_t colon = line.find(':');
            if (colon == std::string::npos) continue;
            response.headers.emplace_back(lower(trim(line.substr(0, colon))), trim(line.substr(colon + 1)));
        }

        if (response.status >= 100 && response.status < 200 && response.status != 101) continue; // skip interim continue replies
        return true;
    }
}

bool readChunked(Reader& reader, std::string& body) {
    std::string line;
    for (;;) {
        if (!reader.line(line)) return false;
        size_t end = line.find_first_of("; \t"); // ignore chunk extension text
        std::string hex = line.substr(0, end);
        if (hex.empty()) return false;
        size_t size = 0;
        for (char digit : hex) {
            if (!std::isxdigit(static_cast<unsigned char>(digit))) return false;
            if (size > (SIZE_MAX >> 4)) return false;
            size = size * 16 + size_t(std::isdigit(static_cast<unsigned char>(digit)) ? digit - '0' : std::tolower(static_cast<unsigned char>(digit)) - 'a' + 10);
        }
        if (size == 0) break;
        if (!reader.exact(size, body)) return false;
        if (!reader.line(line) || !line.empty()) return false;
    }

    for (;;) {
        if (!reader.line(line)) return reader.closedCleanly();
        if (line.empty()) return true; // trailers end on blank line
    }
}

bool readBody(Reader& reader, const Response& response, std::string& body) {
    if ((response.status >= 100 && response.status < 200) || response.status == 204 || response.status == 304) return true;
    if (const std::string* transferEncoding = response.header("transfer-encoding")) {
        std::string codings = lower(*transferEncoding);
        size_t comma = codings.rfind(',');
        std::string last = trim(comma == std::string::npos ? codings : codings.substr(comma + 1));
        if (last == "chunked") return readChunked(reader, body);
        return reader.rest(body);
    }
    if (const std::string* contentLength = response.header("content-length")) {
        if (contentLength->empty()) return false;
        size_t length = 0;
        for (char digit : *contentLength) {
            if (!std::isdigit(static_cast<unsigned char>(digit))) return false;
            if (length > (SIZE_MAX - 9) / 10) return false;
            length = length * 10 + size_t(digit - '0');
        }
        return reader.exact(length, body);
    }
    return reader.rest(body);
}

int usage() {
    fprintf(stderr, "usage: run-client URL [-o OUTFILE] [--log LOGFILE]\n");
    return 2;
}

}

int main(int argc, char** argv) {
    std::string urlText, outPath, logPath;
    for (int index = 1; index < argc; ++index) {
        std::string arg = argv[index];
        if (arg == "-o" && index + 1 < argc)
            outPath = argv[++index];
        else if (arg == "--log" && index + 1 < argc)
            logPath = argv[++index];
        else if (urlText.empty() && !arg.empty() && arg[0] != '-')
            urlText = arg;
        else
            return usage();
    }
    if (urlText.empty()) return usage();

    Url url;
    if (!parseUrl(urlText, url)) {
        fprintf(stderr, "invalid URL: %s\n", urlText.c_str());
        return 2;
    }
    uint32_t ip = 0;
    if (!resolve(url.host, ip)) {
        fprintf(stderr, "cannot resolve host: %s\n", url.host.c_str());
        return 2;
    }

    PacketLog log;
    if (!log.open(logPath)) {
        perror(logPath.c_str());
        return 2;
    }
    RawSocket socket;
    if (!socket.ok()) return 2;
    auto connection = std::make_unique<TcpConnection>(socket, log);

    if (!connection->connect(ip, url.port)) {
        fprintf(stderr, "%s\n", connection->error() == TcpError::Refused ? "connection refused" : "connection timed out");
        return 2;
    }

    std::string request = "GET " + url.path + " HTTP/1.1\r\n" + "Host: " + url.authority +
                          "\r\n" + "User-Agent: col334-a3\r\n" + "Accept: */*\r\n" +
                          "Connection: close\r\n\r\n";
    if (!connection->sendAll(reinterpret_cast<const uint8_t*>(request.data()), request.size())) {
        fprintf(stderr, "failed to send request\n");
        return 2;
    }

    Reader reader(*connection);
    Response response;
    std::string body;
    bool complete = readHead(reader, response);
    if (complete) {
        fprintf(stderr, "%s\n", response.statusLine.c_str());
        complete = readBody(reader, response, body);
    }
    if (complete) connection->close();

    FILE* out = stdout;
    if (!outPath.empty()) {
        out = fopen(outPath.c_str(), "wb");
        if (!out) {
            perror(outPath.c_str());
            return 2;
        }
    }
    bool writeOk = body.empty() || fwrite(body.data(), 1, body.size(), out) == body.size();
    if (out != stdout) fclose(out);
    else fflush(stdout);
    if (!writeOk) {
        fprintf(stderr, "failed to write response\n");
        return 2;
    }

    if (!complete) {
        fprintf(stderr, "incomplete response\n");
        return 2;
    }
    return (response.status >= 200 && response.status < 300) ? 0 : 1; // zero only for success
}
