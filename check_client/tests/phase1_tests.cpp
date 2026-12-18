#include "../structure/API/Database.h"
#include "../structure/API/ServerPort.h"
#include "../structure/FormalStructures/PrefixTree.h"
#include "../structure/FormalStructures/Stack.h"

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <system_error>
#include <sys/socket.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

#include <sqlite3.h>

#ifndef LOGWATCH_CHECK_CLIENT_DIR
#define LOGWATCH_CHECK_CLIENT_DIR "."
#endif
#ifndef LOGWATCH_TEST_OUTPUT_DIR
#define LOGWATCH_TEST_OUTPUT_DIR "."
#endif

namespace {
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template<typename Callable>
void require_throws(Callable action, const std::string& message) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(message);
}

std::filesystem::path create_temporary_directory(const std::string& prefix) {
    static std::atomic<std::uint64_t> next_id{0};
    const std::filesystem::path output_directory(LOGWATCH_TEST_OUTPUT_DIR);
    for (;;) {
        const auto directory = output_directory / (prefix + std::to_string(next_id.fetch_add(1)));
        std::error_code error;
        if (std::filesystem::create_directory(directory, error)) {
            return directory;
        }
        if (error && error != std::errc::file_exists) {
            throw std::filesystem::filesystem_error("Could not create temporary test directory", directory, error);
        }
    }
}

class TemporaryDirectory {
public:
    explicit TemporaryDirectory(const std::string& prefix) : path(create_temporary_directory(prefix)) {
    }

    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }

    const std::filesystem::path& get() const noexcept {
        return path;
    }

private:
    std::filesystem::path path;
};

std::filesystem::path temporary_database_path(const TemporaryDirectory& directory) {
    // AUTOINCREMENT assigns row IDs inside a database; it cannot make the database file itself unique.
    return directory.get() / "test.db";
}

std::string shell_quote(const std::string& value) {
    std::string quoted = "'";
    for (char character : value) {
        if (character == '\'') {
            quoted += "'\\''";
        } else {
            quoted += character;
        }
    }
    quoted += "'";
    return quoted;
}

void execute_sql(sqlite3* database, const char* sql) {
    char* error_message = nullptr;
    if (sqlite3_exec(database, sql, nullptr, nullptr, &error_message) != SQLITE_OK) {
        const std::string message = error_message == nullptr ? "SQLite test setup failed" : error_message;
        sqlite3_free(error_message);
        throw std::runtime_error(message);
    }
}

int query_integer(sqlite3* database, const char* sql) {
    sqlite3_stmt* statement = nullptr;
    if (sqlite3_prepare_v2(database, sql, -1, &statement, nullptr) != SQLITE_OK) {
        throw std::runtime_error(sqlite3_errmsg(database));
    }
    const int result = sqlite3_step(statement);
    if (result != SQLITE_ROW) {
        sqlite3_finalize(statement);
        throw std::runtime_error(sqlite3_errmsg(database));
    }
    const int value = sqlite3_column_int(statement, 0);
    sqlite3_finalize(statement);
    return value;
}

std::string query_text(sqlite3* database, const char* sql) {
    sqlite3_stmt* statement = nullptr;
    if (sqlite3_prepare_v2(database, sql, -1, &statement, nullptr) != SQLITE_OK) {
        throw std::runtime_error(sqlite3_errmsg(database));
    }
    const int result = sqlite3_step(statement);
    if (result != SQLITE_ROW) {
        sqlite3_finalize(statement);
        throw std::runtime_error(sqlite3_errmsg(database));
    }
    const auto* text = sqlite3_column_text(statement, 0);
    const std::string value = text == nullptr ? "" : reinterpret_cast<const char*>(text);
    sqlite3_finalize(statement);
    return value;
}

void test_stack_and_prefix_tree() {

    //teste auf stack overflow
    Stack stack(2);
    stack.push(Item("oldest"));
    stack.push(Item("middle"));
    stack.push(Item("newest"));
    require(stack.size() == 2, "Stack must retain its configured capacity");
    require(stack.get_top().get_data() == "newest", "Stack top must be the newest item");
    require(stack.pop().get_data() == "newest", "Stack pop must return the newest item");
    require(stack.pop().get_data() == "middle", "Stack overflow must discard the oldest item");
    require(stack.empty(), "Stack must report empty after all items are popped");
    require_throws([&stack] { stack.pop(); }, "Popping an empty stack must fail explicitly");

    PrefixTree tree;
    //test errnos
    tree.insert("error");
    tree.insert("failed");
    //trys search and starts with
    require(tree.search("error"), "Trie must find an inserted word");
    require(!tree.search("err"), "Trie exact search must reject a prefix as a whole word");
    require(tree.starts_with("err"), "Trie must find a stored prefix");
    require(!tree.starts_with("missing"), "Trie must reject an unknown prefix");
}

void test_database_schema_reads_and_writes() {
    TemporaryDirectory database_directory("logwatch-phase1-");
    const auto path = temporary_database_path(database_directory);
    sqlite3* raw_database = nullptr;
    if (sqlite3_open(path.string().c_str(), &raw_database) != SQLITE_OK) {
        throw std::runtime_error("Could not create SQLite test database");
    }
    try {
        execute_sql(raw_database,
            "CREATE TABLE database_deamon ("
            "id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, status TEXT NOT NULL, "
            "importance INTEGER NOT NULL, type TEXT NOT NULL, "
            "last_updated TIMESTAMP DEFAULT CURRENT_TIMESTAMP, version TEXT);");
        execute_sql(raw_database,
            "CREATE TABLE database_deamon_errors ("
            "id INTEGER PRIMARY KEY NOT NULL, error_messages TEXT NOT NULL, "
            "timestamp TIMESTAMP DEFAULT CURRENT_TIMESTAMP, "
            "FOREIGN KEY (id) REFERENCES database_deamon(id) ON DELETE CASCADE);");
        execute_sql(raw_database,
            "INSERT INTO database_deamon (name, status, importance, type) "
            "VALUES ('existing', 'running', 3, 'container');");
        sqlite3_close(raw_database);
        raw_database = nullptr;

        Database database(path.string(), "database_deamon");
        require(database.get_name_from_id("1") == "existing", "Database lookup must use the shared id/name schema");
        database.save_docker_name({"existing", "new", "new"});

        if (sqlite3_open(path.string().c_str(), &raw_database) != SQLITE_OK) {
            throw std::runtime_error("Could not reopen SQLite test database");
        }
        require(query_integer(raw_database, "SELECT COUNT(*) FROM database_deamon WHERE name = 'new'") == 1,
            "Container inserts must satisfy required columns and avoid duplicates");
        require(query_text(raw_database, "SELECT status FROM database_deamon WHERE name = 'existing'") == "running",
            "Existing container rows must not be overwritten");
        sqlite3_close(raw_database);
        raw_database = nullptr;

        database.save_error_entry("1", {{2, "quoted \"error\"\nline"}});
        if (sqlite3_open(path.string().c_str(), &raw_database) != SQLITE_OK) {
            throw std::runtime_error("Could not reopen SQLite test database");
        }
        const auto error_json = query_text(raw_database,
            "SELECT error_messages FROM database_deamon_errors WHERE id = 1");
        require(error_json.find("\\\"error\\\"") != std::string::npos &&
                error_json.find("\\n") != std::string::npos,
            "Error messages must be escaped as valid JSON in the shared error column");
        sqlite3_close(raw_database);
        raw_database = nullptr;

        database.save_error_entry("1", {});
        if (sqlite3_open(path.string().c_str(), &raw_database) != SQLITE_OK) {
            throw std::runtime_error("Could not reopen SQLite test database");
        }
        require(query_integer(raw_database, "SELECT COUNT(*) FROM database_deamon_errors") == 0,
            "An empty error set must clear the stored error row");
        sqlite3_close(raw_database);
        raw_database = nullptr;
        require_throws([&database] { database.save_error_entry("99", {{1, "orphan"}}); },
            "SQLite foreign-key failures must be surfaced");
    } catch (...) {
        if (raw_database != nullptr) {
            sqlite3_close(raw_database);
        }
        throw;
    }

    TemporaryDirectory missing_database_directory("logwatch-phase1-missing-");
    const auto missing_path = temporary_database_path(missing_database_directory);
    require_throws([&missing_path] { Database missing(missing_path.string(), "database_deamon"); },
        "A missing database must fail instead of creating an empty file");
    require(!std::filesystem::exists(missing_path), "Opening a missing checker database must not create it");
}

void test_socket_idle_and_startup_failure() {
    ServerPort server(0);
    //looks for right retuns on f-path
    require(server.get_port() > 0, "An ephemeral port must be assigned during socket startup");
    require_throws([&server] { ServerPort occupied(server.get_port()); },
        "An occupied socket port must fail startup");

    auto listener = std::async(std::launch::async, [&server] { server.Listener(); });
    const auto idle_result = listener.wait_for(std::chrono::milliseconds(100));
    if (idle_result != std::future_status::timeout) {
        listener.get();
        throw std::runtime_error("Idle checker listener must block instead of spinning or exiting");
    }

    // A small client peer is needed to exercise the server-side ServerPort listener.
    const int client = socket(AF_INET, SOCK_STREAM, 0);
    require(client != -1, "Could not create socket test client");
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<uint16_t>(server.get_port()));
    require(connect(client, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0,
        "Could not connect to checker test socket");
    constexpr char request[] = "{\"id\":7,\"type\":1}\n";
    require(send(client, request, sizeof(request) - 1, 0) == static_cast<ssize_t>(sizeof(request) - 1),
        "Could not send checker request");
    char response[128]{};
    const auto response_size = recv(client, response, sizeof(response), 0);
    close(client);
    listener.get();
    require(response_size > 0 && std::string(response, static_cast<std::size_t>(response_size)).find(
                "ERROR: checker request handling is not implemented yet") != std::string::npos,
        "Phase 1 checker must explicitly reject requests while processing is deferred");
}

void test_docker_command_failure_is_visible() {
    TemporaryDirectory temporary_directory("logwatch-fake-docker-");
    const auto& directory_path = temporary_directory.get();
    const auto fake_docker = directory_path / "docker";
    const auto error_output = directory_path / "stderr.txt";
    {
        // Put a fake Docker CLI first on PATH so this test does not need Docker installed or running.
        std::ofstream script(fake_docker);
        script << "#!/bin/sh\necho 'test docker failure' >&2\nexit 42\n";
    }
    if (chmod(fake_docker.string().c_str(), 0700) == -1) {
        throw std::runtime_error("Could not make fake Docker command executable");
    }

    const char* old_path_value = std::getenv("PATH");
    const bool had_old_path = old_path_value != nullptr;
    const std::string old_path = old_path_value == nullptr ? "" : old_path_value;
    if (setenv("PATH", (directory_path.string() + ":/usr/bin:/bin").c_str(), 1) == -1) {
        throw std::runtime_error("Could not configure test PATH");
    }

    const std::string container_name = "phase1-test-" + directory_path.filename().string();
    const auto log_file = std::filesystem::path(LOGWATCH_CHECK_CLIENT_DIR) / "get_logs" /
        ("logs_" + container_name + "_data.txt");
    const auto script = std::filesystem::path(LOGWATCH_CHECK_CLIENT_DIR) / "get_logs" / "get_logs.sh";
    const auto command = "/bin/bash " + shell_quote(script.string()) + " " + shell_quote(container_name) +
        " 1 2>" + shell_quote(error_output.string());
    const int status = std::system(command.c_str());
    const int restore_status = had_old_path ? setenv("PATH", old_path.c_str(), 1) : unsetenv("PATH");
    if (restore_status == -1) {
        throw std::runtime_error("Could not restore PATH after Docker test");
    }

    std::ifstream errors(error_output);
    const std::string message((std::istreambuf_iterator<char>(errors)), std::istreambuf_iterator<char>());
    // The wrapper must preserve the CLI failure, expose its message, and avoid a partial success log.
    require(status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 42,
        "Docker log command failures must preserve the Docker exit status");
    require(message.find("test docker failure") != std::string::npos &&
            message.find("Docker could not read logs") != std::string::npos,
        "Docker command errors must be visible to the caller");
    require(!std::filesystem::exists(log_file), "A failed Docker log command must not leave a success artifact");
}
}

int main() {
    try {
        test_stack_and_prefix_tree();
        test_database_schema_reads_and_writes();
        test_socket_idle_and_startup_failure();
        test_docker_command_failure_is_visible();
        std::cout << "Phase 1 C++ tests passed" << std::endl;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Phase 1 C++ test failure: " << error.what() << std::endl;
        return 1;
    }
}