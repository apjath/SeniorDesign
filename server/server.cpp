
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
                complete = true;
            }
        }
        close(client_fd);
    }
}

