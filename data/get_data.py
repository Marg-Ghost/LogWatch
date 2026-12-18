import json
import os
import re
import sqlite3
from pathlib import Path


_IDENTIFIER = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


def get_database_path() -> Path:
    configured_path = os.environ.get("LOGWATCH_DATABASE_PATH")
    if configured_path:
        path = Path(configured_path).expanduser()
        if not path.is_absolute():
            raise ValueError("LOGWATCH_DATABASE_PATH must be an absolute path")
        return path
    return Path(__file__).resolve().with_name("Docker.db")


class Database:
    def __init__(self,server : str, table : str):
        self.servers = server
        self.table = table

    @staticmethod
    def _validate_identifier(identifier: str) -> str:
        if not _IDENTIFIER.fullmatch(identifier):
            raise ValueError(f"Invalid SQLite identifier: {identifier}")
        return identifier

    def _connect(self) -> sqlite3.Connection:
        path = Path(self.servers).expanduser().resolve()
        if not path.is_file():
            raise FileNotFoundError(f"SQLite database does not exist: {path}")
        return sqlite3.connect(path.as_uri() + "?mode=ro", uri=True, timeout=10)

    def set_importance(self, container_id: int, importance: int) -> bool:
        if isinstance(container_id, bool) or not isinstance(container_id, int) or container_id <= 0:
            raise ValueError("Container id must be a positive integer")
        if isinstance(importance, bool) or not isinstance(importance, int) or not 0 <= importance <= 5:
            raise ValueError("Importance must be an integer from 0 to 5")

        path = Path(self.servers).expanduser().resolve()
        if not path.is_file():
            raise FileNotFoundError(f"SQLite database does not exist: {path}")
        connection = sqlite3.connect(path, timeout=10)
        try:
            with connection:
                cursor = connection.execute(
                    "UPDATE database_deamon SET importance = ? WHERE id = ?",
                    (importance, container_id),
                )
                return cursor.rowcount == 1
        finally:
            connection.close()

    def get_data_from_database(self, select_collums: list | str, where_collum: str = None, where_value: str = None) -> dict:
        table = self._validate_identifier(self.table)
        columns = select_collums if isinstance(select_collums, list) else [select_collums]
        columns = ", ".join(self._validate_identifier(column) for column in columns)
        connection = self._connect()
        try:
            cursor = connection.cursor()
            query = f"SELECT {columns} FROM {table}"
            parameters = ()
            if where_collum is not None and where_value is not None:
                query += f" WHERE {self._validate_identifier(where_collum)} = ?"
                parameters = (where_value,)
            cursor.execute(query, parameters)
            column_names = [column[0] for column in cursor.description]
            rows = cursor.fetchall()
        finally:
            connection.close()

        data = [dict(zip(column_names, row)) for row in rows]
        return {"data": data}

    def get_docker_container_data(self) -> dict[str, list[dict]]:
        table = self._validate_identifier(self.table)
        if table != "database_deamon":
            raise ValueError("Container data can only be read from database_deamon")
        connection = self._connect()
        connection.row_factory = sqlite3.Row
        try:
            rows = connection.execute("""
                SELECT d.id, d.name, d.status, d.importance, d.type, d.last_updated, d.version,
                       e.error_messages
                FROM database_deamon AS d
                LEFT JOIN database_deamon_errors AS e ON e.id = d.id
                ORDER BY d.importance DESC, d.name COLLATE NOCASE, d.id
            """).fetchall()
        finally:
            connection.close()

        data = []
        for row in rows:
            errors = json.loads(row["error_messages"]) if row["error_messages"] else {}
            data.append({
                "id": row["id"],
                "name": row["name"],
                "status": row["status"],
                "importance": row["importance"],
                "type": row["type"],
                "last_updated": row["last_updated"],
                "version": row["version"],
                "errors": errors,
                "problems": len(errors) if isinstance(errors, (dict, list)) else 0
            })
        return {"data": data}

    def inster_data(self) -> None:
        ... # Insert data into the SQLite database

    def update_data(self) -> None:
        ... # Update data in the SQLite database

    def delete_data(self, name: str) -> None:
        ... # Delete data from the SQLite database


    