// Created by Admin on 09.11.2026.

#include "ServerPort.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cctype>
#include <cstring>
#include <limits>
#include <regex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace {
constexpr std::size_t max_request_size = 4096;

std::string escape_json(const std::string& value) {
    std::string escaped;
    for (char character : value) {
        switch (character) {
            case '"': escaped += "\\\""; break;
            case '\\': escaped += "\\\\"; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default:
                if (static_cast<unsigned char>(character) < 0x20) {
                    escaped += ' ';
                } else {
                    escaped += character;
                }
        }
    }
    return escaped;
}
}

ServerPort::ServerPort(int port) : socket_fd(-1), client_fd(-1), port(port), request_type(0) {
    if (port < 0 || port > std::numeric_limits<uint16_t>::max()) {
        throw std::invalid_argument("TCP port must be between 0 and 65535");
    }

    socket_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_fd < 0) {
        throw std::system_error(errno, std::generic_category(), "Could not create TCP server socket");
    }

    int reuse_address = 1;
    if (setsockopt(socket_fd, SOL_SOCKET, SO_REUSEADDR, &reuse_address, sizeof(reuse_address)) < 0) {
        const int error = errno;
        close(socket_fd);
        socket_fd = -1;
        throw std::system_error(error, std::generic_category(), "Could not configure TCP server socket");
    }

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<uint16_t>(port));
    if (bind(socket_fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0 || listen(socket_fd, 16) < 0) {
        const int error = errno;
        close(socket_fd);
        socket_fd = -1;
        throw std::system_error(error, std::generic_category(), "Could not bind or listen on TCP port");
    }

    socklen_t address_size = sizeof(address);
    if (getsockname(socket_fd, reinterpret_cast<sockaddr*>(&address), &address_size) < 0) {
        const int error = errno;
        close(socket_fd);
        socket_fd = -1;
        throw std::system_error(error, std::generic_category(), "Could not determine bound TCP port");
    }
    this->port = ntohs(address.sin_port);
}

int ServerPort::Listener() {
    buffer.clear();
    request_type = 0;
    do {
        client_fd = accept(socket_fd, nullptr, nullptr);
    } while (client_fd < 0 && errno == EINTR);
    if (client_fd < 0) {
        throw std::system_error(errno, std::generic_category(), "Could not accept TCP connection");
    }
    const timeval receive_timeout{10, 0};
    setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &receive_timeout, sizeof(receive_timeout));

    std::string raw;
    bool line_complete = false;
    while (!line_complete) {
        char input[1024];
        const ssize_t received = recv(client_fd, input, sizeof(input), 0);
        if (received < 0) {
            if (errno == EINTR) {
                continue;
            }
            respond(false, 0, "Could not read request");
            return -1;
        }
        if (received == 0) {
            break;
        }
        for (ssize_t index = 0; index < received; ++index) {
            if (input[index] == '\n') {
                line_complete = true;
                for (ssize_t trailing = index + 1; trailing < received; ++trailing) {
                    if (!std::isspace(static_cast<unsigned char>(input[trailing]))) {
                        respond(false, 0, "Only one JSON request is allowed per connection");
                        return -1;
                    }
                }
                break;
            }
            raw.push_back(input[index]);
            if (raw.size() > max_request_size) {
                respond(false, 0, "Request is too large");
                return -1;
            }
        }
    }

    if (!raw.empty() && raw.back() == '\r') {
        raw.pop_back();
    }
    static const std::regex request_pattern(
        R"request(^\s*\{\s*"id"\s*:\s*(?:"([0-9]+)"|([0-9]+))\s*,\s*"type"\s*:\s*([0-9]+)\s*\}\s*$)request");
    std::smatch match;
    if (!std::regex_match(raw, match, request_pattern)) {
        respond(false, 0, "Invalid JSON request; expected numeric id and type fields");
        return -1;
    }

    buffer = match[1].matched ? match[1].str() : match[2].str();
    try {
        const long long id = std::stoll(buffer);
        request_type = std::stoi(match[3].str());
        if ((request_type != 1 && request_type != 2) || (request_type == 1 && id <= 0) ||
            (request_type == 2 && id != 0)) {
            respond(false, 0, "Unsupported request type or id");
            return -1;
        }
    } catch (const std::exception&) {
        respond(false, 0, "Request id or type is out of range");
        return -1;
    }
    return request_type;
}

void ServerPort::respond(bool success, int return_code, const std::string& error) {
    if (client_fd < 0) {
        return;
    }

    std::string response = "{\"ok\":" + std::string(success ? "true" : "false") + ",\"id\":";
    if (buffer.empty()) {
        response += "null,\"type\":null";
    } else {
        response += buffer + ",\"type\":" + std::to_string(request_type);
    }
    if (success) {
        response += ",\"return_code\":" + std::to_string(return_code);
    } else {
        response += ",\"error\":\"" + escape_json(error) + "\"";
    }
    response += "}\n";

    std::size_t sent = 0;
    while (sent < response.size()) {
        const ssize_t result = send(client_fd, response.data() + sent, response.size() - sent, MSG_NOSIGNAL);
        if (result < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (result == 0) {
            break;
        }
        sent += static_cast<std::size_t>(result);
    }
    close(client_fd);
    client_fd = -1;
}

ServerPort::~ServerPort() {
    if (client_fd >= 0) {
        close(client_fd);
    }
    if (socket_fd >= 0) {
        close(socket_fd);
    }
}

const std::string& ServerPort::get_buffer() const {
    return buffer;
}

int ServerPort::get_port() const {
    return port;
}
