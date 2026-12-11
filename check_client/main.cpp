//external
#include <algorithm>
#include <iostream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
//internal
#include "structure/API/Database.h"
#include "structure/logic/ErrorDetector.h"
#include "structure/logic/DockerSystem.h"
#include "structure/FormalStructures/Stack.h"
#include "structure/FormalStructures/Item.h"
#include "structure/API/ServerPort.h"

namespace {
struct ErrorAnalysis {
    std::unordered_map<int, std::string> messages;
    int return_code;
};

ErrorAnalysis analyze_logs(DockerSystem& docker) {
    ErrorDetector detector;
    std::vector<std::string> newest_first;
    Stack& log_stack = docker.get_stack();
    while (!log_stack.empty()) {
        std::string line = log_stack.pop().get_data();
        detector.detect_string(line);
        newest_first.push_back(std::move(line));
    }

    const float probability = detector.get_probability();
    std::size_t message_count = 0;
    if (probability >= 0.8F) {
        message_count = 10;
    } else if (probability >= 0.5F) {
        message_count = 5;
    } else if (probability >= 0.3F) {
        message_count = 3;
    }

    message_count = std::min(message_count, newest_first.size());
    std::unordered_map<int, std::string> messages;
    for (std::size_t index = 0; index < message_count; ++index) {
        messages.emplace(static_cast<int>(index + 1), newest_first[index]);
    }
    return {std::move(messages), message_count == 0 ? 0 : 1};
}
}

int main() {
    try {
        std::cout << "Init | cpp-Server Deamon" << std::endl;
        ServerPort server(9876);
        Database database(Database::configured_database_path(), "database_deamon");
        while (true) {
            const int request_type = server.Listener();
            if (request_type < 0) {
                continue;
            }

            try {
                if (request_type == 1) {
                    const std::string id = server.get_buffer();
                    const std::string docker_name = database.get_name_from_id(id);
                    DockerSystem docker(docker_name);
                    docker.fill_stack_with_log();
                    ErrorAnalysis analysis = analyze_logs(docker);
                    database.save_error_entry(id, analysis.messages);
                    server.respond(true, analysis.return_code);
                } else if (request_type == 2) {
                    database.save_docker_name(DockerSystem::get_container_names());
                    server.respond(true, 0);
                }
            } catch (const std::exception& error) {
                std::cerr << "[C++] Request failed: " << error.what() << std::endl;
                server.respond(false, 0, error.what());
            }
        }
    } catch (const std::exception& error) {
        std::cerr << "[C++] Fatal error: " << error.what() << std::endl;
        return 1;
    }
}
