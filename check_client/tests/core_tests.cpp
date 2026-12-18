#include "../structure/API/Database.h"
#include "../structure/API/ServerPort.h"
#include "../structure/FormalStructures/PrefixTree.h"
#include "../structure/FormalStructures/Stack.h"
#include "../structure/logic/DockerSystem.h"
#include "../structure/logic/ErrorDetector.h"

#include <sqlite3.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <exception>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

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

class TemporaryDirectory {
public:
    TemporaryDirectory() {
        static std::atomic<unsigned int> next_id{0};
        path = std::filesystem::temp_directory_path() /
            ("logwatch-core-tests-" + std::to_string(next_id.fetch_add(1)));
        while (!std::filesystem::create_directory(path)) {
            path = std::filesystem::temp_directory_path() /
                ("logwatch-core-tests-" + std::to_string(next_id.fetch_add(1)));
        }
    }

    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }

    std::filesystem::path file(const std::string& name) const {
        return path / name;
    }

private:
    std::filesystem::path path;
};

class PathOverride {
public:
    explicit PathOverride(const std::filesystem::path& directory) {
        const char* existing = std::getenv("PATH");
        previous = existing == nullptr ? "" : existing;
        if (setenv("PATH", (directory.string() + ":" + previous).c_str(), 1) != 0) {
            throw std::runtime_error("Could not set PATH for mock Docker command");
        }
    }

    ~PathOverride() {
        setenv("PATH", previous.c_str(), 1);
    }

private:
    std::string previous;
};

void execute_sql(sqlite3* database, const char* sql) {
    char* error_message = nullptr;
    if (sqlite3_exec(database, sql, nullptr, nullptr, &error_message) != SQLITE_OK) {
        const std::string message = error_message == nullptr ? sqlite3_errmsg(database) : error_message;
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
    if (sqlite3_step(statement) != SQLITE_ROW) {
        sqlite3_finalize(statement);
        throw std::runtime_error(sqlite3_errmsg(database));
    }
    const auto* text = sqlite3_column_text(statement, 0);
    const std::string value = text == nullptr ? "" : reinterpret_cast<const char*>(text);
    sqlite3_finalize(statement);
    return value;
}

void create_schema(const std::filesystem::path& path) {
    sqlite3* database = nullptr;
    if (sqlite3_open(path.string().c_str(), &database) != SQLITE_OK) {
        throw std::runtime_error("Could not create SQLite test database");
    }
    try {
        execute_sql(database,
            "CREATE TABLE database_deamon ("
            "id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, status TEXT NOT NULL, "
            "importance INTEGER NOT NULL, type TEXT NOT NULL, "
            "last_updated TIMESTAMP DEFAULT CURRENT_TIMESTAMP, version TEXT);");
        execute_sql(database,
            "CREATE TABLE database_deamon_errors ("
            "id INTEGER PRIMARY KEY NOT NULL, error_messages TEXT NOT NULL, "
            "timestamp TIMESTAMP DEFAULT CURRENT_TIMESTAMP, "
            "FOREIGN KEY (id) REFERENCES database_deamon(id) ON DELETE CASCADE);");
        execute_sql(database,
            "INSERT INTO database_deamon (name, status, importance, type) "
            "VALUES ('existing', 'running', 3, 'container');");
    } catch (...) {
        sqlite3_close(database);
        throw;
    }
    sqlite3_close(database);
}

void test_stack_and_prefix_tree() {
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
    tree.insert("error");
    tree.insert("failed");
    require(tree.search("error"), "Trie must find an inserted word");
    require(!tree.search("err"), "Trie exact search must reject a prefix as a whole word");
    require(tree.starts_with("err"), "Trie must find a stored prefix");
    require(!tree.starts_with("missing"), "Trie must reject an unknown prefix");

    PrefixTree reversed_tree;
    reversed_tree.insert("rorre");
    require(reversed_tree.has_word_prefix("rorreehcac"),
            "A reversed trie must find a complete keyword at the start of a reversed compound word");
    require(!reversed_tree.has_word_prefix("sselrorre"),
            "A reversed trie must reject a keyword that is not a suffix of the original word");
}

void test_database_reads_writes_and_failures() {
    TemporaryDirectory directory;
    const auto path = directory.file("Docker.db");
    create_schema(path);

    Database database(path.string(), "database_deamon");
    require(database.get_name_from_id("1") == "existing", "Container lookup must return its saved name");
    require_throws([&database] { database.get_name_from_id("not-an-id"); }, "Invalid ids must be rejected");
    database.save_docker_name({"existing", "new", "new"});

    sqlite3* raw_database = nullptr;
    if (sqlite3_open(path.string().c_str(), &raw_database) != SQLITE_OK) {
        throw std::runtime_error("Could not reopen SQLite test database");
    }
    require(query_integer(raw_database, "SELECT COUNT(*) FROM database_deamon WHERE name = 'new'") == 1,
            "Repeated inventory names must not create duplicates");
    require(query_text(raw_database, "SELECT status FROM database_deamon WHERE name = 'existing'") == "running",
            "Existing container metadata must not be overwritten");
    sqlite3_close(raw_database);

    sqlite3_open(path.string().c_str(), &raw_database);
    execute_sql(raw_database,
        "INSERT INTO database_deamon (name, status, importance, type) VALUES ('service-record', 'running', 7, 'service');");
    sqlite3_close(raw_database);
    database.save_error_entry("2", {{1, "stale container error"}});

    database.update_docker_inventory({{"existing", "exited"}, {"active", "running"}});
    sqlite3_open(path.string().c_str(), &raw_database);
    require(query_integer(raw_database, "SELECT COUNT(*) FROM database_deamon") == 3,
            "Inventory refresh must retain the current containers and non-container records");
    require(query_text(raw_database, "SELECT status FROM database_deamon WHERE name = 'existing'") == "exited",
            "Inventory refresh must update the state of existing containers");
    require(query_text(raw_database, "SELECT status FROM database_deamon WHERE name = 'active'") == "running",
            "Inventory refresh must add new containers with their current state");
    require(query_integer(raw_database, "SELECT COUNT(*) FROM database_deamon WHERE name = 'new'") == 0,
            "Inventory refresh must delete container rows absent from Docker");
    require(query_integer(raw_database, "SELECT COUNT(*) FROM database_deamon_errors WHERE id = 2") == 0,
            "Deleting a container must cascade to its stored errors");
    require(query_integer(raw_database, "SELECT COUNT(*) FROM database_deamon WHERE name = 'service-record'") == 1,
            "Inventory refresh must not delete records that are not containers");
    require(query_integer(raw_database, "SELECT importance FROM database_deamon WHERE name = 'existing'") == 3,
            "Inventory refresh must preserve existing container metadata");
    sqlite3_close(raw_database);

    require_throws([&database] {
        database.update_docker_inventory({{"existing", "paused"}, {"", "running"}});
    }, "Invalid inventory must fail without committing partial changes");
    sqlite3_open(path.string().c_str(), &raw_database);
    require(query_text(raw_database, "SELECT status FROM database_deamon WHERE name = 'existing'") == "exited",
            "A failed inventory refresh must roll back status changes");
    require(query_integer(raw_database, "SELECT COUNT(*) FROM database_deamon WHERE name = 'active'") == 1,
            "A failed inventory refresh must not delete or add rows");
    sqlite3_close(raw_database);

    database.save_error_entry("1", {{2, "quoted \"error\"\nline"}});
    sqlite3_open(path.string().c_str(), &raw_database);
    const auto error_json = query_text(raw_database,
        "SELECT error_messages FROM database_deamon_errors WHERE id = 1");
    require(error_json.find("\\\"error\\\"") != std::string::npos && error_json.find("\\n") != std::string::npos,
            "Error messages must be escaped as JSON in the shared error column");
    sqlite3_close(raw_database);

    database.save_error_entry("1", {});
    sqlite3_open(path.string().c_str(), &raw_database);
    require(query_integer(raw_database, "SELECT COUNT(*) FROM database_deamon_errors") == 0,
            "An empty error set must clear the stored error row");
    sqlite3_close(raw_database);
    require_throws([&database] { database.save_error_entry("99", {{1, "orphan"}}); },
                   "Foreign-key failures must be surfaced");

    database.update_docker_inventory({});
    sqlite3_open(path.string().c_str(), &raw_database);
    require(query_integer(raw_database, "SELECT COUNT(*) FROM database_deamon WHERE type = 'container'") == 0,
            "A successful empty inventory must remove all container records");
    require(query_integer(raw_database, "SELECT COUNT(*) FROM database_deamon WHERE name = 'service-record'") == 1,
            "An empty inventory must preserve non-container records");
    sqlite3_close(raw_database);

    const auto missing_path = directory.file("missing.db");
    require_throws([&missing_path] { Database missing(missing_path.string(), "database_deamon"); },
                   "A missing database must fail instead of creating an empty file");
    require(!std::filesystem::exists(missing_path), "Opening a missing database must not create it");
}

void test_error_detector_handles_empty_and_multiple_messages() {
    ErrorDetector clean_detector;
    require(clean_detector.detect_string("") == 0, "An empty log line must not be classified as an error");
    require(clean_detector.get_probability() == 0.0F, "An empty log line must have zero error probability");

    ErrorDetector detector;
    require(detector.detect_string("critical connectionrefused unhealthy") == 1,
            "Known keywords must be detected case-insensitively");
    require(detector.get_probability() > 0.0F, "Detected keywords must increase error probability");
    require(detector.detect_string("FATAL ERROR TimeoutError OOMKilled SIGSEGV SIGKILL SIGABRT") == 2,
            "Multiple messages must accumulate to the maximum error score");
    require(detector.get_probability() == 1.0F, "The maximum score must be capped at one");

    ErrorDetector suffix_detector;
    suffix_detector.detect_string("CacheERROR");
    require(suffix_detector.get_probability() > 0.0F,
            "Known error suffixes must be detected in compound words");
    ErrorDetector two_keyword_detector;
    two_keyword_detector.detect_string("ERROR FATAL");
    require(suffix_detector.get_probability() < two_keyword_detector.get_probability(),
            "An exact match must not be counted again as a suffix match");

    ErrorDetector unrelated_detector;
    unrelated_detector.detect_string("Errorless");
    require(unrelated_detector.get_probability() == 0.0F,
            "Known error suffixes must not match when they are only word prefixes");
}

std::vector<std::string> make_error_logs(std::size_t match_count, std::size_t line_count = 20) {
    std::vector<std::string> lines;
    lines.reserve(line_count);
    for (std::size_t index = 0; index < line_count; ++index) {
        lines.push_back("clean-" + std::to_string(index));
    }
    for (std::size_t index = 0; index < match_count; ++index) {
        lines[7 + index] = "ERROR line-" + std::to_string(7 + index);
    }
    return lines;
}

void test_error_context_uses_recent_match_and_score_window() {
    ErrorDetector no_error_detector;
    require(no_error_detector.select_error_context({"healthy", "still healthy"}).empty(),
            "Logs without error matches must produce no error context");

    ErrorDetector low_score_detector;
    const auto low_score_context = low_score_detector.select_error_context(
        {"ERROR newest", "clean middle", "FATAL older"});
    require(low_score_context.size() == 1 && low_score_context.at(1) == "ERROR newest",
            "A low score must still send only the most recent matching line");

    ErrorDetector six_match_detector;
    const auto six_match_context = six_match_detector.select_error_context(make_error_logs(6));
    require(six_match_context.size() == 5 && six_match_context.at(1) == "clean-5" &&
            six_match_context.at(3) == "ERROR line-7" && six_match_context.at(5) == "ERROR line-9",
            "Six matches must include two neighboring lines on each side of the latest match");

    ErrorDetector seven_match_detector;
    const auto seven_match_context = seven_match_detector.select_error_context(make_error_logs(7));
    require(seven_match_context.size() == 7 && seven_match_context.at(1) == "clean-4" &&
            seven_match_context.at(4) == "ERROR line-7" && seven_match_context.at(7) == "ERROR line-10",
            "Seven matches must include three neighboring lines on each side of the latest match");

    ErrorDetector eight_match_detector;
    const auto eight_match_context = eight_match_detector.select_error_context(make_error_logs(8));
    require(eight_match_context.size() == 11 && eight_match_context.at(1) == "clean-2" &&
            eight_match_context.at(6) == "ERROR line-7" && eight_match_context.at(11) == "ERROR line-12",
            "Eight or more matches must include five neighboring lines on each side of the latest match");

    std::vector<std::string> newest_edge_logs(6, "newest-edge-clean");
    newest_edge_logs[0] = "ERROR ERROR ERROR ERROR ERROR ERROR";
    ErrorDetector newest_edge_detector;
    const auto newest_edge_context = newest_edge_detector.select_error_context(newest_edge_logs);
    require(newest_edge_context.size() == 3 && newest_edge_context.at(1) == newest_edge_logs[0] &&
            newest_edge_context.at(3) == newest_edge_logs[2],
            "Context at the newest log edge must be clamped to available lines");

    std::vector<std::string> oldest_edge_logs(6, "oldest-edge-clean");
    oldest_edge_logs[5] = "ERROR ERROR ERROR ERROR ERROR ERROR";
    ErrorDetector oldest_edge_detector;
    const auto oldest_edge_context = oldest_edge_detector.select_error_context(oldest_edge_logs);
    require(oldest_edge_context.size() == 3 && oldest_edge_context.at(1) == oldest_edge_logs[3] &&
            oldest_edge_context.at(3) == oldest_edge_logs[5],
            "Context at the oldest log edge must be clamped to available lines");
}

void create_mock_docker(const std::filesystem::path& directory) {
    const auto executable = directory / "docker";
    std::ofstream script(executable);
    script << "#!/bin/sh\n"
              "if [ \"$1\" = \"ps\" ]; then "
              "if [ \"$2\" != \"-a\" ]; then exit 18; fi; "
              "if [ \"$4\" = '{{.Names}}|{{.State}}' ]; then "
              "printf 'alpha|running\\nstopped-beta|exited\\n'; "
              "else printf 'alpha|running\\nstopped-beta|exited\\n'; fi; exit 0; fi\n"
              "if [ \"$4\" = \"broken\" ]; then printf 'mock docker failure\\n' >&2; exit 17; fi\n"
              "if [ \"$4\" = \"empty\" ]; then exit 0; fi\n"
              "printf 'CRITICAL ERROR FATAL Exception Traceback OOMKilled SIGSEGV SIGKILL\\n'\n"
              "printf 'ERROR ConnectionRefused Timeout\\n'\n";
    script.close();
    if (chmod(executable.c_str(), 0755) != 0) {
        throw std::runtime_error("Could not make mock Docker executable");
    }
}

void test_docker_system_uses_command_output_and_checks_failures() {
    TemporaryDirectory directory;
    create_mock_docker(directory.file("."));
    PathOverride path(directory.file("."));

    const auto inventory = DockerSystem::get_container_inventory();
    require(inventory.size() == 2 && inventory[0].name == "alpha" && inventory[0].status == "running" &&
            inventory[1].name == "stopped-beta" && inventory[1].status == "exited",
            "Docker inventory must include each container with its current state");
    require(DockerSystem::get_container_names() == std::vector<std::string>({"alpha", "stopped-beta"}),
            "Docker inventory must include stopped containers");

    DockerSystem docker("sample");
    docker.fill_stack_with_log();
    require(docker.get_stack().size() == 2, "Docker logs must populate the stack without intermediate files");
    require(docker.get_stack().pop().get_data() == "ERROR ConnectionRefused Timeout",
            "The stack top must contain the newest Docker log line");

    DockerSystem empty_docker("empty");
    empty_docker.fill_stack_with_log();
    require(empty_docker.get_stack().empty(), "An empty Docker log must leave the stack empty");

    const auto injection_marker = directory.file("shell-command-ran");
    DockerSystem unusual_name("sample; touch " + injection_marker.string());
    unusual_name.fill_stack_with_log();
    require(!std::filesystem::exists(injection_marker),
            "Container names must be passed as arguments instead of being interpreted by a shell");

    DockerSystem broken_docker("broken");
    require_throws([&broken_docker] { broken_docker.fill_stack_with_log(); },
                   "Docker command failures must be surfaced to the caller");
}

void test_docker_log_analysis_persists_to_temporary_database() {
    TemporaryDirectory directory;
    const auto database_path = directory.file("Docker.db");
    create_schema(database_path);

    const auto docker_directory = directory.file("mock-docker");
    std::filesystem::create_directory(docker_directory);
    create_mock_docker(docker_directory);
    PathOverride path(docker_directory);

    Database database(database_path.string(), "database_deamon");
    DockerSystem docker("sample");
    docker.fill_stack_with_log();
    std::vector<std::string> newest_first;
    while (!docker.get_stack().empty()) {
        std::string line = docker.get_stack().pop().get_data();
        newest_first.push_back(std::move(line));
    }
    ErrorDetector detector;
    std::unordered_map<int, std::string> errors = detector.select_error_context(newest_first);
    require(detector.get_probability() == 1.0F, "The full Docker log should reach the maximum error score");
    require(errors.size() == newest_first.size(), "High-score context must include all available log lines");
    database.save_error_entry("1", errors);

    sqlite3* raw_database = nullptr;
    if (sqlite3_open(database_path.string().c_str(), &raw_database) != SQLITE_OK) {
        throw std::runtime_error("Could not reopen integration test database");
    }
    const std::string stored_errors = query_text(raw_database,
        "SELECT error_messages FROM database_deamon_errors WHERE id = 1");
    sqlite3_close(raw_database);
    require(stored_errors.find("ERROR ConnectionRefused Timeout") != std::string::npos &&
            stored_errors.find("CRITICAL ERROR FATAL") != std::string::npos,
            "Detected Docker messages must be persisted in the shared SQLite schema");
}

std::string send_tcp_request(int port, const std::string& payload) {
    const int client = socket(AF_INET, SOCK_STREAM, 0);
    if (client < 0) {
        throw std::runtime_error("Could not create TCP test socket");
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<uint16_t>(port));
    if (connect(client, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        close(client);
        throw std::runtime_error("Could not connect to TCP test server");
    }
    if (send(client, payload.data(), payload.size(), 0) < 0) {
        close(client);
        throw std::runtime_error("Could not send TCP test request");
    }
    shutdown(client, SHUT_WR);
    std::string response;
    char buffer[256];
    ssize_t received = 0;
    while ((received = recv(client, buffer, sizeof(buffer), 0)) > 0) {
        response.append(buffer, static_cast<std::size_t>(received));
    }
    close(client);
    return response;
}

void test_server_port_handles_invalid_then_valid_requests() {
    ServerPort server(0);
    std::exception_ptr failure;
    int received_type = -1;
    std::thread listener([&] {
        try {
            require(server.Listener() == -1, "Invalid TCP requests must be rejected");
            received_type = server.Listener();
            require(received_type == 2, "A valid type-2 request must be accepted after an invalid request");
            server.respond(true, 0);
        } catch (...) {
            failure = std::current_exception();
        }
    });

    const std::string invalid_response = send_tcp_request(server.get_port(), "{invalid}\n");
    require(invalid_response.find("\"ok\":false") != std::string::npos,
            "Invalid requests must receive a JSON error response");
    const std::string valid_response = send_tcp_request(server.get_port(), "{\"id\":0,\"type\":2}\n");
    listener.join();
    if (failure != nullptr) {
        std::rethrow_exception(failure);
    }
    require(valid_response.find("\"ok\":true") != std::string::npos,
            "Valid requests must receive a JSON success response");
}
}

int main() {
    test_stack_and_prefix_tree();
    test_database_reads_writes_and_failures();
    test_error_detector_handles_empty_and_multiple_messages();
    test_error_context_uses_recent_match_and_score_window();
    test_docker_system_uses_command_output_and_checks_failures();
    test_docker_log_analysis_persists_to_temporary_database();
    test_server_port_handles_invalid_then_valid_requests();
    return 0;
}