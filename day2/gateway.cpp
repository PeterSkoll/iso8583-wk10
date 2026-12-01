#include <iostream>
#include <string>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#include <poll.h>
#include <cstddef>
#include <thread>
#include <exception>

#include "logger.hpp"

struct Endpoint {
    std::string ip;
    int port;
};

bool parse_endpoint(const std::string& input, Endpoint& endpoint) {

    size_t separator = input.find(':');

    if (separator == std::string::npos) {
        return false;
    }

    std::string ip = input.substr(0, separator);
    std::string port_text = input.substr(separator + 1);

    // Validate IPv4 address
    in_addr address{};

    if (inet_pton(AF_INET, ip.c_str(), &address) != 1) {
        return false;
    }

    // Validate port format
    if (port_text.empty() ||
        port_text.find_first_not_of("0123456789")
            != std::string::npos) {
        return false;
    }

    // Validate port range
    int port;

    try {
        port = std::stoi(port_text);
    } catch (...) {
        return false;
    }

    if (port < 1 || port > 65535) {
        return false;
    }

    endpoint.ip = ip;
    endpoint.port = port;

    return true;
}


int create_listener(const Endpoint& endpoint) {

    // Create TCP socket
    int listener = socket(AF_INET, SOCK_STREAM, 0);

    if (listener < 0) {
        Logger::log("ERROR", std::string("socket failed: ") +
                    std::strerror(errno));
        return -1;
    }

    // Allow address reuse
    int reuse = 1;

    if (setsockopt(listener, SOL_SOCKET, SO_REUSEADDR,
                   &reuse, sizeof(reuse)) < 0) {
        Logger::log("ERROR", std::string("setsockopt failed: ") +
                    std::strerror(errno));
        close(listener);
        return -1;
    }

    // Configure local address
    sockaddr_in address{};

    address.sin_family = AF_INET;
    address.sin_port = htons(endpoint.port);

    inet_pton(AF_INET, endpoint.ip.c_str(),
              &address.sin_addr);

    // Bind socket to local endpoint
    if (bind(listener,
             reinterpret_cast<sockaddr*>(&address),
             sizeof(address)) < 0) {

        Logger::log("ERROR", std::string("bind failed: ") +
                    std::strerror(errno));

        close(listener);
        return -1;
    }

    // Start listening for connections
    if (listen(listener, SOMAXCONN) < 0) {

        Logger::log("ERROR", std::string("listen failed: ") +
                    std::strerror(errno));

        close(listener);
        return -1;
    }

    return listener;
}


int connect_authorizer(const Endpoint& endpoint) {

    // Create upstream TCP socket
    int upstream = socket(AF_INET, SOCK_STREAM, 0);

    if (upstream < 0) {
        Logger::log("ERROR", std::string("socket failed: ") +
                    std::strerror(errno));
        return -1;
    }

    // Configure authorizer address
    sockaddr_in address{};

    address.sin_family = AF_INET;
    address.sin_port = htons(endpoint.port);

    inet_pton(AF_INET, endpoint.ip.c_str(),
              &address.sin_addr);

    // Connect to authorizer
    if (connect(upstream,
                reinterpret_cast<sockaddr*>(&address),
                sizeof(address)) < 0) {

        Logger::log("ERROR",
                    std::string("Authorizer connection failed: ") +
                    std::strerror(errno));

        close(upstream);
        return -1;
    }

    Logger::log("INFO", "Connected to authorizer");

    return upstream;
}


bool send_all(int socket_fd,
              const char* buffer,
              size_t length) {

    size_t total_sent = 0;

    while (total_sent < length) {

        ssize_t sent = send(
            socket_fd,
            buffer + total_sent,
            length - total_sent,
            MSG_NOSIGNAL
        );

        if (sent < 0 && errno == EINTR) {
            continue;
        }

        if (sent <= 0) {
            return false;
        }

        total_sent += static_cast<size_t>(sent);
    }

    return true;
}


void forward_session(int client, int upstream) {

    pollfd sockets[2]{};

    sockets[0].fd = client;
    sockets[0].events = POLLIN;

    sockets[1].fd = upstream;
    sockets[1].events = POLLIN;

    char buffer[4096];

    while (true) {

        int ready = poll(sockets, 2, -1);

        if (ready < 0) {

            if (errno == EINTR) {
                continue;
            }

            Logger::log("ERROR",
                        std::string("poll failed: ") +
                        std::strerror(errno));

            return;
        }

        for (int i = 0; i < 2; ++i) {

            if (sockets[i].revents & (POLLERR | POLLNVAL)) {

                Logger::log("ERROR", "Socket error");
                return;
            }

            if (sockets[i].revents & (POLLIN | POLLHUP)) {

                int source = sockets[i].fd;
                int destination = sockets[1 - i].fd;

                ssize_t received = recv(
                    source,
                    buffer,
                    sizeof(buffer),
                    0
                );

                if (received == 0) {

                    Logger::log("INFO", "Peer disconnected");
                    return;
                }

                if (received < 0) {

                    if (errno == EINTR) {
                        continue;
                    }

                    Logger::log("ERROR",
                                std::string("recv failed: ") +
                                std::strerror(errno));

                    return;
                }

                if (!send_all(
                        destination,
                        buffer,
                        static_cast<size_t>(received))) {

                    Logger::log("ERROR", "Forwarding failed");
                    return;
                }

                std::string direction =
                    (i == 0)
                    ? "Client -> Authorizer"
                    : "Authorizer -> Client";

                Logger::log(
                    "INFO",
                    direction + ": " +
                    std::to_string(received) +
                    " bytes forwarded"
                );
            }
        }
    }
}


void handle_client(int client, Endpoint authorizer_endpoint) {

    Logger::log("INFO", "Worker thread started");

    int upstream = connect_authorizer(authorizer_endpoint);

    if (upstream < 0) {

        close(client);

        Logger::log("ERROR", "Session could not be established");

        return;
    }

    Logger::log("INFO", "Both TCP connections established");

    forward_session(client, upstream);

    close(upstream);
    close(client);

    Logger::log("INFO", "Session closed");
}


int main(int argc, char* argv[]) {

    if (argc != 3) {
        std::cerr << "Usage: ./gateway <listen_ip:port> "
                  << "<authorizer_ip:port>\n";
        return 1;
    }

    Endpoint listen_endpoint;
    Endpoint authorizer_endpoint;

    if (!parse_endpoint(argv[1], listen_endpoint)) {
        Logger::log("ERROR", "Invalid listen endpoint");
        return 1;
    }

    if (!parse_endpoint(argv[2], authorizer_endpoint)) {
        Logger::log("ERROR", "Invalid authorizer endpoint");
        return 1;
    }

    Logger::log("INFO", "Gateway starting");

    Logger::log("INFO", "Listen endpoint: " +
                listen_endpoint.ip + ":" +
                std::to_string(listen_endpoint.port));

    Logger::log("INFO", "Authorizer endpoint: " +
                authorizer_endpoint.ip + ":" +
                std::to_string(authorizer_endpoint.port));

    
    int listener = create_listener(listen_endpoint);

    if (listener < 0) {
        return 1;
    }

    Logger::log("INFO", "Listening for client connections");

    while (true) {

        int client = accept(listener, nullptr, nullptr);

        if (client < 0) {

            if (errno == EINTR) {
                continue;
            }

            Logger::log("ERROR",
                        std::string("accept failed: ") +
                        std::strerror(errno));

            break;
        }

        
       
        Logger::log("INFO", "Client connected");

        try {

            std::thread worker(
                handle_client,
                client,
                authorizer_endpoint
            );

            worker.detach();

        } catch (const std::exception& e) {

            Logger::log(
                "ERROR",
                std::string("Thread creation failed: ") + e.what()
            );

            close(client);
        }


    }

    close(listener);

    return 1;

}
