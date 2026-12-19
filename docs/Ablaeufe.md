# Abläufe und Flowcharts

Diese Seite beschreibt den im aktuellen Code angelegten Ablauf. Sie unterscheidet
den C++-E-Score, die manuelle Importance und die von der KI zurückgegebene
Severity. Die Flowcharts sind Code-Dokumentation, kein Nachweis eines Live-Tests
mit Docker oder einem KI-Anbieter.

## Start und Inventar

Der Checker versucht beim Start einen Inventarscan. **Refresh inventory** löst
denselben Typ-2-Ablauf aus. Ein normaler Dashboard-Reload liest nur SQLite.

```mermaid
flowchart TD
    Start[Checker startet] --> InitialScan[Docker-Inventar scannen]
    Refresh[Refresh inventory in der UI] --> Type2[POST request_type_2]
    Type2 --> Tcp[TCP JSON: id 0, type 2]
    Tcp --> Scan[docker ps -a: Name und Status]
    InitialScan --> Scan
    Scan -->|Scan erfolgreich und Datensätze valide| Tx[SQLite-Transaktion]
    Scan -->|Fehler| Keep[Bestand unverändert lassen]
    Tx --> Upsert[Status aktualisieren und neue Container ergänzen]
    Upsert --> Delete[Fehlende Container samt Fehlerdaten löschen]
    Delete --> Commit[Commit]
    Commit --> Reload[UI lädt GET /load_all_servers]
    Keep --> Error[Fehler protokollieren bzw. Refresh-Fehler anzeigen]
```

Der Scan schließt gestoppte Container ein (`docker ps -a`). Nur ein erfolgreicher
vollständiger Scan berechtigt zum Löschen; Datenbankänderungen werden in einer
Transaktion durchgeführt. Das Löschen eines Container-Datensatzes löscht seine
Fehlerdaten durch `ON DELETE CASCADE`. Importance vorhandener Container bleibt
bei einem Refresh unverändert. Die UI blendet `exited` standardmäßig aus, löscht
damit aber keine Daten.

## Typ 1: Logcheck, E-Funktion und Kontext

Die E-Funktion wird auch `probability` genannt, ist aber keine kalibrierte
statistische Wahrscheinlichkeit. `x` ist die Zahl der erkannten
Schlüsselwort-Treffer über die geprüften Zeilen hinweg.

```mermaid
flowchart TD
    Click[Check logs für Container] --> Endpoint[POST request_type_1 / container_id]
    Endpoint --> Threadpool[Controller führt C++-Check außerhalb des Event-Loops aus]
    Threadpool --> Request[TCP JSON: type 1, id]
    Request --> Lookup[Container-ID zu Name aus SQLite]
    Lookup --> Logs[docker logs --tail 10]
    Logs --> Stack[Stack mit bis zu 10 Zeilen]
    Stack --> Search[Fehler-Schlüsselwörter in allen Zeilen suchen]
    Search --> Score["E(x): x=0 -> 0; x>=8 -> 1; sonst (exp(0.5x)-1)/(exp(4)-1)"]
    Search --> Matches{Mindestens ein Treffer?}
    Matches -->|Nein| Clear[Alten gespeicherten Fehlerkontext entfernen]
    Clear --> NoAI[return_code 0: keine KI-Anfrage]
    Matches -->|Ja| Youngest[Jüngste Zeile mit Treffer bestimmen]
    Youngest --> Radius["Kontext-Radius: x<6: 0; x=6: 2; x=7: 3; x>=8: 5"]
    Radius --> Save[Ausgewählte Logzeilen in SQLite speichern]
    Save --> Return[return_code 1 an Controller]
    Return --> Context[Fehlerkontext aus SQLite lesen]
    Context --> AIQueue[KI-Auftrag einreihen]
    NoAI --> UI[Ergebnis an Browser]
    AIQueue --> UI
```

Der Checker bewertet alle bis zu zehn Logzeilen, merkt sich die jüngste Zeile
mit mindestens einem Treffer und wählt den Kontext anhand der **Trefferanzahl**.
Der E-Wert wird berechnet, steuert die aktuelle Zeilenauswahl aber nicht direkt.
Der Radius wird an den verfügbaren Anfang und das Ende der Logliste begrenzt;
maximal stehen zehn gelesene Zeilen zur Verfügung. Bei null Treffern werden
zuvor gespeicherte Fehlerdaten für diesen Container entfernt.

Der Batch-Endpunkt `POST /server_status/basic/request_type_1` liest die IDs und
Importance-Werte aus `database_deamon` und sendet einzelne Typ-1-Checks der
Reihe nach, absteigend nach Importance. Der Code filtert diese Abfrage nicht
nach `type`. Diese Batch-Route ruft selbst keine KI-Auswertung für Treffer auf. Die
Dashboard-Schaltfläche verwendet dagegen den Einzelcheck-Endpunkt und stößt bei
Treffern die KI-Analyse an.

## Importance und Ausführungsreihenfolge

```mermaid
flowchart LR
    User[Importance in Karte wählen: 0 bis 5] --> Put[PUT /containers/id/importance]
    Put --> Origin[Same-Origin-Prüfung]
    Origin -->|gültig| Save[Wert in SQLite speichern]
    Origin -->|ungültig| Forbidden[403 vor Datenbankzugriff]
    Save --> Sort[Dashboard sortiert Importance absteigend, Name als Tie-Breaker]
    Sort --> Batch[Batch-Typ-1-Checks ebenfalls nach Importance]
```

Importance ist ein persistierter Metadatenwert, kein Fehler-Score und keine
KI-Severity. Der HTTP-Endpunkt erwartet eine Ganzzahl von `0` bis `5`; ein
unbekannter Container ergibt `404`. Ein `403` weist auf einen nicht passenden
Origin hin und ist kein Hinweis auf fehlende SQLite- oder `sudo`-Rechte. Die
gleiche Datenbank speichert Importance und Inventar, aber die Prüfung des
Browser-Origin erfolgt vor dem Schreibzugriff.

## KI-Warteschlange und Analyse

```mermaid
flowchart TD
    Found[Typ-1-Check liefert Fehlerkontext] --> Key[Queue-Schlüssel: Container-ID plus normalisierter Kontext]
    Key --> Duplicate{Identischer Auftrag bereits aktiv?}
    Duplicate -->|Ja| Share[Auf dasselbe Future/Ergebnis warten]
    Duplicate -->|Nein| Capacity{Warteschlange voll?}
    Capacity -->|Ja| Busy[503: später erneut versuchen]
    Capacity -->|Nein| FIFO[Auftrags-FIFO]
    FIFO --> Worker[Ein Worker verarbeitet den nächsten Auftrag]
    Worker --> RAG[ChromaDB-Kontext für kombinierte Logzeilen suchen]
    RAG --> Provider[Gemini oder Ollama laut AI_PROVIDER]
    Provider --> Validate[Assessment-JSON validieren]
    Validate -->|Erfolg| Result[Ergebnis an wartende HTTP-Anfrage]
    Validate -->|Fehler| Failure[Fehler für diesen Auftrag zurückgeben]
    Result --> Continue[Worker verarbeitet nächste Anfrage]
    Failure --> Continue
    Share --> Result
```

Standardmäßig dürfen zehn Aufträge **warten**; der gerade laufende Auftrag
kommt zusätzlich hinzu. `AI_QUEUE_MAX_PENDING` konfiguriert die Warteschlangen-
Kapazität, `GET /ai/queue` liefert Statuswerte. Ein Worker serialisiert
KI-Aufrufe innerhalb dieses Prozesses. Nach einem Fehler läuft er mit dem
nächsten Auftrag weiter. Die Queue ist nicht persistent: Bei einem
Controller-Neustart gehen wartende Aufträge verloren. Das Browser-Tab speichert
ein erfolgreiches Assessment in `sessionStorage`, solange der Fehlerkontext
unverändert ist; es ist keine serverseitige History.

## Weitere UI-Aktionen und Grenzen

- `GET /load_all_servers` lädt den zuletzt gespeicherten Bestand. **Reload**
  startet keinen Docker-Scan.
- **Show exited containers** filtert nur die Anzeige.
- **Restart container** erfordert eine Bestätigung und startet den ausgewählten
  vorhandenen Container über die Docker-CLI neu.
- Die Systemseite lädt Messwerte separat über `GET /load_sys_info`.
- Eine Anmeldung, automatische Fehlerbehebung, Git-Pull aus der Weboberfläche
  und ein C++-Request-Typ 3 sind nicht implementiert.

Weitere Einzelheiten: [Server-/C++-Abläufe](Server_to_Docker.md),
[Web-App](Web-app.md), [KI- und RAG-Pipeline](ai_rag_pipline.md) und
[Funktionsstatus](Fetures.md).