# Roadmap

## Ziel

LogWatch soll Docker-Container auf dem Debian-Host erfassen, regelmaessig
pruefen, Fehler sichtbar speichern und in der Weboberflaeche anzeigen. Danach
sollen Loesungsvorschlaege und ein kontrollierter Update-Ablauf dazukommen.

Die Reihenfolge ist absichtlich so gewaehlt: Erst muss der Grundbetrieb
zuverlaessig sein. KI-Vorschlaege oder Updates helfen nicht, solange Build,
Kommunikation und Fehlerdaten nicht verlaesslich funktionieren.

## Phase 1: Grundprogramm start- und baubar machen

**Ziel:** FastAPI, SQLite und der C++-Checker lassen sich auf Debian nachvollziehbar
bauen und starten.

- Die aktuellen C++-Compilerfehler beheben und alle Dateien ueber den
  vorhandenen CMake-Target bauen.
- Datenbanknamen, Tabellennamen, Spaltennamen und relative Dateipfade zwischen
  Python und C++ angleichen.
- Startreihenfolge und benoetigte Abhaengigkeiten dokumentieren.
- Fehler beim Starten oder beim Zugriff auf Docker/SQLite sichtbar ausgeben;
  nicht als erfolgreichen Lauf behandeln.

**Fertig, wenn:** Der dokumentierte Build auf Debian erfolgreich durchlaeuft,
FastAPI startet und der Checker ohne Socket-Auftrag sauber gestartet werden
kann.

**Schaetzung:** 4-8 Stunden.

## Phase 2: TCP-Auftrag und Antwort zuverlaessig machen

**Ziel:** Python kann einen Auftrag an den laufenden C++-Checker senden und
dessen Ergebnis erhalten.

- Ein einziges Rueckgabeprotokoll festlegen. Vorschlag fuer den ersten
  Durchlauf: Python sendet eine JSON-Zeile, C++ antwortet mit einer JSON-Zeile
  auf derselben TCP-Verbindung.
- C++ nimmt Verbindungen an, liest den vollstaendigen Auftrag und behandelt
  ungueltige oder unvollstaendige Nachrichten mit einer klaren Fehlermeldung.
- Python wartet auf die Antwort und meldet Timeout oder Verbindungsfehler an
  FastAPI zurueck.
- Die zweite, separate HTTP-Rueckmeldung von C++ entfernen oder ungenutzt
  lassen; beide Rueckwege parallel zu betreiben macht den Ablauf schwerer
  nachvollziehbar.
- Socket-Adresse und Port fuer den Debian-Betrieb festlegen. `127.0.0.1`
  funktioniert nur, wenn beide Prozesse im selben Netzwerk-Namespace laufen.

**Fertig, wenn:** Ein Testauftrag mit bekannter Antwort vom Browser ueber
FastAPI und Python bis C++ und zurueck funktioniert; ein nicht laufender
Checker fuehrt zu einem sichtbaren Fehler statt zu einem Erfolg.

**Schaetzung:** 4-8 Stunden.

## Phase 3: Container erfassen und regelmaessig pruefen

**Ziel:** Die Datenbank enthaelt aktuelle Container und die Pruefung erkennt
ihren Zustand wiederholbar.

- Die Container-Auflistung gegen den Docker-Daemon testen und deren Ausgabe
  sicher parsen.
- Eindeutige Container-IDs verwenden; Namen koennen sich aendern oder doppelt
  vorkommen.
- Neue, entfernte und umbenannte Container in SQLite korrekt abbilden, ohne
  bei jedem Lauf unnoetige Duplikate anzulegen.
- Festlegen, welcher Prozess die periodischen Pruefungen startet. Vorschlag:
  ein einzelner Checker-/Worker-Prozess statt eines Timers in jedem
  FastAPI-Worker.
- Das Pruefintervall konfigurierbar machen und vor der Umsetzung festlegen.
- Docker- und Skriptfehler einschliesslich Exit-Code erfassen. Der Dienst soll
  nicht von interaktiven `sudo`-Aufrufen abhaengen.

**Fertig, wenn:** Ein Testlauf Container hinzufuegt, Aenderungen aktualisiert,
entfernte Container behandelt und Pruefungen im festgelegten Intervall
ausfuehrt.

**Schaetzung:** 5-9 Stunden.

## Phase 4: Fehler speichern und in der Weboberflaeche anzeigen (MVP)

**Ziel:** Ein Fehler aus dem Container-Check bleibt gespeichert und ist in der
Weboberflaeche dem richtigen Container zugeordnet.

- Das Fehlerdatenbankschema und alle Python-/C++-Schreib- und Lesezugriffe auf
  dieselben Tabellen- und Spaltennamen bringen.
- Den Fehlertext und Zeitstempel speichern; bei fehlerfreien Pruefungen den
  alten Fehlerzustand nachvollziehbar aktualisieren oder entfernen.
- Fehlerzahl und Fehlerliste im API-Vertrag konsistent halten.
- In der UI zwischen laufend, fehlerhaft, nicht erreichbar und noch nicht
  geprueft unterscheiden.
- Fehlerdetails lesbar anzeigen und bei fehlgeschlagenem Reload keinen alten
  Zustand als aktuelle Daten ausgeben.
- Den kompletten Weg mit einem absichtlich fehlerhaften Testcontainer pruefen.

**Fertig, wenn:** Ein reproduzierbarer Testfehler nach einer Pruefung in
SQLite steht, in der UI markiert ist und mit Container sowie Zeitpunkt
eingesehen werden kann.

**Schaetzung:** 3-6 Stunden.

## Phase 5: Loesungsvorschlaege

**Ziel:** Die Weboberflaeche liefert zu einem gespeicherten Fehler eine
nachvollziehbare Empfehlung.

- Zunaechst nur Vorschlaege anzeigen, keine Aenderungen am Container oder
  dessen Dateien automatisch ausfuehren.
- Relevante Fehlerdaten an die vorhandene AI/RAG-Pipeline geben und die
  Antwort dem Container und dem konkreten Fehler zuordnen.
- Fehler bei der KI-Anfrage, fehlende Antworten und veraltete Empfehlungen
  sichtbar kennzeichnen.
- Keine Zugangsdaten oder andere Geheimnisse ungefiltert an einen externen
  KI-Dienst uebertragen.

**Empfehlung:** Nicht direkt KI-generierten Code in einem laufenden Container
ausfuehren. Falls spaeter automatisierte Reparaturen gewuenscht sind, nur
explizit erlaubte Aktionen mit Admin-Bestaetigung, Protokollierung und
Rueckgaengig-Strategie ergaenzen.

**Fertig, wenn:** Ein Testfehler eine sichtbare, zum Fehler passende
Empfehlung erhaelt und kein Vorschlag ohne ausdrueckliche Freigabe ausgefuehrt
wird.

**Schaetzung:** 4-8 Stunden fuer Empfehlungen; automatische Reparaturen sind
nicht in dieser Schaetzung enthalten.

## Phase 6: Versionen und kontrollierte Updates

**Ziel:** Die UI zeigt Versionen an und ein Update kann bewusst und
nachvollziehbar angestossen werden.

- Festlegen, was aktualisiert wird: LogWatch selbst, ein Container-Image oder
  die Anwendung innerhalb eines Containers. Das sind unterschiedliche
  Updatewege.
- Version und moeglichst Image-Tag oder Image-Digest pro Container erfassen
  und in der UI anzeigen.
- Fuer Container-Images bevorzugt einen Ablauf zum Abrufen des neuen Images
  und kontrollierten Neuerstellen des Containers planen.
- `git pull` nicht pauschal in einem laufenden Container ausfuehren. Das ist
  nur passend, wenn die Anwendung tatsaechlich aus einem Git-Checkout
  betrieben wird und Build, Neustart sowie Rollback ebenfalls definiert sind.
- Ein UI-Update nur fuer authentisierte Admins anbieten, mit Bestaetigung,
  Status/Log, Fehleranzeige und dokumentierter Rueckkehr zur vorherigen
  Version.
- Update zuerst an einem Testcontainer pruefen; keine beliebigen Shell-Befehle
  aus der UI annehmen.

**Fertig, wenn:** Die UI die installierte Version verlaesslich zeigt und ein
berechtigter Admin ein getestetes Update starten und dessen Ergebnis
nachvollziehen kann.

**Schaetzung:** 6-12 Stunden fuer Versionen und einen abgesicherten,
festgelegten Updateweg. Ein Update fuer beliebige Container ist nicht
enthalten.

## Geschaetzter Gesamtaufwand

| Lieferumfang | Schaetzung |
| --- | ---: |
| Grundprogramm, TCP, Erfassung, regelmaessige Checks und sichtbare Fehler (Phasen 1-4) | 16-31 Stunden |
| Zusaetzlich Loesungsvorschlaege und kontrollierte Updates (Phasen 5-6) | 10-20 Stunden |
| Alles zusammen | 26-51 Stunden |

Das entspricht grob **4-7 Arbeitstagen** bei etwa 7-8 produktiven Stunden pro
Tag. Die Schaetzung ist ein Arbeitsbereich, keine Zusage: C++-Fehler, die erst
beim echten Debian-Build sichtbar werden, fehlende Docker-Berechtigungen oder
Aenderungen am Update-Konzept koennen den Aufwand erhoehen.

Die Schaetzung setzt voraus, dass ein Debian-Testsystem, Docker und eine
Testdatenbank verfuegbar sind. Bereitstellung eines Servers, produktive
Authentifizierung, Backups, Monitoring und automatische Reparaturen sind
nicht eingerechnet.

## Empfohlene erste Lieferung

Zuerst nur die Phasen 1-4 umsetzen. Damit entsteht ein belastbares MVP:

1. Build und Start auf Debian funktionieren.
2. Der Socket-Auftrag und seine Antwort funktionieren Ende zu Ende.
3. Container werden wiederholt erfasst und geprueft.
4. Fehler bleiben in der Datenbank und sind in der UI sichtbar.

Erst wenn dieser Ablauf mit Testcontainern stabil ist, Phase 5 und danach
Phase 6 beginnen. So bleiben Fehlerursachen klar und ein Update- oder
KI-Problem blockiert nicht den grundlegenden Container-Monitor.
