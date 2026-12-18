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
once to the provider selected with `AI_PROVIDER`. Gemini and Ollama both return
a validated severity score, label, summary, possible causes, suggested actions,
and confidence. Empty RAG collections are valid; the prompt notes that no RAG
documents were found. The 0–10 severity is an LLM assessment, not a
statistically calibrated probability.

Start the container stack from the repository root with `bash start.sh ollama`
or `bash start.sh gemini`. Ollama uses the `llama3.1` model by default; the
first start downloads several gigabytes into the persistent `ollama-data`
volume. Override it by setting `OLLAMA_MODEL` in the shell before running the
script. Ollama runs inside the Compose network
and does not publish its API port on the host. Gemini uses
`GEMINI_MODEL` (default `gemini-2.5-flash`) and requires `GEMINI_API_KEY` in the
Compose environment, commonly set in a root `.env` file. The application does
not load `.env` itself. For local Python installation, install the AI
dependencies from the repository root with
`python -m pip install -r ai/requirements.txt`.

With Ollama, Docker logs are sent to the local Ollama container for inference.
With Gemini, the log excerpt is transmitted to Google's Gemini API. Logs can
contain credentials, tokens, personal information, or other sensitive data; do
not submit such logs externally without first applying an appropriate
redaction policy.

`.aiignore` excludes `.env` files from AI context where the integrated AI
client honors that convention. It is not an operating-system access control
and does not prevent arbitrary tools or commands from reading files. For a
hard restriction, run the agent under a separate OS account or use filesystem
ACLs that deny access; keep `.env` ignored by Git as well.

### Docker Compose

`compose.yaml` startet FastAPI und den C++-Checker in einem Container. Das
bewahrt den vorhandenen Loopback-Socket `127.0.0.1:9876`, ohne den Checker-Port
auf dem Host zu veröffentlichen. Der Entrypoint initialisiert die SQLite-Datei,
startet beide Prozesse und beendet den Container, falls einer der Prozesse
ausfällt. Compose verwendet eine Restart-Policy und einen HTTP-Healthcheck.

Das Image wird mit CMake aus `check_client/CMakeLists.txt` gebaut und führt die
C++-Tests während des Image-Builds aus. Es installiert außerdem FastAPI,
Uvicorn, `psutil` sowie die AI-Abhängigkeiten aus den Requirements-Dateien.
Die SQLite-Datei unter `/data/Docker.db` und die Chroma-Sammlung liegen auf
separaten benannten Volumes. Die lokale `data/Docker.db` wird nicht ins Image
kopiert.

Der Checker und die Aktion zum Neustarten eines Containers benötigen die
Docker-CLI und `/var/run/docker.sock` vom Host. Der Socket-Zugriff gibt dem
Container weitreichende Kontrolle über den Host-Docker; ein `:ro`-Mount würde
diese API-Berechtigung nicht sicher einschränken. Der Compose-Port wird nur an
`127.0.0.1` des Hosts gebunden. Die Webanwendung hat keine Anmeldung, daher nur
lokal und mit vertrauenswürdigen Personen verwenden.

`GEMINI_API_KEY` kann in einer Root-`.env` gesetzt werden; Compose reicht den
Wert an den FastAPI-Prozess weiter. Der gewünschte Anbieter wird mit
`bash start.sh gemini` oder `bash start.sh ollama` ausgewählt. Das Skript startet
bei Ollama den optionalen Dienst, wartet auf dessen Bereitschaft, lädt das
konfigurierte Modell (Standard `llama3.1`) und startet anschließend LogWatch.
Das Modell bleibt im benannten Volume `ollama-data` erhalten. Bei Gemini wird
ein laufender Ollama-Dienst gestoppt. Die `.env` wird nicht ins Image kopiert.
Git-Änderungen werden auf dem Server-Checkout mit `git pull` abgerufen; der
Serverbenutzer muss dafür passende Zugangsdaten besitzen. Anschließend wird die
Änderung mit `bash start.sh gemini` oder `bash start.sh ollama` neu gebaut und
ausgerollt. Zugangsschlüssel gehören nicht in die Weboberfläche oder ins Image.
Zum Starten und zu den persistierten Daten siehe `docs/README.md`.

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