// http_server.cpp — HTTP/1.1 file server over our TCP (Part D).
// Usage: run-server [-p PORT] [-d DOCROOT] [--log LOGFILE]   (defaults 8080, ./www)

#include <cctype>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <vector>

#include "pktlog.h"
#include "rawsock.h"
#include "tcp_conn.h"

namespace {

constexpr int HEAD_TIMEOUT_MS = 10000;
constexpr size_t MAX_HEAD = 64 * 1024;

int64_t now_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string content_type(const std::string& path) {
    size_t slash = path.rfind('/');
    size_t dot = path.rfind('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
        return "application/octet-stream";
    std::string ext = lower(path.substr(dot + 1));
    if (ext == "html" || ext == "htm") return "text/html";
    if (ext == "txt") return "text/plain";
    if (ext == "css") return "text/css";
    if (ext == "js") return "application/javascript";
    if (ext == "json") return "application/json";
    if (ext == "png") return "image/png";
    if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
    if (ext == "gif") return "image/gif";
    if (ext == "pdf") return "application/pdf";
    return "application/octet-stream";
}

// METHOD SP TARGET SP HTTP/x.y, single spaces, TARGET starting with '/'.
bool parse_request_line(const std::string& line, std::string& method, std::string& target) {
    size_t a = line.find(' ');
    if (a == std::string::npos) return false;
    size_t b = line.find(' ', a + 1);
    if (b == std::string::npos || line.find(' ', b + 1) != std::string::npos) return false;
    method = line.substr(0, a);
    target = line.substr(a + 1, b - a - 1);
    std::string version = line.substr(b + 1);
    if (method.empty() || target.empty() || target[0] != '/') return false;
    for (char c : method)
        if (c <= 32 || c >= 127) return false;
    // HTTP/digits.digits
    if (version.compare(0, 5, "HTTP/") != 0) return false;
    size_t dot = version.find('.', 5);
    if (dot == std::string::npos || dot == 5 || dot + 1 == version.size()) return false;
    for (size_t i = 5; i < version.size(); ++i)
        if (i != dot && !std::isdigit(static_cast<unsigned char>(version[i]))) return false;
    return true;
}

bool has_dotdot_segment(const std::string& path) {
    size_t start = 0;
    for (;;) {
        size_t slash = path.find('/', start);
        std::string segment = path.substr(start, slash == std::string::npos ? std::string::npos
                                                                            : slash - start);
        if (segment == "..") return true;
        if (slash == std::string::npos) return false;
        start = slash + 1;
    }
}

bool read_file(const std::string& path, std::string& data) {
    struct stat st{};
    if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    data = ss.str();
    return true;
}

bool is_directory(const std::string& path) {
    struct stat st{};
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

struct Reply {
    int status = 200;
    std::string reason = "OK";
    std::string type = "text/html";
    std::string body;
};

Reply error_reply(int status, const std::string& reason) {
    Reply r;
    r.status = status;
    r.reason = reason;
    r.type = "text/html";
    r.body = "<html><head><title>" + std::to_string(status) + " " + reason +
             "</title></head><body><h1>" + std::to_string(status) + " " + reason +
             "</h1></body></html>\n";
    return r;
}

Reply choose_reply(const std::string& request_line, const std::string& docroot, bool& head) {
    std::string method, target;
    head = false;
    if (!parse_request_line(request_line, method, target)) return error_reply(400, "Bad Request");
    if (method != "GET" && method != "HEAD") return error_reply(501, "Not Implemented");
    head = method == "HEAD";
    std::string path = target.substr(0, target.find('?'));
    if (has_dotdot_segment(path)) return error_reply(403, "Forbidden");

    std::string file = docroot + path;
    if (file.back() == '/')
        file += "index.html";
    else if (is_directory(file))
        file += "/index.html";
    Reply r;
    if (!read_file(file, r.body)) return error_reply(404, "Not Found");
    r.type = content_type(file);
    return r;
}

// Reads up to the blank line ending the request head. False if the client
// closed, failed, or did not finish within 10 s.
bool read_head(TcpConnection& conn, std::string& head) {
    int64_t deadline = now_ms() + HEAD_TIMEOUT_MS;
    uint8_t buf[8192];
    for (;;) {
        if (head.find("\r\n\r\n") != std::string::npos || head.find("\n\n") != std::string::npos)
            return true;
        if (head.size() > MAX_HEAD) return true;  // answered with 400 below
        int64_t left = deadline - now_ms();
        if (left <= 0) return false;
        long n = conn.receive(buf, sizeof buf, int(left));
        if (n <= 0) return false;
        head.append(reinterpret_cast<char*>(buf), size_t(n));
    }
}

void serve(TcpConnection& conn, const std::string& docroot) {
    std::string head;
    if (!read_head(conn, head)) {
        conn.close();
        return;
    }
    std::string line = head.substr(0, head.find('\n'));
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (head.size() > MAX_HEAD && head.find('\n') == std::string::npos) line.clear();

    bool is_head = false;
    Reply r = choose_reply(line, docroot, is_head);
    fprintf(stderr, "%s -> %d\n", line.c_str(), r.status);

    std::string out = "HTTP/1.1 " + std::to_string(r.status) + " " + r.reason + "\r\n" +
                      "Content-Length: " + std::to_string(r.body.size()) + "\r\n" +
                      "Content-Type: " + r.type + "\r\n" + "Connection: close\r\n\r\n";
    if (!is_head) out += r.body;
    if (conn.send_all(reinterpret_cast<const uint8_t*>(out.data()), out.size())) conn.close();
}

int usage() {
    fprintf(stderr, "usage: run-server [-p PORT] [-d DOCROOT] [--log LOGFILE]\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    int port = 8080;
    std::string docroot = "./www", log_path;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (i + 1 >= argc) return usage();
        if (arg == "-p") {
            std::string value = argv[++i];
            if (value.empty() || value.size() > 5) return usage();
            for (char c : value)
                if (!std::isdigit(static_cast<unsigned char>(c))) return usage();
            port = std::stoi(value);
            if (port < 1 || port > 65535) return usage();
        } else if (arg == "-d") {
            docroot = argv[++i];
        } else if (arg == "--log") {
            log_path = argv[++i];
        } else {
            return usage();
        }
    }
    while (docroot.size() > 1 && docroot.back() == '/') docroot.pop_back();

    PacketLog log;
    if (!log.open(log_path)) {
        perror(log_path.c_str());
        return 1;
    }
    RawSocket sock;
    if (!sock.ok()) return 1;
    auto conn = std::make_unique<TcpConnection>(sock, log);

    for (;;) {
        try {
            if (conn->accept(uint16_t(port))) serve(*conn, docroot);
        } catch (const std::exception& e) {
            fprintf(stderr, "error: %s\n", e.what());
        }
    }
}
