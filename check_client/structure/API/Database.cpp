#include "Database.h"

#include <sqlite3.h>

#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {
class Connection {
public:
    explicit Connection(const std::string& path) : database(nullptr) {
        const int result = sqlite3_open_v2(path.c_str(), &database, SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX,
                                           nullptr);
        if (result != SQLITE_OK) {
            const std::string message = database == nullptr ? sqlite3_errstr(result) : sqlite3_errmsg(database);
            if (database != nullptr) {
                sqlite3_close(database);
                database = nullptr;
            }
            throw std::runtime_error("Could not open SQLite database " + path + ": " + message);
        }
        execute("PRAGMA foreign_keys = ON;");
    }

    ~Connection() {
        if (database != nullptr) {
            sqlite3_close(database);
        }
    }

    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    sqlite3* get() const {
        return database;
    }

    void execute(const char* sql) const {
        char* error_message = nullptr;
        if (sqlite3_exec(database, sql, nullptr, nullptr, &error_message) != SQLITE_OK) {
            const std::string message = error_message == nullptr ? sqlite3_errmsg(database) : error_message;
            sqlite3_free(error_message);
            throw std::runtime_error("SQLite statement failed: " + message);
        }
    }

private:
    sqlite3* database;
};

class Statement {
public:
    Statement(sqlite3* database, const char* sql) : statement(nullptr), database(database) {
        if (sqlite3_prepare_v2(database, sql, -1, &statement, nullptr) != SQLITE_OK) {
            throw std::runtime_error("Could not prepare SQLite statement: " + std::string(sqlite3_errmsg(database)));
        }
    }

    ~Statement() {
        sqlite3_finalize(statement);
    }

    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    sqlite3_stmt* get() const {
        return statement;
    }

    void expect_done() const {
        if (sqlite3_step(statement) != SQLITE_DONE) {
            throw std::runtime_error("SQLite statement failed: " + std::string(sqlite3_errmsg(database)));
        }
    }

private:
    sqlite3_stmt* statement;
    sqlite3* database;
};

std::int64_t parse_id(const std::string& id) {
    std::int64_t value = 0;
    const auto [end, error] = std::from_chars(id.data(), id.data() + id.size(), value);
    if (error != std::errc{} || end != id.data() + id.size() || value <= 0) {
        throw std::invalid_argument("Container id must be a positive integer");
    }
    return value;
}

std::unordered_set<std::string> table_columns(sqlite3* database, const char* table) {
    const std::string sql = "PRAGMA table_info(" + std::string(table) + ");";
    Statement statement(database, sql.c_str());
    std::unordered_set<std::string> columns;
    int result = SQLITE_OK;
    while ((result = sqlite3_step(statement.get())) == SQLITE_ROW) {
        const auto* name = sqlite3_column_text(statement.get(), 1);
        if (name != nullptr) {
            columns.emplace(reinterpret_cast<const char*>(name));
        }
    }
    if (result != SQLITE_DONE) {
        throw std::runtime_error("Could not inspect SQLite schema: " + std::string(sqlite3_errmsg(database)));
    }
    return columns;
}

void require_columns(sqlite3* database, const char* table, const std::vector<std::string>& required_columns) {
    const auto actual_columns = table_columns(database, table);
    for (const auto& column : required_columns) {
        if (!actual_columns.contains(column)) {
            throw std::runtime_error("SQLite schema is incompatible: " + std::string(table) + " is missing " + column);
        }
    }
}

std::string escape_json(const std::string& value) {
    std::string out;
    for (const unsigned char character : value) {
        const char c = static_cast<char>(character);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (character < 0x20) {
                    std::ostringstream escaped;
                    escaped << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                            << static_cast<int>(character);
                    out += escaped.str();
                } else {
                    out += c;
                }
                break;
        }
    }
    return out;
}

std::string serialize_errors(const std::unordered_map<int, std::string>& errors) {
    std::string result = "{";
    std::size_t count = 0;
    for (const auto& [stack_id, message] : errors) {
        if (count++ != 0) {
            result += ",";
        }
        result += "\"" + std::to_string(stack_id) + "\":\"" + escape_json(message) + "\"";
    }
    result += "}";
    return result;
}
}

Database::Database(std::string database_name, std::string table_name)
    : database_name(std::move(database_name)), table_name(std::move(table_name)) {
    if (this->database_name.empty()) {
        throw std::invalid_argument("SQLite database path cannot be empty");
    }
    if (this->table_name != "database_deamon") {
        throw std::invalid_argument("Unsupported SQLite table: " + this->table_name);
    }

    Connection connection(this->database_name);
    require_columns(connection.get(), "database_deamon",
                    {"id", "name", "status", "importance", "type", "last_updated", "version"});
    require_columns(connection.get(), "database_deamon_errors", {"id", "error_messages", "timestamp"});
}

std::string Database::configured_database_path() {
    const char* configured_path = std::getenv("LOGWATCH_DATABASE_PATH");
    if (configured_path != nullptr && configured_path[0] != '\0') {
        const std::filesystem::path path(configured_path);
        if (!path.is_absolute()) {
            throw std::invalid_argument("LOGWATCH_DATABASE_PATH must be an absolute path");
        }
        return path.string();
    }
#ifdef LOGWATCH_DEFAULT_DATABASE_PATH
    const std::filesystem::path path(LOGWATCH_DEFAULT_DATABASE_PATH);
    if (!path.is_absolute()) {
        throw std::runtime_error("CMake LOGWATCH_DATABASE_PATH must be an absolute path");
    }
    return path.string();
#else
    return "../data/Docker.db";
#endif
}

std::string Database::get_name_from_id(std::string id) {
    const std::int64_t container_id = parse_id(id);
    Connection connection(database_name);
    Statement statement(connection.get(), "SELECT name FROM database_deamon WHERE id = ?;");
    sqlite3_bind_int64(statement.get(), 1, container_id);
    const int result = sqlite3_step(statement.get());
    if (result == SQLITE_DONE) {
        throw std::runtime_error("Container id was not found: " + id);
    }
    if (result != SQLITE_ROW) {
        throw std::runtime_error("Could not read container name: " + std::string(sqlite3_errmsg(connection.get())));
    }
    const auto* name = sqlite3_column_text(statement.get(), 0);
    if (name == nullptr) {
        throw std::runtime_error("Container name is NULL for id: " + id);
    }
    return reinterpret_cast<const char*>(name);
}

void Database::save_error_entry(std::string id, std::unordered_map<int, std::string> error) {
    const std::int64_t container_id = parse_id(id);
    Connection connection(database_name);
    connection.execute("BEGIN IMMEDIATE;");
    try {
        if (error.empty()) {
            Statement statement(connection.get(), "DELETE FROM database_deamon_errors WHERE id = ?;");
            sqlite3_bind_int64(statement.get(), 1, container_id);
            statement.expect_done();
        } else {
            const std::string json = serialize_errors(error);
            Statement statement(connection.get(),
                "INSERT INTO database_deamon_errors (id, error_messages) VALUES (?, ?) "
                "ON CONFLICT(id) DO UPDATE SET error_messages = excluded.error_messages, "
                "timestamp = CURRENT_TIMESTAMP;");
            sqlite3_bind_int64(statement.get(), 1, container_id);
            sqlite3_bind_text(statement.get(), 2, json.c_str(), static_cast<int>(json.size()), SQLITE_TRANSIENT);
            statement.expect_done();
        }
        connection.execute("COMMIT;");
    } catch (...) {
        try {
            connection.execute("ROLLBACK;");
        } catch (...) {
        }
        throw;
    }
}

void Database::save_docker_name(std::vector<std::string> docker_names) {
    Connection connection(database_name);
    connection.execute("BEGIN IMMEDIATE;");
    try {
        Statement find_existing(connection.get(), "SELECT COUNT(*) FROM database_deamon WHERE name = ?;");
        Statement insert(connection.get(),
            "INSERT INTO database_deamon (name, status, importance, type) VALUES (?, 'unknown', 0, 'container');");
        std::unordered_set<std::string> seen;
        for (const auto& name : docker_names) {
            if (name.empty()) {
                throw std::invalid_argument("Docker container name cannot be empty");
            }
            if (!seen.emplace(name).second) {
                continue;
            }

            sqlite3_bind_text(find_existing.get(), 1, name.c_str(), static_cast<int>(name.size()), SQLITE_TRANSIENT);
            if (sqlite3_step(find_existing.get()) != SQLITE_ROW) {
                throw std::runtime_error("Could not look up container name: " + std::string(sqlite3_errmsg(connection.get())));
            }
            const int count = sqlite3_column_int(find_existing.get(), 0);
            sqlite3_reset(find_existing.get());
            sqlite3_clear_bindings(find_existing.get());
            if (count > 1) {
                throw std::runtime_error("Container name is ambiguous in the database: " + name);
            }
            if (count == 1) {
                continue;
            }

            sqlite3_bind_text(insert.get(), 1, name.c_str(), static_cast<int>(name.size()), SQLITE_TRANSIENT);
            insert.expect_done();
            sqlite3_reset(insert.get());
            sqlite3_clear_bindings(insert.get());
        }
        connection.execute("COMMIT;");
    } catch (...) {
        try {
            connection.execute("ROLLBACK;");
        } catch (...) {
        }
        throw;
    }
}

void Database::update_docker_inventory(std::vector<std::pair<std::string, std::string>> docker_inventory) {
    Connection connection(database_name);
    connection.execute("BEGIN IMMEDIATE;");
    try {
        connection.execute("CREATE TEMP TABLE current_docker_inventory (name TEXT PRIMARY KEY);");
        Statement save_inventory_name(connection.get(),
            "INSERT INTO current_docker_inventory (name) VALUES (?);");
        std::unordered_set<std::string> seen;
        std::vector<std::pair<std::string, std::string>> unique_inventory;
        unique_inventory.reserve(docker_inventory.size());
        for (const auto& [name, status] : docker_inventory) {
            if (name.empty() || status.empty()) {
                throw std::invalid_argument("Docker container name and status cannot be empty");
            }
            if (!seen.emplace(name).second) {
                continue;
            }

            sqlite3_bind_text(save_inventory_name.get(), 1, name.c_str(), static_cast<int>(name.size()), SQLITE_TRANSIENT);
            save_inventory_name.expect_done();
            sqlite3_reset(save_inventory_name.get());
            sqlite3_clear_bindings(save_inventory_name.get());
            unique_inventory.emplace_back(name, status);
        }

        connection.execute(
            "DELETE FROM database_deamon WHERE type = 'container' AND NOT EXISTS ("
            "SELECT 1 FROM current_docker_inventory AS current WHERE current.name = database_deamon.name);");

        Statement find_existing(connection.get(), "SELECT COUNT(*) FROM database_deamon WHERE name = ?;");
        Statement update(connection.get(),
            "UPDATE database_deamon SET status = ?, last_updated = CURRENT_TIMESTAMP WHERE name = ?;");
        Statement insert(connection.get(),
            "INSERT INTO database_deamon (name, status, importance, type) VALUES (?, ?, 0, 'container');");
        for (const auto& [name, status] : unique_inventory) {
            sqlite3_bind_text(find_existing.get(), 1, name.c_str(), static_cast<int>(name.size()), SQLITE_TRANSIENT);
            if (sqlite3_step(find_existing.get()) != SQLITE_ROW) {
                throw std::runtime_error("Could not look up container name: " + std::string(sqlite3_errmsg(connection.get())));
            }
            const int count = sqlite3_column_int(find_existing.get(), 0);
            sqlite3_reset(find_existing.get());
            sqlite3_clear_bindings(find_existing.get());
            if (count > 1) {
                throw std::runtime_error("Container name is ambiguous in the database: " + name);
            }

            if (count == 1) {
                sqlite3_bind_text(update.get(), 1, status.c_str(), static_cast<int>(status.size()), SQLITE_TRANSIENT);
                sqlite3_bind_text(update.get(), 2, name.c_str(), static_cast<int>(name.size()), SQLITE_TRANSIENT);
                update.expect_done();
                sqlite3_reset(update.get());
                sqlite3_clear_bindings(update.get());
            } else {
                sqlite3_bind_text(insert.get(), 1, name.c_str(), static_cast<int>(name.size()), SQLITE_TRANSIENT);
                sqlite3_bind_text(insert.get(), 2, status.c_str(), static_cast<int>(status.size()), SQLITE_TRANSIENT);
                insert.expect_done();
                sqlite3_reset(insert.get());
                sqlite3_clear_bindings(insert.get());
            }
        }
        connection.execute("COMMIT;");
    } catch (...) {
        try {
            connection.execute("ROLLBACK;");
        } catch (...) {
        }
        throw;
    }
}
