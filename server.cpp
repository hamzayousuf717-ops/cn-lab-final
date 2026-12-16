// Mini HTTP/1.1 Web Server (C++, multi-threaded, BSD sockets)
// Compile: g++ server.cpp -o server -pthread
// Run:     ./server 41234 ./my_web/
#include <iostream>
#include <string>
#include <sstream>
#include <vector>
#include <cstring>
#include <csignal>
#include <thread>
#include <mutex>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <arpa/inet.h>
using namespace std;

// ===== CHANGE THIS to your registration number =====
const string STUDENT_ID = "517933";

string docRoot;
mutex logMutex;   // so log lines from different threads don't mix

// Send ALL bytes (one send() may send only part of the data)
bool sendAll(int fd, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, data + sent, len - sent, 0);
        if (n <= 0) return false;
        sent += n;
    }
    return true;
}

// Content-Type from file extension
string contentType(const string& path) {
    auto endsWith = [&](const string& ext) {
        return path.size() >= ext.size() &&
               path.compare(path.size() - ext.size(), ext.size(), ext) == 0;
    };
    if (endsWith(".html")) return "text/html";
    if (endsWith(".txt"))  return "text/plain";
    return "application/octet-stream";
}

// Build status line + headers (every line ends with \r\n, then a blank line)
string makeHeaders(const string& status, const string& type, size_t length) {
    return "HTTP/1.1 " + status + "\r\n"
           "Content-Type: " + type + "\r\n"
           "Content-Length: " + to_string(length) + "\r\n"
           "Connection: close\r\n"
           "X-Student-ID: " + STUDENT_ID + "\r\n"
           "\r\n";
}

// Send 400 / 404 / 501 with a short HTML body
void sendError(int fd, const string& status, const string& message) {
    string body = "<html><body><h1>" + status + "</h1><p>" + message + "</p></body></html>\n";
    string resp = makeHeaders(status, "text/html", body.size()) + body;
    sendAll(fd, resp.c_str(), resp.size());
}

void handleClient(int fd, string clientIP, int clientPort) {
    // 1. Keep calling recv() until the blank line \r\n\r\n ends the headers
    string request;
    char buf[4096];
    while (request.find("\r\n\r\n") == string::npos) {
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) { close(fd); return; }      // client closed / idle connection ended
        request.append(buf, n);
        if (request.size() > 65536) break;       // safety limit
    }

    // 2. First line = request line
    string requestLine = request.substr(0, request.find("\r\n"));
    {
        lock_guard<mutex> lock(logMutex);
        cout << clientIP << ":" << clientPort << " " << requestLine << endl;
    }

    // 3. Split into method, path, version (must be exactly 3 parts)
    stringstream ss(requestLine);
    vector<string> parts;
    string word;
    while (ss >> word) parts.push_back(word);

    if (parts.size() != 3 || parts[2].rfind("HTTP/", 0) != 0) {
        sendError(fd, "400 Bad Request", "The request line is malformed.");
        close(fd); return;
    }
    string method = parts[0], path = parts[1];

    if (method != "GET") {
        sendError(fd, "501 Not Implemented", "Only GET is supported.");
        close(fd); return;
    }

    if (path == "/") path = "/one.html";
    size_t q = path.find('?');                 // ignore any ?query
    if (q != string::npos) path = path.substr(0, q);

    // Block "../" so nobody can read files outside the document root
    if (path.find("..") != string::npos) {
        sendError(fd, "404 Not Found", "The requested file was not found.");
        close(fd); return;
    }

    // 4. Open the file and get its exact size with stat()
    string fullPath = docRoot + path;
    struct stat st;
    int file = open(fullPath.c_str(), O_RDONLY);
    if (file < 0 || fstat(file, &st) < 0 || !S_ISREG(st.st_mode)) {
        if (file >= 0) close(file);
        sendError(fd, "404 Not Found", "The requested file was not found.");
        close(fd); return;
    }

    // 5. Send headers, then the whole file in chunks
    string headers = makeHeaders("200 OK", contentType(path), st.st_size);
    if (sendAll(fd, headers.c_str(), headers.size())) {
        ssize_t n;
        while ((n = read(file, buf, sizeof(buf))) > 0) {
            if (!sendAll(fd, buf, n)) break;
        }
    }
    close(file);
    close(fd);   // Connection: close
}

int main(int argc, char* argv[]) {
    if (argc != 3) {
        cout << "Usage: ./server <port> <document_root>" << endl;
        return 1;
    }
    int port = atoi(argv[1]);
    docRoot = argv[2];
    if (!docRoot.empty() && docRoot.back() == '/') docRoot.pop_back();

    signal(SIGPIPE, SIG_IGN);   // don't die if the browser closes early

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) { perror("socket"); return 1; }
    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);
    if (bind(server_fd, (sockaddr*)&addr, sizeof(addr)) < 0) { perror("bind"); return 1; }
    listen(server_fd, 50);
    cout << "Server running on port " << port << ", serving " << docRoot << endl;

    while (true) {
        sockaddr_in client{};
        socklen_t len = sizeof(client);
        int client_fd = accept(server_fd, (sockaddr*)&client, &len);
        if (client_fd < 0) continue;
        // One thread per connection
        thread(handleClient, client_fd, string(inet_ntoa(client.sin_addr)),
               ntohs(client.sin_port)).detach();
    }
    close(server_fd);
    return 0;
}
