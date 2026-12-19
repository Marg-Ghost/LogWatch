## KI- und RAG-Pipeline

Die Analyse wird nur für einen erfolgreichen Logcheck mit Fehlerkontext
angefordert. Die RAG-Suche ergänzt den Prompt; sie entscheidet nicht selbst,
ob ein Fehler vorliegt oder welche Maßnahmen automatisch ausgeführt werden.

```mermaid
flowchart LR
    UI[Check logs] -->|POST Einzelcheck| API[FastAPI]
    API --> CPP[C++ Logcheck]
    CPP -->|Treffer und gespeicherter Kontext| DB[(SQLite Fehlerdaten)]
    CPP -->|return_code 0: kein Treffer| NoAI[Keine KI-Anfrage]
    CPP -->|return_code 1: Treffer| API
    API -->|KI-Auftrag mit Container-ID und Fehlerkontext| Queue[FIFO Queue]
    Queue --> Worker[Ein Worker: send_error_message]
    Worker -->|kombinierte Logzeilen als Suchanfrage| Chroma[ChromaDB]
    Chroma -->|bis zu 2 bekannte Fehlerlösungen| ErrorCollection[(error_messages_and_solutions)]
    Chroma -->|bis zu 3 allgemeine Hinweise| IntelCollection[(general_intel)]
    ErrorCollection --> Prompt[Prompt: Logs plus RAG-Kontext]
    IntelCollection --> Prompt
    Prompt --> Provider{AI_PROVIDER}
    Provider -->|JSON request| Gemini[Gemini API]
    Provider -->|JSON request| Ollama[Ollama API im Compose-Netz]
    Gemini -->|Assessment JSON| Validate[JSON- und Feldvalidierung]
    Ollama -->|Assessment JSON| Validate
    Validate -->|Ergebnis| API
    API --> UI
```

## Ablauf und Grenzen

1. Bei `return_code = 1` liest der Controller die ausgewählten Logzeilen aus
   `database_deamon_errors` und stellt sie als **einen Incident** zusammen.
2. `send_error_message()` nutzt alle Zeilen in einer gemeinsamen ChromaDB-
   Suchanfrage. Aus `error_messages_and_solutions` kommen höchstens zwei
   passende Einträge; aus `general_intel` höchstens drei.
3. Die Logs und Treffer werden zu einem Prompt kombiniert. Der Prompt verlangt
   ein JSON-Objekt mit `severity_score` (0–10), `severity_label`, `summary`,
   `root_causes`, `recommended_actions` und `confidence` (0–1).
4. `AI_PROVIDER` wählt `gemini` oder `ollama`. Gemini nutzt standardmäßig
   `gemini-2.5-flash` und `GEMINI_API_KEY`; Ollama nutzt standardmäßig
   `llama3.1` und `OLLAMA_BASE_URL` (Compose-Standard
   `http://ollama:11434`). Leere RAG-Sammlungen sind erlaubt.
5. Die Antwort wird auf JSON-Form und erforderliche Feldtypen/-bereiche geprüft,
   danach an die Weboberfläche zurückgegeben.

Die beiden Chroma-Sammlungen werden aus den Seed-JSON-Dateien angelegt bzw.
aktualisiert und in einem persistenten Verzeichnis gehalten. Der gezeigte
Antwortablauf schreibt keine KI-Lösung in eine History-Sammlung zurück. Die
Weboberfläche kann eine Assessment-Antwort im `sessionStorage` des aktuellen
Tabs behalten, solange derselbe Fehlerkontext vorliegt; das ist kein
serverseitiges Langzeitgedächtnis.

Die Queue serialisiert KI-Aufrufe innerhalb dieses Prozesses. Doppelte aktive
Aufträge mit identischer Container-ID und identischem Fehlerkontext teilen sich
ein Ergebnis; bei voller Queue wird `503` zurückgegeben. Ein KI-Fehler wird an
den Auftrag zurückgegeben und der Worker verarbeitet danach weitere Aufträge.
Siehe auch [Abläufe und Flowcharts](Ablaeufe.md).