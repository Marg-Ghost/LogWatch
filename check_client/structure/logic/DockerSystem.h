//
// Created by Admin on 12.11.2026.
//

#ifndef AWS_HACKATHAN_DOCKERSYSTEM_H
#define AWS_HACKATHAN_DOCKERSYSTEM_H

#include "../FormalStructures/Stack.h"

#include <string>
#include <vector>

struct DockerContainerInfo {
    std::string name;
    std::string status;
};

class DockerSystem {
private:
    std::string docker_name;
    Stack stack;
public:
    explicit DockerSystem(std::string docker_name);

    void fill_stack_with_log();
    void crop_stack(int max);
    static std::vector<DockerContainerInfo> get_container_inventory();
    static std::vector<std::string> get_container_names();

    //getter && setter
    std::string get_docker_name();
    Stack& get_stack();
    const Stack& get_stack() const;
};



#endif //AWS_HACKATHAN_DOCKERSYSTEM_H
