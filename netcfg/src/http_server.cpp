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

constexpr int headTimeoutMs = 10000;
constexpr size_t maxHead = 64 * 1024;

int64_t nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

std::string lower(std::string text) {
    for (char& character : text) character = char(std::tolower(static_cast<unsigned char>(character)));
    return text;
}

std::string contentType(const std::string& path) {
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

bool parseRequestLine(const std::string& line, std::string& method, std::string& target) {
    size_t firstSpace = line.find(' ');
    if (firstSpace == std::string::npos) return false;
    size_t secondSpace = line.find(' ', firstSpace + 1);
    if (secondSpace == std::string::npos || line.find(' ', secondSpace + 1) != std::string::npos) return false;
    method = line.substr(0, firstSpace);
    target = line.substr(firstSpace + 1, secondSpace - firstSpace - 1);
    std::string version = line.substr(secondSpace + 1);
    if (method.empty() || target.empty() || target[0] != '/') return false;
    for (char character : method)
        if (character <= 32 || character >= 127) return false;

    if (version.compare(0, 5, "HTTP/") != 0) return false;
    size_t dot = version.find('.', 5);
    if (dot == std::string::npos || dot == 5 || dot + 1 == version.size()) return false;
    for (size_t index = 5; index < version.size(); ++index)
        if (index != dot && !std::isdigit(static_cast<unsigned char>(version[index]))) return false;
    return true;
}

bool hasDotDot(const std::string& path) {
    size_t position = 0;
    for (;;) {
        size_t slash = path.find('/', position);
        std::string segment = path.substr(position, slash == std::string::npos ? std::string::npos : slash - position);
        if (segment == "..") return true; // reject a parent segment
        if (slash == std::string::npos) return false;
        position = slash + 1;
    }
}

bool readFile(const std::string& path, std::string& data) {
    struct stat fileStatus{};
    if (stat(path.c_str(), &fileStatus) != 0 || !S_ISREG(fileStatus.st_mode)) return false;
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    std::ostringstream stream;
    stream << input.rdbuf();
    data = stream.str();
    return true;
}

bool isDirectory(const std::string& path) {
    struct stat fileStatus{};
    return stat(path.c_str(), &fileStatus) == 0 && S_ISDIR(fileStatus.st_mode);
}

struct Reply {
    int status = 200;
    std::string reason = "OK";
    std::string type = "text/html";
    std::string body;
};

Reply errorReply(int status, const std::string& reason) {
    Reply reply;
    reply.status = status;
    reply.reason = reason;
    reply.type = "text/html";
    reply.body = "<html><head><title>" + std::to_string(status) + " " + reason +
             "</title></head><body><h1>" + std::to_string(status) + " " + reason +
             "</h1></body></html>\n";
    return reply;
}

Reply chooseReply(const std::string& requestLine, const std::string& docroot, bool& head) {
    std::string method, target;
    head = false;
    if (!parseRequestLine(requestLine, method, target)) return errorReply(400, "Bad Request");
    if (method != "GET" && method != "HEAD") return errorReply(501, "Not Implemented");
    head = method == "HEAD";
    std::string path = target.substr(0, target.find('?'));
    if (hasDotDot(path)) return errorReply(403, "Forbidden");

    std::string file = docroot + path;
    if (file.back() == '/') // directory maps to index html
        file += "index.html";
    else if (isDirectory(file))
        file += "/index.html";
    Reply reply;
    if (!readFile(file, reply.body)) return errorReply(404, "Not Found");
    reply.type = contentType(file);
    return reply;
}

bool readHead(TcpConnection& connection, std::string& head) {
    int64_t deadline = nowMs() + headTimeoutMs;
    uint8_t chunk[8192];
    for (;;) {
        if (head.find("\r\n\r\n") != std::string::npos || head.find("\n\n") != std::string::npos)
            return true;
        if (head.size() > maxHead) return true; // oversize head is bad request
        int64_t timeLeft = deadline - nowMs();
        if (timeLeft <= 0) return false;
        long bytesRead = connection.receive(chunk, sizeof chunk, int(timeLeft));
        if (bytesRead <= 0) return false;
        head.append(reinterpret_cast<char*>(chunk), size_t(bytesRead));
    }
}

void serve(TcpConnection& connection, const std::string& docroot) {
    std::string head;
    if (!readHead(connection, head)) {
        connection.close();
        return;
    }
    std::string line = head.substr(0, head.find('\n'));
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (head.size() > maxHead && head.find('\n') == std::string::npos) line.clear();

    bool isHead = false;
    Reply reply = chooseReply(line, docroot, isHead);
    fprintf(stderr, "%s -> %d\n", line.c_str(), reply.status);

    std::string response = "HTTP/1.1 " + std::to_string(reply.status) + " " + reply.reason + "\r\n" +
                      "Content-Length: " + std::to_string(reply.body.size()) + "\r\n" +
                      "Content-Type: " + reply.type + "\r\n" + "Connection: close\r\n\r\n";
    if (!isHead) response += reply.body; // omit body for head
    if (connection.sendAll(reinterpret_cast<const uint8_t*>(response.data()), response.size())) connection.close();
}

int usage() {
    fprintf(stderr, "usage: run-server [-p PORT] [-d DOCROOT] [--log LOGFILE]\n");
    return 2;
}

}

int main(int argc, char** argv) {
    int port = 8080;
    std::string docroot = "./www", logPath;
    for (int index = 1; index < argc; ++index) {
        std::string arg = argv[index];
        if (index + 1 >= argc) return usage();
        if (arg == "-p") {
            std::string value = argv[++index];
            if (value.empty() || value.size() > 5) return usage();
            for (char character : value)
                if (!std::isdigit(static_cast<unsigned char>(character))) return usage();
            port = std::stoi(value);
            if (port < 1 || port > 65535) return usage();
        } else if (arg == "-d") {
            docroot = argv[++index];
        } else if (arg == "--log") {
            logPath = argv[++index];
        } else {
            return usage();
        }
    }
    while (docroot.size() > 1 && docroot.back() == '/') docroot.pop_back();

    PacketLog log;
    if (!log.open(logPath)) {
        perror(logPath.c_str());
        return 1;
    }
    RawSocket socket;
    if (!socket.ok()) return 1;
    auto connection = std::make_unique<TcpConnection>(socket, log);

    for (;;) {
        try {
            if (connection->accept(uint16_t(port))) serve(*connection, docroot);
        } catch (const std::exception& error) {
            fprintf(stderr, "error: %s\n", error.what());
        }
    }
}
