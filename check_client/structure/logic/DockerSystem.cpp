//
// Created by Admin on 12.11.2026.
//

#include "DockerSystem.h"

#include <cerrno>
#include <stdexcept>
#include <string>
#include <system_error>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
struct CommandResult {
    int status;
    std::string output;
};

CommandResult run_command(const std::vector<std::string>& arguments) {
    if (arguments.empty()) {
        throw std::invalid_argument("Cannot run an empty command");
    }

    std::vector<char*> raw_arguments;
    raw_arguments.reserve(arguments.size() + 1);
    for (const auto& argument : arguments) {
        raw_arguments.push_back(const_cast<char*>(argument.c_str()));
    }
    raw_arguments.push_back(nullptr);

    int output_pipe[2];
    if (pipe(output_pipe) != 0) {
        throw std::system_error(errno, std::generic_category(), "Could not create Docker output pipe");
    }

    const pid_t child = fork();
    if (child < 0) {
        const int error = errno;
        close(output_pipe[0]);
        close(output_pipe[1]);
        throw std::system_error(error, std::generic_category(), "Could not start Docker command");
    }
    if (child == 0) {
        close(output_pipe[0]);
        if (dup2(output_pipe[1], STDOUT_FILENO) < 0 || dup2(output_pipe[1], STDERR_FILENO) < 0) {
            _exit(126);
        }
        close(output_pipe[1]);
        execvp(raw_arguments[0], raw_arguments.data());
        _exit(errno == ENOENT ? 127 : 126);
    }

    close(output_pipe[1]);
    std::string output;
    char buffer[4096];
    ssize_t bytes_read = 0;
    int read_error = 0;
    while (true) {
        bytes_read = read(output_pipe[0], buffer, sizeof(buffer));
        if (bytes_read > 0) {
            output.append(buffer, static_cast<std::size_t>(bytes_read));
            continue;
        }
        if (bytes_read < 0 && errno == EINTR) {
            continue;
        }
        if (bytes_read < 0) {
            read_error = errno;
        }
        break;
    }
    close(output_pipe[0]);

    int child_status = 0;
    while (waitpid(child, &child_status, 0) < 0) {
        if (errno != EINTR) {
            throw std::system_error(errno, std::generic_category(), "Could not wait for Docker command");
        }
    }
    if (read_error != 0) {
        throw std::system_error(read_error, std::generic_category(), "Could not read Docker command output");
    }

    int status = 0;
    if (WIFEXITED(child_status)) {
        status = WEXITSTATUS(child_status);
    } else if (WIFSIGNALED(child_status)) {
        status = 128 + WTERMSIG(child_status);
    }
    return {status, std::move(output)};
}

std::vector<std::string> split_lines(const std::string& output) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start < output.size()) {
        const std::size_t end = output.find('\n', start);
        std::string line = output.substr(start, end == std::string::npos ? end : end - start);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!line.empty()) {
            lines.push_back(std::move(line));
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return lines;
}

void require_success(const CommandResult& result, const std::string& action) {
    if (result.status != 0) {
        throw std::runtime_error(action + " failed with exit status " + std::to_string(result.status) +
                                 (result.output.empty() ? "" : ": " + result.output));
    }
}
}

DockerSystem::DockerSystem(std::string docker_name) : docker_name(std::move(docker_name)), stack(10) {
    if (this->docker_name.empty()) {
        throw std::invalid_argument("Docker container name cannot be empty");
    }
}

void DockerSystem::fill_stack_with_log() {
    const CommandResult result = run_command({"docker", "logs", "--tail", "10", docker_name});
    require_success(result, "Docker logs for " + docker_name);
    stack = Stack(10);
    for (const auto& line : split_lines(result.output)) {
        stack.push(Item(line));
    }
}

void DockerSystem::crop_stack(int max) {
    if (max < 0) {
        throw std::invalid_argument("Maximum Docker log count cannot be negative");
    }
    stack.set_max_size(max);
}

std::vector<DockerContainerInfo> DockerSystem::get_container_inventory() {
    const CommandResult result = run_command({"docker", "ps", "-a", "--format", "{{.Names}}|{{.State}}"});
    require_success(result, "Docker container listing");
    std::vector<DockerContainerInfo> containers;
    for (const auto& line : split_lines(result.output)) {
        const std::size_t separator = line.find('|');
        if (separator == std::string::npos || separator == 0 || separator + 1 == line.size()) {
            throw std::runtime_error("Docker returned an invalid container inventory row");
        }
        containers.push_back({line.substr(0, separator), line.substr(separator + 1)});
    }
    return containers;
}

std::vector<std::string> DockerSystem::get_container_names() {
    std::vector<std::string> names;
    for (const auto& container : get_container_inventory()) {
        names.push_back(container.name);
    }
    return names;
}


//getter && setter
std::string DockerSystem::get_docker_name() {
    return this->docker_name;
}
Stack& DockerSystem::get_stack() {
    return stack;
}

const Stack& DockerSystem::get_stack() const {
    return stack;
}