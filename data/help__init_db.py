import sqlite3
import sys
from pathlib import Path

from data.get_data import get_database_path


def _validate_schema(connection: sqlite3.Connection) -> None:
    expected_columns = {
        "database_deamon": {"id", "name", "status", "importance", "type", "last_updated", "version"},
        "database_deamon_errors": {"id", "error_messages", "timestamp"},
    }
    for table, expected in expected_columns.items():
        columns = {row[1] for row in connection.execute(f"PRAGMA table_info({table})")}
        missing = expected - columns
        if missing:
            raise sqlite3.DatabaseError(f"Incompatible {table} schema; missing columns: {', '.join(sorted(missing))}")


def init_database(database_path: str | Path | None = None) -> None:
    path = Path(database_path).expanduser().resolve() if database_path is not None else get_database_path()
    connection = None
    try:
        connection = sqlite3.connect(path)
        connection.execute("PRAGMA foreign_keys = ON")
        with connection:
            connection.execute("""
                CREATE TABLE IF NOT EXISTS database_deamon (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    name TEXT NOT NULL,
                    status TEXT NOT NULL,
                    importance INTEGER NOT NULL,
                    type TEXT NOT NULL,
                    last_updated TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                    version TEXT
                )
            """)
            connection.execute("""
                CREATE TABLE IF NOT EXISTS database_deamon_errors (
                    id INTEGER PRIMARY KEY NOT NULL,
                    error_messages TEXT NOT NULL,
                    timestamp TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                    FOREIGN KEY (id) REFERENCES database_deamon(id) ON DELETE CASCADE
                )
            """)
            _validate_schema(connection)
    except sqlite3.Error as error:
        print(f"Could not initialize database_deamon: {error}", file=sys.stderr)
        raise
    finally:
        if connection is not None:
            connection.close()


def init_table_database_deamon() -> None:
    init_database()


def init_table_database_deamon_errors() -> None:
    init_database()

if __name__ == "__main__":
    init_database()