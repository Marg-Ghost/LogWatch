# Diffrent Types of  Adresses are specified in main.cpp - Diagramm for each :
# case : 1
````mermaid
---
config:
  htmlLabels: false
---
flowchart LR
    %% Knoten definieren
    Python[Python Controller\nserver.py]
    DB_Top[(Containers DB\nName / ID)]
    CPP[C++ Backend\nmain.cpp]
    Docker([Docker Daemon\nLogs])
    Detector[Error Detector\nDocker.h]
    Score["Log Score / Lines\n[10 ... 1]\n(0 - 10)"]
    DB_Bottom[(Errors DB\nDocker.db)]

    %% 1. Namens-Auflösung & Trigger
    Python -->|ID| DB_Top
    DB_Top -->|Name| Python
    Python ==>|"Type = 1, ID"| CPP
    CPP -->|ID| DB_Top
    DB_Top -->|Name| CPP

    %% 2. Log-Abruf & Analyse
    CPP -->|Name| Docker
    Docker -->|last 10 log lines| Detector
    CPP -->|Docker.h| Detector
    Detector -.-> Score

    %% 3. Rückmeldung & Error-Handling
    CPP ==>|"0 / 1"| Python
    CPP -->|"save selected errors"| DB_Bottom
    Python -->|"read errors when return_code = 1"| DB_Bottom

````
# case 2
The following diagram describes the C++ inventory-refresh flow. The
`GET /load_all_servers` endpoint reads the container and error tables directly;
`POST /server_status/basic/request_type_2` refreshes the inventory through C++.
````mermaid
flowchart LR
    UI["Web UI / Client"] -->|"POST request_type_2"| API["FastAPI Endpoint<br/>server.py"]
    API -->|"reqeust_type_2()"| Ctrl["Python Controller<br/>check_client.py"]
    Ctrl -->|"TCP JSON request"| CPP["C++ Backend<br/>main.cpp (type 2)"]
    CPP -->|"docker ps -a --format"| Daemon(["Docker Daemon<br/>Container-Liste"])
    Daemon -->|"Namen und Status"| CPP
    CPP -->|"update_docker_inventory()"| DB[("Shared SQLite DB<br/>database_deamon")]
    CPP -->|"TCP JSON response"| Ctrl
    Ctrl -->|"Result"| API
    API -->|"Response"| UI
````

## Start- und Socket-Aufbau

### Aktueller Stand

Debian Linux is the target runtime for the C++ socket and Docker CLI. FastAPI
serves HTTP on port `9000`; the C++ process listens on loopback at
`127.0.0.1:9876`. For each request, Python sends one newline-terminated JSON
object (for example `{"id": 0, "type": 2}\n`) and waits for one JSON response
before closing the connection.

For type `1`, C++ resolves the container name from SQLite, runs
`docker logs --tail 10 <name>` with separate process arguments, evaluates the
last ten lines, and stores selected errors in `database_deamon_errors`. For
type `2`, it runs `docker ps -a --format {{.Names}}|{{.State}}` and stores newly
discovered names, including stopped containers. It also refreshes each container's state;
rows no longer found are retained and marked `not_found` rather than deleted.
Docker output is read through pipes; the C++ implementation does not
interpolate names into a shell command or write intermediate log files.
Malformed or oversized TCP requests receive an error response without stopping
the listener. FastAPI returns the controller's result to the HTTP caller; C++
does not make a second HTTP callback.

The C++ checker and controller must use the same SQLite file. Set the absolute
`LOGWATCH_DATABASE_PATH` environment variable in both processes to override the
default path. The default C++ path is supplied by CMake and Python uses the same
environment variable when opening the database.

### Local startup

1. Start FastAPI and C++ on the same Debian host. Keep C++ running as a service
   while FastAPI handles web requests.
2. Start the C++ executable first; it binds `127.0.0.1:9876`. FastAPI remains on
   `127.0.0.1:9000`.
3. Use `POST /server_status/basic/request_type_1` to check containers or
   `POST /server_status/basic/request_type_2` to refresh inventory. The older
   misspelled type-1 GET path remains available for compatibility.
4. The dashboard's `GET /load_all_servers` route continues to load data
   directly from SQLite and does not trigger a Docker refresh.

Each dashboard container card can trigger
`POST /server_status/basic/request_type_1/{container_id}`. The controller sends one
type-1 TCP request, reads the saved error lines as a single incident context,
retrieves matching documents from ChromaDB, and submits that combined context
once to Gemini. Gemini returns a validated severity score, label, summary,
possible causes, suggested actions, and confidence. Empty RAG collections are
valid; the prompt notes that no RAG documents were found. The 0–10 severity is
an LLM assessment, not a statistically calibrated probability.

The Docker log excerpt is transmitted to Google's Gemini API when this action
is used. Logs can contain credentials, tokens, personal information, or other
sensitive data; do not submit such logs without first applying an appropriate
redaction policy. Configure `GEMINI_API_KEY` as an environment variable for
the FastAPI process. Install the AI dependencies from the repository root with
`python -m pip install -r ai/requirements.txt`. The application does not load a
`.env` file.

`.aiignore` excludes `.env` files from AI context where the integrated AI
client honors that convention. It is not an operating-system access control
and does not prevent arbitrary tools or commands from reading files. For a
hard restriction, run the agent under a separate OS account or use filesystem
ACLs that deny access; keep `.env` ignored by Git as well.

### Wenn die Prozesse später in Docker laufen

Der aktuelle Socket bindet absichtlich nur `127.0.0.1`. Damit können FastAPI
und C++ auf demselben Host kommunizieren, aber zwei getrennte Compose-Services
können sich so nicht erreichen. Für getrennte Services müssen Bind-Adresse und
Controller-Zielhost konfigurierbar gemacht werden; nur dann kann der Controller
`checker:9876` verwenden. Der Socket-Port muss nicht auf dem Host veröffentlicht
werden, und nur der Web-Port `9000` sollte für den Browser erreichbar sein.

Die SQLite-Datei sollte über ein gemeinsames Volume erreichbar sein, bis eine
eigene Datenbank eingeführt wird. Langfristig sollte Python allein in SQLite
schreiben und C++ Ergebnisse an Python zurückgeben. Falls C++ den Docker-Daemon
über `/var/run/docker.sock` anspricht, braucht der Checker Zugriff auf diesen
Socket; dieser Zugriff kann dem Container weitreichende Kontrolle über den
Host-Docker geben und sollte nur für einen vertrauenswürdigen lokalen Betrieb
aktiviert werden. `sudo` aus den aktuellen Bash-Skripten ist dafür kein
geeigneter Container-Startmechanismus.

Compose mit Healthchecks und Restart-Policies ist für den dauerhaften Betrieb
passender als ein Bash-Skript, das mehrere Hintergrundprozesse startet. Die
CMake-Build-Konfiguration ist in `check_client/CMakeLists.txt` festgelegt.

### C++-Build auf Debian

Im Repository-Root:

```bash
sudo apt install build-essential cmake libsqlite3-dev
cmake -S check_client -B check_client/build
cmake --build check_client/build --parallel
ctest --test-dir check_client/build --output-on-failure
```

Der CMake-Target bindet SQLite ein und umfasst die C++-Serverkomponenten sowie
Regressionstests für Docker-Prozesse, Log-Auswertung, TCP-Anfragen und SQLite.
Zum Bauen sollte der CMake-Target verwendet werden, nicht `g++ main.cpp` allein.