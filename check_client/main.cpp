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

//FOrmat for TCP tunneling 
//1 - all messages
//2 - exe type via TCP
namespace {
struct ErrorAnalysis {
    std::unordered_map<int, std::string> messages;
    int return_code;
};

ErrorAnalysis analyze_logs(DockerSystem& docker);
void refresh_docker_inventory(Database& database);
}

// main bleibt außerhalb des anonymen Namespace, damit der Linker den Einstiegspunkt findet.
int main() {
    try {
        //server-setup
        std::cout << "Init | cpp-Server Deamon" << std::endl;
        ServerPort server(9876);
        //db-setup
        Database database(Database::configured_database_path(), "database_deamon");
        try {
            refresh_docker_inventory(database);
        } catch (const std::exception& error) {
            std::cerr << "[C++] Initial Docker inventory scan failed: " << error.what() << std::endl;
        }
        
        while (true) {
            //await request on tcp
            const int request_type = server.Listener();
            //'-1' = abbruchbedingung des Loops || Error
            if (request_type < 0) {
                continue;
            }

            try {
                //type 1 operation  -> speific docker eval
                if (request_type == 1) {
                    //prepare docker container in Question
                    const std::string id = server.get_buffer();
                    const std::string docker_name = database.get_name_from_id(id);
                    DockerSystem docker(docker_name);
                    docker.fill_stack_with_log();
                    //
                    ErrorAnalysis analysis = analyze_logs(docker);
                    database.save_error_entry(id, analysis.messages);
                    
                    server.respond(true, analysis.return_code);
                //type 2 operation -> get all docker in db
                } else if (request_type == 2) {
                    refresh_docker_inventory(database);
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

namespace {

void refresh_docker_inventory(Database& database) {
    std::vector<std::pair<std::string, std::string>> inventory;
    for (const auto& container : DockerSystem::get_container_inventory()) {
        inventory.emplace_back(container.name, container.status);
    }
    database.update_docker_inventory(std::move(inventory));
}

/*
Required -> TCP connection + get from log + post data to stack
Retruns: -> json hash map for tcp back to fastapi
Exe: ->  
*/

ErrorAnalysis analyze_logs(DockerSystem& docker) {
    //init the error detection
    ErrorDetector detector;

    //converting docker->stack to a formatable hashmap
    // => wir können das dann in der TCP request mitsenden ohne wird schwieriger das ganze zu convertieren
    std::vector<std::string> newest_first;
    Stack& log_stack = docker.get_stack();
    while (!log_stack.empty()) {
        std::string line = log_stack.pop().get_data();
        newest_first.push_back(std::move(line));
    }

    // Die jüngste Trefferzeile samt scoreabhängigem Kontext wird an den Server zurückgegeben.
    //eval 
    std::unordered_map<int, std::string> messages = detector.select_error_context(newest_first);
    const int return_code = messages.empty() ? 0 : 1;
    return {std::move(messages), return_code};
}
}