# Server- und C++-Abläufe

Der C++-Checker akzeptiert über TCP auf `127.0.0.1:9876` die Request-Typen 1
und 2. Request-Typ 3 ist nicht implementiert. Die detaillierten Flows für
Start, Inventar, Score, Importance und KI-Queue stehen in
[Abläufe und Flowcharts](Ablaeufe.md).

## Request-Typ 1: Logcheck

```mermaid
flowchart LR
    UI[Containerkarte: Check logs] -->|POST mit Container-ID| API[FastAPI]
    API -->|TCP JSON: type 1, id| Python[Python Controller]
    Python -->|TCP JSON| CPP[C++ Checker]
    CPP -->|ID nach Name auflösen| DB[(SQLite)]
    CPP -->|docker logs --tail 10| Docker[Docker Daemon]
    Docker --> Stack[Stack: bis zu 10 Logzeilen]
    Stack --> Detect[Fehlerwortsuche und E-Funktion]
    Detect --> Context[Fehlerzeile plus Trefferzahl-Kontext]
    Context -->|Fehlerdaten speichern| DB
    CPP -->|TCP-Antwort: return_code| Python
    Python -->|Ergebnis| API
    API -->|return_code 0: kein Treffer| UI
    API -->|return_code 1: Kontext lesen| DB
    DB -->|Incident-Kontext| API
    API -->|KI-Auftrag| Queue[KI-Queue]
    Queue -->|Analyseergebnis| API
    API --> UI
```

Der Einzelcheck unter `POST /server_status/basic/request_type_1/{container_id}`
läuft vor der Analyse in einem Threadpool. Der C++-Checker liest die letzten
zehn Docker-Logzeilen und speichert den ausgewählten Fehlerkontext in
`database_deamon_errors`. Die E-Funktion ergibt sich aus der Anzahl gefundener
Schlüsselwort-Treffer; sie ist ein interner Score, keine kalibrierte
Fehlerwahrscheinlichkeit. Die Kontextauswahl verwendet derzeit direkt die
Trefferzahl: ab sechs Treffern werden zusätzliche Zeilen um die jüngste
Trefferzeile gewählt, bei weniger als sechs bleibt es bei dieser Zeile.

Die Oberfläche startet die KI-Analyse erst bei `return_code = 1`. Ein
`return_code = 0` bedeutet, dass keine Schlüsselwort-Treffer gefunden wurden;
die KI wird dann nicht aufgerufen. Der Batch-Endpunkt
`POST /server_status/basic/request_type_1` sendet für die Datenbankeinträge
nacheinander Typ-1-Checks nach Importance, fordert aber nicht selbst für jeden Treffer eine
KI-Analyse an. Der ältere GET-Pfad mit dem Schreibfehler `reqeust_type_1` bleibt
aus Kompatibilitätsgründen verfügbar.

## Request-Typ 2: Inventar

`GET /load_all_servers` liest nur den gespeicherten Datenbestand. Er löst keinen
Docker-Scan aus. **Refresh inventory** ruft
`POST /server_status/basic/request_type_2` auf; außerdem versucht der C++-Checker
beim Start einen Inventarscan.

```mermaid
flowchart LR
    Trigger[Start des Checkers oder Refresh inventory] --> API[FastAPI bei Refresh]
    API -->|request_type_2| Python[Python Controller]
    Python -->|TCP JSON: id 0, type 2| CPP[C++ Checker]
    CPP -->|docker ps -a| Docker[Docker Daemon]
    Docker -->|Name und Status| CPP
    CPP -->|vollständiges Inventar| Tx[SQLite-Transaktion]
    Tx -->|upsert Status und neue Container| DB[(SQLite)]
    Tx -->|fehlende Container löschen| DB
    DB -->|ON DELETE CASCADE: verknüpfte Fehler löschen| Errors[(Fehlerdaten)]
    CPP -->|Ergebnis| Python
    Python --> API
    API -->|Dashboard anschließend neu laden| UI[Web UI]
```

Der Abgleich umfasst auch gestoppte Container (`docker ps -a`). Nach einem
erfolgreichen und validierten Scan werden nicht mehr vorhandene Einträge des
Typs `container` innerhalb derselben Transaktion gelöscht; ihre verknüpften
Fehlerdaten werden per Fremdschlüssel-Cascade entfernt. Importance bestehender
Container bleibt dabei erhalten. Schlägt Scan oder Transaktion fehl, wird die
Transaktion zurückgerollt und das gespeicherte Inventar bleibt erhalten. Der
Dashboard-GET-Endpunkt liest nur SQLite und zeigt daher bis zum nächsten
erfolgreichen Scan den zuletzt gespeicherten Bestand. Ein Fehler beim initialen
Scan wird protokolliert; der C++-Listener startet trotzdem weiter.

## Start- und Socket-Aufbau

### Aktueller Stand

Debian Linux ist die Zielumgebung für C++-Socket und Docker-CLI. FastAPI
bedient HTTP auf Port `9000`; der C++-Prozess lauscht auf Loopback unter
`127.0.0.1:9876`. Für jede Anfrage sendet Python ein mit Zeilenumbruch
abgeschlossenes JSON-Objekt (zum Beispiel `{"id": 0, "type": 2}\n`) und wartet auf eine JSON-Antwort,
bevor die Verbindung geschlossen wird.

Bei Typ `1` löst C++ den Containernamen aus SQLite auf, führt
`docker logs --tail 10 <name>` mit separaten Prozessargumenten aus, wertet die
letzten zehn Zeilen aus und speichert ausgewählte Fehler in
`database_deamon_errors`. Bei Typ `2` ruft es
`docker ps -a --format {{.Names}}|{{.State}}` auf und aktualisiert das Inventar;
fehlende Container und zugehörige Fehlerdaten werden nur nach einem
erfolgreichen Scan gelöscht. Docker-Ausgaben werden über Pipes gelesen; der
C++-Code interpoliert Namen nicht in einen Shell-Befehl und legt keine
temporären Logdateien an.
Fehlerhafte oder zu große TCP-Anfragen erhalten eine Fehlerantwort, ohne den
Listener zu beenden. FastAPI gibt das Ergebnis an den HTTP-Aufrufer zurück; C++
führt keinen zweiten HTTP-Callback aus.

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
`POST /server_status/basic/request_type_1/{container_id}`. When C++ finds
matches, the controller reads the saved lines as one incident context and
submits it to the bounded FIFO AI queue. The worker retrieves relevant context
from ChromaDB and calls the provider selected with `AI_PROVIDER`. Gemini and
Ollama both return a validated severity score, label, summary, possible causes,
suggested actions, and confidence. Empty RAG collections are valid; the prompt
notes that no RAG documents were found. The AI severity score (0–10) is an LLM
assessment, not the C++ E-function score or a statistically calibrated
probability. See [KI- und RAG-Pipeline](ai_rag_pipline.md).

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