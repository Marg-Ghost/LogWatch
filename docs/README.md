# LogWatch
<img width="480" height="270" alt="Unbenannet" src="https://github.com/user-attachments/assets/dc418df8-c71d-4fbb-9b98-21d395588277" />


# Project Overview

```mermaid
---
config:
  htmlLabels: false
---
flowchart LR
 
subgraph Docker-Client
    Server[server.py]
    UI_Client[Web app]
    DB[(Datbase)]
    Logs[Log\n.txt]
    UI_Client --> Server
    DB --> UI_Client
    
    Server --> Logs
    UI_Client --> Logs
    DB --> Logs
end

subgraph Check-Client
    txt1[get_container.sh]
    txt2[get_logs.sh]
    subgraph Evaluate
        output[main.cpp]
        Klasse1[ServerPort.h]
        Klasse2[ErrorDetector.h]
        Klasse4[Stack.h]
        Klasse5[Item.h]
        Klasse6[Database]
        Klasse7[DockerSystem.h]
        Klasse1 --> output
        
        subgraph Trie
            KlasseA[Trie.h]
            ErrorList["ErrorWord.txt"]
            
        end
        Klasse2 --> KlasseA
        KlasseA --> ErrorList
        txt1 --> Klasse6 --> output
        output --> txt2 
        txt2 --> Klasse5
        Klasse5 --> Klasse4
        Klasse4 --> Klasse2
        Klasse2 --> Klasse7
        Klasse7 --> output
    end  
  end
  
subgraph Controller
    server[server.py]
    DockerDB[(AllDockerContainer\nid : Name : Type : Importance\nSQLite)]
    sharedErrorDB[(Shared Intel Error\nid : Error\nSQLite)]
    server --> DockerDB
    server --> sharedErrorDB
end
  
 subgraph AI-Connect
    ai[ai.py]
    API[AWS-API]
    RDB[(PastErrors\n->Error...to fix ...\nCromaDB)]
    ai --> RDB
    RDB --> ai
    ai --> API
   end
   
 subgraph UI
    web[Webpage: HTML/CSS/JS]
 end
 


server --> ai
server --> Klasse1
Klasse1 --> server 
server --> UI
txt1 --> Docker-Client
txt2 --> Logs
Klasse1 --> sharedErrorDB

```









## Lokaler Start und Aktionen

Im Projektverzeichnis kann die Oberfläche mit `python controller/server.py` gestartet werden. Der Controller bindet standardmäßig an `127.0.0.1:9000`; für die Containerprüfung wird zusätzlich der C++-Dienst benötigt.

Die Oberfläche bietet im Detailfenster **Restart container** an. Die Aktion erfordert eine Bestätigung, löst die ausgewählte Datenbank-ID auf einen gespeicherten Container-Namen auf und ruft anschließend den Docker-CLI-Neustart auf. Dafür braucht der Controller Zugriff auf die Docker-CLI und den Docker-Daemon; der Neustart unterbricht den Dienst kurzzeitig.

Importance wird direkt über den Controller in der SQLite-Datenbank gespeichert und ist keine Git- oder Docker-Aktion. Ein `403` beim Speichern bedeutet, dass der Browser-Origin nicht exakt zur aufgerufenen Seite passt; die Anfrage wird vor dem Datenbankzugriff abgewiesen und benötigt deshalb keine zusätzlichen `sudo`-Rechte. HTTP und HTTPS werden als unterschiedliche Origins behandelt, Hostnamen ohne Port und mit ihrem expliziten Standardport (`:80` für HTTP, `:443` für HTTPS) gelten dagegen als gleich. Bei einem Reverse Proxy müssen Host und Schema der Browser-Adresse korrekt beim Controller ankommen; vertraue nicht pauschal beliebigen Forwarded-Headern. Ein SQLite- oder Dateirechtefehler tritt erst nach dieser Prüfung auf, wird serverseitig protokolliert und führt zu `503`.

Git-Pull ist absichtlich nicht über die Weboberfläche verfügbar. Aktualisiere das Checkout auf dem Server direkt im Terminal mit `git pull`; je nach Git-Remote benötigt der Serverbenutzer dafür einen eingerichteten SSH-Schlüssel/Deploy-Key oder HTTPS-Zugang. Hinterlege Zugangsdaten nicht in der Weboberfläche oder in Browser-Anfragen. Danach muss das Docker-Image neu gebaut werden, zum Beispiel mit `bash start.sh gemini` oder `bash start.sh ollama`.

Der Container-Neustart bleibt auf Loopback-Zugriffe mit passendem Browser-Origin beschränkt. Für eine explizite Freigabe vertrauenswürdiger Client-Adressen kann `LOGWATCH_ADMIN_NETWORKS` in der `.env` verwendet werden (kommagetrennte IPs oder CIDR-Netze, z. B. `LOGWATCH_ADMIN_NETWORKS=192.168.1.20`); diese Einstellung hebt die Same-Origin-Prüfung nicht auf. Es gibt keine Anmeldung oder Rollenverwaltung: Port `9000` deshalb nicht öffentlich freigeben und die Anwendung nicht hinter einem Proxy betreiben, der den Zugriffsschutz umgeht.

## Start mit Docker Compose

Docker Compose startet FastAPI und den C++-Checker gemeinsam in einem Container,
damit der bestehende TCP-Socket auf `127.0.0.1:9876` unverändert funktioniert.
Der Controller ist im Container auf Port `9000` erreichbar; Compose veröffentlicht
ihn standardmäßig ausschließlich auf `127.0.0.1:9000` des Hosts.

Wähle den KI-Anbieter beim Start über das Skript im Repository-Root:

```bash
bash start.sh ollama
```

Beim ersten Ollama-Start lädt das Skript das Modell `llama3.1` herunter. Der
Download ist mehrere Gigabyte groß und braucht ausreichend Speicherplatz und
Arbeitsspeicher. Das Modell wird im benannten Volume `ollama-data` gespeichert;
bei späteren Starts wird es nicht erneut heruntergeladen.

Für Gemini:

```bash
bash start.sh gemini
```

Lege für Gemini im Repository-Root eine `.env` mit deinem API-Schlüssel an:

```dotenv
GEMINI_API_KEY=dein-gemini-api-schluessel
LOGWATCH_PORT=9000
```

Das Skript baut das LogWatch-Image bei Bedarf und startet den Dienst im
Hintergrund. Bei Gemini wird ein laufender Ollama-Dienst gestoppt; seine
Modelldaten bleiben im Volume erhalten. Modell und Gemini-Variante lassen sich
über `OLLAMA_MODEL` (Standard `llama3.1`) und `GEMINI_MODEL` (Standard
`gemini-2.5-flash`) überschreiben. Das Skript setzt `AI_PROVIDER` passend zum
gewählten Startbefehl. Für ein anderes Ollama-Modell setze `OLLAMA_MODEL` in
der Shell vor dem Start, zum Beispiel `OLLAMA_MODEL=llama3.2 bash start.sh ollama`.

Eine KI-Auswertung wird erst angefordert, wenn bei einem Container auf **Check
errors with AI** geklickt wird und der Fehlercheck Logzeilen findet. Die
Anfragen werden in einer FIFO-Warteschlange nacheinander bearbeitet. Gleiche
Anfragen für denselben Container und denselben Fehlerkontext teilen sich eine
Auswertung; höchstens zehn weitere Aufträge warten standardmäßig. Bei voller
Warteschlange antwortet der Server mit `503`; die Grenze kann über
`AI_QUEUE_MAX_PENDING` in der `.env` angepasst werden (Standard `10`). Der
Queue-Status ist unter `/ai/queue` abrufbar. Die Ergebnisse bleiben im aktuellen
Browser-Tab erhalten, solange dieselben Fehlerdaten vorliegen. Gemini ist der
Standardanbieter und benötigt
`GEMINI_API_KEY` in `.env`; bei Ollama müssen Dienst und Modell verfügbar sein.
Bei einem Fehler zeigt die Oberfläche einen Hinweis an. Das Serverprotokoll
enthält den ausgewählten Anbieter und die Fehlerursache. Der konfigurierte
Gemini-Schlüssel und die Ollama-URL werden dort redigiert; im Browser bleibt die
Fehlermeldung allgemein und enthält keine Zugangsdaten.

Der Button führt zuerst den C++-Logcheck aus. Gemini wird nur aufgerufen, wenn
der Checker in den letzten zehn Logzeilen mindestens ein bekanntes
Fehler-Schlüsselwort findet. Andernfalls zeigt die Oberfläche ausdrücklich an,
dass keine Schlüsselwörter gefunden und deshalb keine AI-Auswertung
angefordert wurde. Im Dashboard sind beendete (`exited`) Container zunächst
ausgeblendet; über **Show exited containers** lassen sie sich einblenden.
Dadurch werden Container weder gelöscht noch aus Docker entfernt.

Die Importance jedes Containers lässt sich in seiner Karte auf einer Skala von
`0` bis `5` einstellen. Die Werte werden in SQLite gespeichert; die Liste ist
absteigend nach Importance und bei gleichem Wert alphabetisch sortiert.

Die SQLite-Datenbank und die Chroma-Daten liegen in getrennten benannten
Volumes und bleiben bei Container-Neuerstellung erhalten. Der Start legt das
SQLite-Schema mit `CREATE TABLE IF NOT EXISTS` an. Beim Start des Checkers und
bei **Refresh inventory** wird der Bestand mit `docker ps -a` abgeglichen:
gestoppte Container bleiben enthalten, aber nicht mehr vorhandene Container und
ihre gespeicherten Fehlerdaten werden gelöscht. Schlägt der Docker-Scan fehl,
bleibt der gespeicherte Bestand unverändert. `docker compose logs -f logwatch`
zeigt die Prozessprotokolle;
`docker compose down` entfernt die Container, lässt die Daten-Volumes aber
bestehen. Das Ollama-Modell wird nur mit `docker compose down -v` gelöscht.

Der Compose-Service bindet `/var/run/docker.sock` ein und enthält die Docker-CLI,
damit Checker und lokale Container-Neustarts den Host-Docker erreichen. Zugriff
auf diesen Socket ermöglicht weitreichende Kontrolle über den Host-Docker und
ist keine schreibgeschützte oder isolierte Berechtigung. Verwende Compose daher
nur lokal mit vertrauenswürdigen Personen und veröffentliche den Web-Port nicht
öffentlich. Die Ollama-API ist nur im internen Compose-Netzwerk erreichbar und
wird nicht auf einen Host-Port veröffentlicht. Bei Nutzung von Ollama werden
Docker-Logs zur Auswertung an den lokalen Ollama-Dienst und nicht an Gemini
gesendet. Bei Gemini werden die Logs an Googles Gemini-API übertragen; sie
können Tokens, Passwörter oder personenbezogene Daten enthalten. Wende vor einer
externen Übertragung eine angemessene Schwärzungsrichtlinie an. Die `.env` wird
nicht ins Image kopiert; halte sie weiterhin aus Git heraus.

Das Image enthält keine Git-Metadaten. Aktualisiere das Checkout daher auf dem
Server mit `git pull` und baue/starte die aktuelle Version anschließend mit
`bash start.sh gemini` oder `bash start.sh ollama` neu. Der benötigte Git-Zugang
muss für den Serverbenutzer eingerichtet sein; Zugangsschlüssel gehören nicht
in die Weboberfläche oder ins Image.