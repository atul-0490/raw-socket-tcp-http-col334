// http_client.cpp — HTTP/1.1 client over our TCP (Part C).
// Usage: run-client URL [-o OUTFILE] [--log LOGFILE]
// Exit: 0 complete 2xx, 1 complete other status, 2 anything else.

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

constexpr int READ_TIMEOUT_MS = 10000;

struct Url {
    std::string authority;  // HOST[:PORT] exactly as written, for the Host header
    std::string host;
    std::string path;       // request target, query included
    uint16_t port = 80;
};

bool parse_url(const std::string& text, Url& url) {
    const std::string scheme = "http://";
    if (text.size() < scheme.size()) return false;
    for (size_t i = 0; i < scheme.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(text[i])) != scheme[i]) return false;

    std::string rest = text.substr(scheme.size());
    size_t slash = rest.find('/');
    url.authority = rest.substr(0, slash);
    url.path = slash == std::string::npos ? "/" : rest.substr(slash);
    size_t hash = url.path.find('#');  // fragments are never sent
    if (hash != std::string::npos) url.path.erase(hash);

    if (url.authority.empty() || url.authority.find_first_of("?#@ \t") != std::string::npos)
        return false;
    size_t colon = url.authority.find(':');
    url.host = url.authority.substr(0, colon);
    if (url.host.empty()) return false;
    if (colon != std::string::npos) {
        std::string port = url.authority.substr(colon + 1);
        if (port.empty() || port.size() > 5) return false;
        for (char c : port)
            if (!std::isdigit(static_cast<unsigned char>(c))) return false;
        unsigned long value = std::stoul(port);
        if (value == 0 || value > 65535) return false;
        url.port = uint16_t(value);
    }
    return true;
}

bool resolve(const std::string& host, uint32_t& ip) {
    if (ipv4_from_string(host, ip)) return true;
    addrinfo hints{};
    hints.ai_family = AF_INET;
    addrinfo* result = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || !result) return false;
    ip = ntohl(reinterpret_cast<sockaddr_in*>(result->ai_addr)->sin_addr.s_addr);
    freeaddrinfo(result);
    return true;
}

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t");
    return s.substr(b, e - b + 1);
}

// Buffered reading from the connection.
class Reader {
public:
    explicit Reader(TcpConnection& conn) : conn_(conn) {}

    bool closed_cleanly() const { return eof_; }

    // A line without its CRLF (or LF). False if the stream ended first.
    bool line(std::string& out) {
        for (;;) {
            size_t nl = buf_.find('\n', pos_);
            if (nl != std::string::npos) {
                size_t end = (nl > pos_ && buf_[nl - 1] == '\r') ? nl - 1 : nl;
                out.assign(buf_, pos_, end - pos_);
                pos_ = nl + 1;
                return true;
            }
            if (!fill()) return false;
        }
    }

    bool exact(size_t n, std::string& out) {
        while (buf_.size() - pos_ < n)
            if (!fill()) return false;
        out.append(buf_, pos_, n);
        pos_ += n;
        return true;
    }

    // Everything until the peer closes. True only if it ended with FIN.
    bool rest(std::string& out) {
        for (;;) {
            out.append(buf_, pos_, std::string::npos);
            pos_ = buf_.size();
            if (!fill()) return eof_;
        }
    }

private:
    bool fill() {
        if (eof_ || failed_) return false;
        if (pos_ > (1u << 20)) {
            buf_.erase(0, pos_);
            pos_ = 0;
        }
        uint8_t tmp[65536];
        long n = conn_.receive(tmp, sizeof tmp, READ_TIMEOUT_MS);
        if (n > 0) {
            buf_.append(reinterpret_cast<char*>(tmp), size_t(n));
            return true;
        }
        if (n == 0)
            eof_ = true;
        else
            failed_ = true;
        return false;
    }

    TcpConnection& conn_;
    std::string buf_;
    size_t pos_ = 0;
    bool eof_ = false, failed_ = false;
};

struct Response {
    int status = 0;
    std::string status_line;
    std::vector<std::pair<std::string, std::string>> headers;  // names lower-cased

    const std::string* header(const std::string& name) const {
        for (const auto& h : headers)
            if (h.first == name) return &h.second;
        return nullptr;
    }
};

bool read_head(Reader& in, Response& r) {
    for (;;) {
        r.headers.clear();
        if (!in.line(r.status_line)) return false;
        // "HTTP/x.y SSS reason"
        if (r.status_line.compare(0, 5, "HTTP/") != 0) return false;
        size_t sp = r.status_line.find(' ');
        if (sp == std::string::npos || r.status_line.size() < sp + 4) return false;
        for (size_t i = sp + 1; i < sp + 4; ++i)
            if (!std::isdigit(static_cast<unsigned char>(r.status_line[i]))) return false;
        r.status = std::stoi(r.status_line.substr(sp + 1, 3));

        std::string line;
        for (;;) {
            if (!in.line(line)) return false;
            if (line.empty()) break;
            size_t colon = line.find(':');
            if (colon == std::string::npos) continue;
            r.headers.emplace_back(lower(trim(line.substr(0, colon))), trim(line.substr(colon + 1)));
        }
        // Skip interim responses such as 100 Continue.
        if (r.status >= 100 && r.status < 200 && r.status != 101) continue;
        return true;
    }
}

bool read_chunked(Reader& in, std::string& body) {
    std::string line;
    for (;;) {
        if (!in.line(line)) return false;
        size_t end = line.find_first_of("; \t");  // drop chunk extensions
        std::string hex = line.substr(0, end);
        if (hex.empty()) return false;
        size_t size = 0;
        for (char c : hex) {
            if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
            if (size > (SIZE_MAX >> 4)) return false;
            size = size * 16 + size_t(std::isdigit(static_cast<unsigned char>(c))
                                          ? c - '0'
                                          : std::tolower(static_cast<unsigned char>(c)) - 'a' + 10);
        }
        if (size == 0) break;
        if (!in.exact(size, body)) return false;
        if (!in.line(line) || !line.empty()) return false;
    }
    // Trailers end with an empty line. The body is already complete, so a
    // stream that ends here is accepted.
    while (in.line(line) && !line.empty()) {
    }
    return true;
}

bool read_body(Reader& in, const Response& r, std::string& body) {
    if ((r.status >= 100 && r.status < 200) || r.status == 204 || r.status == 304) return true;
    if (const std::string* te = r.header("transfer-encoding")) {
        std::string codings = lower(*te);
        size_t comma = codings.rfind(',');
        std::string last = trim(comma == std::string::npos ? codings : codings.substr(comma + 1));
        if (last == "chunked") return read_chunked(in, body);
        return in.rest(body);
    }
    if (const std::string* cl = r.header("content-length")) {
        if (cl->empty()) return false;
        size_t len = 0;
        for (char c : *cl) {
            if (!std::isdigit(static_cast<unsigned char>(c))) return false;
            len = len * 10 + size_t(c - '0');
        }
        return in.exact(len, body);
    }
    return in.rest(body);
}

int usage() {
    fprintf(stderr, "usage: run-client URL [-o OUTFILE] [--log LOGFILE]\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    std::string url_text, out_path, log_path;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-o" && i + 1 < argc)
            out_path = argv[++i];
        else if (arg == "--log" && i + 1 < argc)
            log_path = argv[++i];
        else if (url_text.empty() && !arg.empty() && arg[0] != '-')
            url_text = arg;
        else
            return usage();
    }
    if (url_text.empty()) return usage();

    Url url;
    if (!parse_url(url_text, url)) {
        fprintf(stderr, "invalid URL: %s\n", url_text.c_str());
        return 2;
    }
    uint32_t ip = 0;
    if (!resolve(url.host, ip)) {
        fprintf(stderr, "cannot resolve host: %s\n", url.host.c_str());
        return 2;
    }

    PacketLog log;
    if (!log.open(log_path)) {
        perror(log_path.c_str());
        return 2;
    }
    RawSocket sock;
    if (!sock.ok()) return 2;
    auto conn = std::make_unique<TcpConnection>(sock, log);

    if (!conn->connect(ip, url.port)) {
        fprintf(stderr, "%s\n", conn->error() == TcpError::Refused ? "connection refused"
                                                                   : "connection timed out");
        return 2;
    }

    std::string request = "GET " + url.path + " HTTP/1.1\r\n" + "Host: " + url.authority +
                          "\r\n" + "User-Agent: col334-a3\r\n" + "Accept: */*\r\n" +
                          "Connection: close\r\n\r\n";
    if (!conn->send_all(reinterpret_cast<const uint8_t*>(request.data()), request.size())) {
        fprintf(stderr, "failed to send request\n");
        return 2;
    }

    Reader in(*conn);
    Response response;
    std::string body;
    bool complete = read_head(in, response);
    if (complete) {
        fprintf(stderr, "%s\n", response.status_line.c_str());
        complete = read_body(in, response, body);
    }
    if (complete) conn->close();

    FILE* out = stdout;
    if (!out_path.empty()) {
        out = fopen(out_path.c_str(), "wb");
        if (!out) {
            perror(out_path.c_str());
            return 2;
        }
    }
    if (!body.empty()) fwrite(body.data(), 1, body.size(), out);
    if (out != stdout) fclose(out);
    else fflush(stdout);

    if (!complete) {
        fprintf(stderr, "incomplete response\n");
        return 2;
    }
    return (response.status >= 200 && response.status < 300) ? 0 : 1;
}
