// TCP receiver based on the supplied SeniorDesign/server/server.cpp.
// Protocol: one newline-terminated JSON record per connection, port 8080.
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <unistd.h>

#ifdef ENABLE_INGEST
#include <curl/curl.h>
static void forward_record(const std::string &record) {
    const char *url = std::getenv("INGEST_URL");
    const char *token = std::getenv("INGEST_TOKEN");
    if (!url || !token) return;
    CURL *curl = curl_easy_init();
    if (!curl) return;
    std::string auth = std::string("Authorization: Bearer ") + token;
    curl_slist *headers = curl_slist_append(nullptr, "Content-Type: application/json");
    headers = curl_slist_append(headers, auth.c_str());
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, record.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(record.size()));
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 4000L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, +[](char *, size_t a, size_t b, void *) -> size_t { return a*b; });
    auto result = curl_easy_perform(curl);
    long status = 0; curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    if (result != CURLE_OK || status < 200 || status >= 300) std::cerr << "Ingestion failed: " << result << " HTTP " << status << std::endl;
    curl_slist_free_all(headers); curl_easy_cleanup(curl);
}
#endif

int main(int argc, char **argv)
{
    int port = 8080;
    if (argc > 2) {
        std::cerr << "Usage: server [port]\n";
        return 1;
    }
    if (argc == 2) {
        char *end = nullptr;
        long value = std::strtol(argv[1], &end, 10);
        if (!*argv[1] || *end || value < 1 || value > 65535) {
            std::cerr << "Invalid port\n";
            return 1;
        }
        port = static_cast<int>(value);
    }
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        std::cerr << "Socket creation failed: " << std::strerror(errno) << '\n';
        return 1;
    }
    int reuse = 1;
    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
        std::cerr << "SO_REUSEADDR failed\n";
        close(server_fd);
        return 1;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(static_cast<unsigned short>(port));
    if (bind(server_fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) < 0 ||
        listen(server_fd, 5) < 0) {
        std::cerr << "Bind/listen failed: " << std::strerror(errno) << '\n';
        close(server_fd);
        return 1;
    }
    std::cout << "Server listening on port " << port << "..." << std::endl;
    while (true) {
        int client_fd = accept(server_fd, nullptr, nullptr);
        if (client_fd < 0) {
            if (errno == EINTR) continue;
            std::cerr << "Accept failed: " << std::strerror(errno) << '\n';
            continue;
        }
        timeval timeout{15, 0};
        if (setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0) {
            std::cerr << "Receive timeout setup failed\n";
            close(client_fd);
            continue;
        }
        std::string record;
        bool complete = false;
        char buffer[512];
        while (!complete) {
            ssize_t count = recv(client_fd, buffer, sizeof(buffer), 0);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) {
                std::cerr << "Incomplete record (disconnect or receive timeout)\n";
                break;
            }
            record.append(buffer, static_cast<size_t>(count));
            auto newline = record.find('\n');
            size_t record_size = newline == std::string::npos ? record.size() : newline;
            if (record_size > 4096) {
                std::cerr << "Record exceeds 4096 bytes\n";
                break;
            }
            if (newline != std::string::npos) {
                record.resize(newline);
                std::cout << "Received: " << record << std::endl;
                #ifdef ENABLE_INGEST
                forward_record(record);
                #endif
                complete = true;
            }
        }
        close(client_fd);
    }
}
