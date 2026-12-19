# Web-App

## Umsetzungsstatus

Die Oberfläche ist eine kleine FastAPI-Anwendung mit HTML, CSS und JavaScript.
Eine Anmeldung, Benutzerverwaltung und Rollen sind **geplant, aber nicht
implementiert**. Das Verzeichnis `sec` wird für diese Login-Skizze nicht als
aktiver Authentifizierungsweg verwendet.

```mermaid
flowchart LR
    Browser[Browser] -->|GET /| API[FastAPI Controller]
    API -->|index.html, main.js, main.css| Main[Containerübersicht]
    Main -->|GET /load_all_servers| DB[(SQLite: gespeicherter Bestand)]
    Main -->|POST Einzelcheck| Check[C++-Logcheck]
    Check -->|Fehlerkontext| AIQueue[KI-Queue bei Treffern]
    Main -->|PUT Importance| DB
    Main -->|POST Restart| Docker[Docker Daemon]
    Browser -->|GET /general| General[Systemübersicht]
    General -->|GET /load_sys_info| SysInfo[Systemwerte via psutil]
    SysInfo --> General
    PlannedLogin[Geplante Authentifizierung] -. nicht vorhanden .-> API
```

## Aktueller Frontend-Stand

`/` liefert `web/index.html`; `/general` liefert die separate
`web/general.html`. CSS und JavaScript werden unter `/web/main.css`,
`/web/main.js` und `/web/general.js` geladen. Die Startseite fragt beim Laden und
über `Reload`
`GET /load_all_servers` ab. Der Endpunkt liefert `{"data": [...]}`: eine Liste
aus der `database_deamon`-Tabelle und je Container `errors` und `problems` aus
`database_deamon_errors`. Die Abfrage und Aufbereitung liegt in
`Database.get_docker_container_data()` in `data/get_data.py`; FastAPI ruft diese
Methode auf.

Ein Eintrag enthält die Datenbankfelder `id`, `name`, `status`, `importance`,
`type`, `last_updated` und `version`. Dazu kommen `errors` und die daraus
ermittelte Problemzahl `problems`. Die Karten zeigen diese DB-Informationen
direkt an; kein Docker-Container ist im Frontend fest eingetragen. Status und
Probleme werden als Beschriftungen auf der Karte dargestellt. Ein Klick auf den
Namen öffnet die Fehlerdetails mit Navigation durch die Fehler und dem
AI-Antwortbereich.
Die Navigation `general` öffnet die Systemübersicht auf einer separaten Seite.
Das Logo stammt aus `web/assets/logo.svg`; solange die Datenbank leer ist,
erscheint eine leere Liste.

Die `general`-Seite fragt ausschließlich `GET /load_sys_info` ab. Dieser
Endpunkt ruft `Dashboard.get_all_data()` aus `sys_intel/get_sys_info.py` auf und
liefert dessen JSON mit Benutzer, Datum/Uhrzeit, CPU/Kernen, RAM, Datenträger
und Netzwerk. Die Werte werden auf der Seite in Systemkarten und
Fortschrittsanzeigen strukturiert dargestellt. Für die Systeminformationen wird
`psutil` benötigt.

## Aktionen und Grenzen

- **Check logs** führt den C++-Check für einen Container aus. Nur wenn passende
  Fehler-Schlüsselwörter gefunden werden, fragt der Controller die KI-Queue an.
- **Refresh inventory** startet Request-Typ 2 und lädt danach den gespeicherten
  Bestand erneut. Ein einfacher Seiten-Reload löst keinen Docker-Scan aus.
- Die Importance-Auswahl `0`–`5` speichert den Wert über
  `PUT /containers/{container_id}/importance` in SQLite; die Liste ist nach
  Importance absteigend sortiert. Der Endpunkt verlangt einen passenden
  Browser-Origin.
- **Restart container** ist im Detailfenster verfügbar und erfordert eine
  Bestätigung. Der Controller ruft die Docker-CLI für den ausgewählten
  Container-Namen auf. Die Aktion ist durch Loopback-/Netzwerkfreigabe und
  Same-Origin-Prüfung begrenzt.
- **Show exited containers** ändert nur den UI-Filter; die Einträge bleiben im
  gespeicherten Inventar. Entfernte Container verschwinden erst nach dem
  erfolgreichen Inventar-Refresh.

Die Oberfläche bietet weder Login/Rollen noch eine automatische Reparatur oder
Git-Pull-Funktion. Die Anwendung hat keinen Benutzer-Login; Same-Origin- und
Loopback-Prüfungen ersetzen keine Anmeldung. Deshalb Port `9000` nicht
öffentlich freigeben. Die Ablaufdiagramme stehen unter
[Abläufe und Flowcharts](Ablaeufe.md).

Zum lokalen Anzeigen der Oberfläche im Repository-Root:

```bash
python data/help__init_db.py
python -m uvicorn controller.server:app --host 127.0.0.1 --port 9000
```

Danach `http://127.0.0.1:9000/` im Browser öffnen. Für `uvicorn`, FastAPI und
die Systemübersicht muss `psutil` installiert sein. Für **Check logs** und
**Refresh inventory** muss zusätzlich der C++-Checker auf `127.0.0.1:9876`
laufen.