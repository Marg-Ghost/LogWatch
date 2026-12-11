---
sessionId: session-261211-002713-f7k8
---

# Anforderungen

### Ziel
Eine manuell bedienbare Docker-Überwachung unter Linux: Containerbestand abgleichen, einzelne Container anhand ihrer Logs prüfen und Ergebnisse im bestehenden Web-Dashboard anzeigen.

### Verhalten
- `Reload` liest weiterhin unabhängig vom Checker die gespeicherten Daten; separate Aktionen starten Bestandsabgleich und Einzelprüfung.
- Ein erfolgreicher Abgleich ergänzt Container und aktualisiert ihren Docker-Status. Vorhandene Einträge und Metadaten bleiben erhalten; nicht mehr gefundene Container werden nicht gelöscht und als nicht gefunden gekennzeichnet.
- Eine erfolgreiche Prüfung ersetzt den bisherigen Fehlerstand; bei fehlerfreien Logs wird der alte Fehlereintrag entfernt. Fehlgeschlagene Abrufe verändern keine gespeicherten Ergebnisse.
- Fehler und laufende Aktionen sind in der Oberfläche erkennbar. KI, automatische Überwachung, Fernzugriff und Containerverwaltung gehören nicht zu dieser Ausbaustufe.

### Schutz der bestehenden Version
- Keine Dateien löschen, Git-Resets ausführen, bestehende Funktionen entfernen oder das SQLite-Schema destruktiv ändern. Falls das notwendig erscheint: vorher gesondert nachfragen.
- Vorhandene lokale und unversionierte Änderungen sowie Tests erhalten; vor Änderungen ihren tatsächlichen Stand prüfen. Die Umsetzung beginnt erst nach deiner Zustimmung zum Plan.

# Technischer Entwurf

### Ausgangslage und Entscheidung
`controller/server.py` liefert bereits die Oberfläche und `GET /load_all_servers`; der Checker-Pfad ist nicht durchgängig verbunden. `check_client/structure/API/Database.cpp`, `ServerPort.cpp`, `logic/DockerSystem.cpp`, `ErrorDetector.cpp` und Teile der formalen Datenstrukturen sind fehlerhaft. Wie vereinbart bleibt C++ für Docker-Abfragen und SQLite-Schreibvorgänge zuständig; FastAPI koordiniert und liest die Ergebnisse. Kein zusätzlicher HTTP-Callback.

### Ablauf und Verträge
- Browser → `POST /api/containers/sync` für den Abgleich oder `POST /api/containers/{id}/check` für eine positive SQLite-ID; anschließend `GET /load_all_servers` neu laden. Bestehende Lese-Endpunkte bleiben erhalten.
- `controller/check_client.py` sendet pro lokaler TCP-Verbindung eine begrenzte JSON-Zeile, z. B. `{"type":2,"id":0}` für Inventar bzw. `{"type":1,"id":7}` für eine Prüfung. C++ antwortet auf derselben Verbindung mit `{"ok":true}` oder `{"ok":false,"code":"…","message":"…"}`. Ungültige Aufträge werden abgewiesen; Lese-, Ausführungs- und Antwort-Timeouts verhindern unbegrenztes Blockieren.
- Der Checker bindet nur an `127.0.0.1`, verarbeitet Anfragen seriell und begrenzt Nachrichten und Log-Ausgabe. FastAPI übersetzt ungültige IDs, fehlende Container, nicht erreichbaren Checker, Timeouts und Docker-/SQLite-Fehler in aussagekräftige HTTP-Fehler.
- Docker über Argumentlisten ohne Shell-Interpolation und ohne `sudo` aufrufen. Erfolgreiches `docker ps -a` liefert Namen und Status; anhand der vorhandenen Namen erfolgen Ergänzung und Aktualisierung ohne Dubletten oder Überschreiben anderer Metadaten. Bei mehrdeutigen vorhandenen Namen wird ein Fehler gemeldet statt Daten zusammenzuführen. Umbenennungen können als alter fehlender und neuer Container erscheinen.
- Die letzten zehn Logzeilen einschließlich relevanter Docker-Log-Ausgaben begrenzt abrufen und mit der reparierten bestehenden Erkennung und `error_fails.txt` auswerten. Nur nach vollständigem Erfolg wird der bestehende JSON-Fehlerstand transaktional ersetzt bzw. entfernt. Fehlertexte niemals als HTML ausführen.
- Beide Prozesse verwenden denselben explizit konfigurierten SQLite-Pfad; das vorhandene Schema mit `database_deamon` und `database_deamon_errors.error_messages` bleibt bestehen. Eine fehlende oder inkompatible Datenbank führt zu einer verständlichen Fehlermeldung statt stillschweigender Neuanlage oder Migration.
- Lokaler Betrieb ohne Login: FastAPI ebenfalls nur auf Loopback starten; zustandsändernde Aufrufe gegen fremde Browser-Origins absichern. Docker-Zugriff gewährt weitreichende Rechte und wird dokumentiert.

### Betroffene Dateien
- `check_client/main.cpp`, `check_client/CMakeLists.txt`, `check_client/structure/API/{ServerPort,Database}.{h,cpp}`: Listener, Auftragsverarbeitung, sichere Datenbankzugriffe und Build.
- `check_client/structure/logic/{DockerSystem,ErrorDetector}.{h,cpp}`, benötigte Dateien unter `check_client/structure/FormalStructures/` und ggf. `check_client/get_logs/*.sh`: Docker-Abruf und bestehende Fehlererkennung reparieren; fehlerhafte Skripte nicht ungefragt löschen.
- `controller/check_client.py`, `controller/server.py`, ggf. `data/get_data.py` und `data/help__init_db.py`: TCP-Client, HTTP-Aktionen und kompatibler Datenbankzugriff.
- `web/index.html`, `web/main.js`, bei Bedarf `web/main.css`: Aktionen und Statusanzeige.
- `check_client/tests/phase1_tests.cpp`, `data/tests/test_database.py` und gegebenenfalls zusätzliche Testdateien: bestehende Tests erhalten und an tatsächliche Verträge anpassen.
- `docs/Server_to_Docker.md`, `docs/Web-app.md`: tatsächliche Grenzen, Protokoll und Linux-Start dokumentieren.

### Zusammenspiel
```mermaid
graph LR
    Browser -->|HTTP| FastAPI
    FastAPI -->|TCP Auftrag| Checker
    Checker -->|TCP Antwort| FastAPI
    Checker --> Docker
    Checker -->|schreibt| SQLite
    FastAPI -->|liest| SQLite
```

### Spätere Ausbaustufen
Nach einer stabilen Basis können automatische Prüfintervalle, KI-Lösungsvorschläge, Verlauf und abgesicherter Fernzugriff separat geplant werden; sie werden jetzt nicht als funktionierend dargestellt.

# Tests

### Automatisierte Prüfung
- Auf Linux CMake-Build und CTest ausführen; vorhandene C++-Tests für Datenstrukturen, SQLite, Socket und Docker-Fehler erhalten und aktualisieren. Python-Tests mit temporärer SQLite-Datenbank und FastAPI-Testclient ausführen, ohne die echte Datenbank zu verwenden.
- Kontrolliertes Docker-Ersatzkommando für Inventar, Logs und Fehler nutzen. Erfolgreichen Abgleich, wiederholte Ausführung ohne Dubletten, Prüfung mit Fehler und anschließende fehlerfreie Prüfung Ende zu Ende testen.
- Unbekannte IDs, doppelte Bestandsnamen, leere Listen, fehlerhafte bzw. zu große TCP-Nachrichten, Checker-Ausfall, Timeouts und Docker-Fehler abdecken; gespeicherte Daten müssen bei Fehlern unverändert bleiben.
- Leseseite bei abgeschaltetem Checker und die Anzeige von Aktionsfehlern prüfen. Wenn keine geeignete Linux-/Docker-Umgebung verfügbar ist, nicht ausgeführte Prüfungen ausdrücklich benennen.

# Delivery Steps

### * Step 1: C++-Grundlage und SQLite-Zugriffe reparieren
Die C++-Datenstrukturen und SQLite-Zugriffe lassen sich unter Linux gezielt bauen und testen; der vollständige Checker-Build folgt nach Schritt 2.

- Fehler in den für den Build benötigten C++-Datenstrukturen und Datenbankzugriffen beheben, ohne bestehende Funktionen zu entfernen.
- Gemeinsamen Datenbankpfad, parameterisierte Abfragen, Transaktionen und explizite Fehlerbehandlung sicherstellen.
- Vorhandene C++- und Python-Datenbanktests mit temporären Datenbanken anschließen und aktualisieren.
- Einen fokussierten CMake-/CTest-Zielpfad für Datenstrukturen und SQLite einrichten und ausführen.

###   Step 2: Docker-Prüfung und Checker-Protokoll umsetzen
Der Checker kann lokale Inventar- und Einzelprüfungsaufträge sicher beantworten und Ergebnisse speichern.

- Listener, begrenztes JSON-Zeilenprotokoll und Timeouts in `ServerPort` und `main.cpp` implementieren.
- Docker-Inventar, begrenzten Log-Abruf und `ErrorDetector` reparieren; nur erfolgreiche Ergebnisse speichern.
- Socket-, Detektor- und Docker-Fehlerfälle mit kontrolliertem Ersatzkommando prüfen.
- Nach den Reparaturen den vollständigen Checker-Build und CTest unter Linux ausführen.

###   Step 3: FastAPI mit dem Checker verbinden
Der Browser kann über validierte HTTP-Aktionen einen Abgleich oder eine Einzelprüfung auslösen.

- `controller/check_client.py` um Anfrage-Antwort-Verarbeitung ergänzen und in `controller/server.py` die beiden POST-Endpunkte anbinden.
- Fehler auf nachvollziehbare HTTP-Antworten abbilden und lokale zustandsändernde Aufrufe gegen fremde Browser-Origins absichern.
- Bestehende Lese-Endpunkte bewahren und API-Tests einschließlich Checker-Ausfall und Timeout ergänzen.

###   Step 4: Dashboard und Betriebsanleitung vervollständigen
Die Oberfläche zeigt gespeicherte Ergebnisse und meldet den Fortschritt manueller Prüfungen.

- In `web/index.html` und `web/main.js` getrennte Aktionen für Bestandsabgleich und Einzelprüfung sowie Lade- und Fehlerzustände ergänzen.
- Nach erfolgreicher Aktion die vorhandene Containerliste aktualisieren und Fehlertexte sicher darstellen.
- End-to-End-Ablauf mit temporärer Datenbank und kontrolliertem Docker-Kommando prüfen; Linux-Start, Sicherheit und tatsächliche Grenzen in den bestehenden Dokumenten festhalten.