# Funktionen und Umsetzungsstand

Diese Seite trennt die ursprüngliche Vision vom Verhalten, das im aktuellen
Code vorhanden ist. Die Ablaufdetails sind in
[Abläufe und Flowcharts](Ablaeufe.md) dokumentiert.

## Umgesetzt

- Docker-Container-Inventar aus SQLite anzeigen; per erfolgreichem
  Inventarscan werden neue, geänderte und entfernte Container abgeglichen.
- Die letzten zehn Docker-Logzeilen über den C++-Checker abrufen, mit
  Fehler-Schlüsselwörtern prüfen und Trefferkontext in SQLite speichern.
- Fehlerkontext auf ausdrückliche UI-Aktion mit Gemini oder Ollama bewerten;
  passende Hinweise aus zwei ChromaDB-Sammlungen ergänzen.
- KI-Aufträge pro Controller-Prozess in einer begrenzten FIFO-Queue nacheinander
  verarbeiten. Importance `0`–`5` wird gespeichert und für die Sortierung der
  Übersicht verwendet.
- Systemübersicht, Fehlerdetails, erneutes Inventar-Laden und bestätigter
  Container-Neustart.

## Eingeschränkt oder nicht gleich der ursprünglichen Idee

- Die E-Funktion liefert einen Wert von `0` bis `1`, der auf der Anzahl
  erkannter Schlüsselwort-Treffer basiert. Er ist nicht statistisch kalibriert.
  Die aktuelle Auswahl der Logzeilen verwendet Trefferzahl-Schwellen und nicht
  direkt den berechneten E-Wert.
- Die KI liefert eine Bewertung und Vorschläge, führt diese aber nicht
  automatisch aus. Als direkte Docker-Aktion ist nur der bestätigte
  Container-Neustart vorhanden.
- Importance ordnet Dashboard-Karten und den Batch-Logcheck; sie verändert nicht
  den C++-Score und nicht die KI-Severity.
- Ein dritter C++-Request-Typ ist nicht vorhanden. Typ 1 prüft Logs; Typ 2
  gleicht das Docker-Inventar ab.
- Die KI-Queue begrenzt wartende Aufträge, führt im laufenden Prozess nur einen
  KI-Aufruf gleichzeitig aus und dedupliziert identische aktive Kontexte. Sie
  ist keine persistente Queue über Prozessneustarts hinweg.

## Geplant oder nicht implementiert

- Benutzerkonto, Login, Rollen und Berechtigungsstufen.
- Automatisch ausführbare Reparaturaktionen oder ein generischer
  „Fix-it“-Workflow.
- Commit, Push oder Git-Pull aus der Weboberfläche. Änderungen werden außerhalb
  der App im Server-Checkout abgerufen und anschließend neu gebaut.
- Vom Nutzer erklärbare oder trainierbare KI sowie ein separates Lern-
  Langzeitgedächtnis. RAG ergänzt aktuell nur den Prompt aus den vorhandenen
  Chroma-Sammlungen.
- Eine zusätzliche Filterung der Fehler ausschließlich über eine Datenbank
  statt über die vorhandene Schlüsselwortsuche.