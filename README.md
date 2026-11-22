# vZEV – CLI-Tools für Energie-Abrechnung (vZEV / LEG)

Kommandozeilen-Programme zur Verarbeitung von E66-XML-Daten (15-Minuten-Werte) und zur Erstellung von Abrechnungen nach vZEV- oder LEG-Modell.

---

## Einleitung

Meine persönliche Meinung: Eigentlich sollte man solche Tools gar nicht erst online stellen. Sie lösen nur einen kleinen Teil des eigentlichen Problems.

Jemand, der sich ein wenig mit KI-Agenten auskennt, kann ein solches Tool innerhalb weniger Stunden generieren.

Das grössere Problem ist die Infrastruktur: ein FTPS-Server, eine statische IP-Adresse, ein gültiges Zertifikat und eventuell noch ein Domainname. Das ist der Teil, der in der Praxis eher Schwierigkeiten bereitet.

### Etwas Technik-Bashing

Und hier auch noch etwas Bashing gegenüber den Leuten, die dieses System geschaffen haben:

Wer definiert im Jahr 2024 (oder wann auch immer) noch FTP mit nachträglich aufgesetztem TLS als Standard für eine solche Datenübertragung?

FTP ist konzeptionell problematisch: Es verwendet mehrere TCP-Verbindungen und kennt dafür auch noch unterschiedliche Betriebsmodi (aktiv/passiv). Das macht den Betrieb hinter Firewalls, NAT und insbesondere mit Proxies unnötig kompliziert.

Wenn sich jemand ein paar Gedanken über eine zeitgemässe Schnittstelle gemacht hätte: HTTPS GET/PUT oder GET/POST. Fertig. Zwei bis drei einfache API-Definitionen. Vollständig kompatibel mit HTTP-Proxies und Reverse-Proxies.

Und dann noch das XML-Format, wobei das vermutlich wieder andere verbrochen haben. Ein ziemlicher Overhead für vergleichsweise simple Messdaten.

Zum Glück gibt es mittlerweile LLMs, die einem das Einlesen und Verarbeiten solcher Formate abnehmen.

### Kommentar zum Zustand des Codes

An diesem Code gibt es mit Sicherheit vieles, das nicht besonders schön ist. Am besten schaut ihn sich gar niemand genauer an. Ich habe es jedenfalls auch nicht getan.

Dass es C++ ist, entspricht meiner persönlichen Präferenz. Dem LLM ist die Programmiersprache praktisch egal. Der Vorteil: Das Ergebnis ist wenigstens klein und schnell.

Mir reicht es, wenn der Code für meinen Anwendungsfall korrekt funktioniert. Als Testgrundlage hatte ich ausschliesslich Originaldaten meines VNB.

Ich würde das Ganze als Ausgangsbasis betrachten:

- **Wenn es funktioniert:** Gut, verwenden.
- **Wenn nicht:** Entweder auf der grünen Wiese neu anfangen oder den vorhandenen Code als Basis nehmen und entsprechend anpassen.

---

## Bestandteile

| Tool | Zweck |
|---|---|
| `vzev_http` | HTTP-Server (API + Dashboard) |
| `leg_cli` | LEG-Abrechnung auf der Konsole |
| `virtual_meter_cli` | vZEV-Abrechnung auf der Konsole |
| `generate_test_xml.py` | Erzeugung von Test-XML-Dateien |

## Warnungen

- **LEG-Abrechnung UNGETESTET** (`leg_config.json`, `leg_cli`)
- **99 % KI-generiert** – keine Garantie für Korrektheit oder Funktion. Verwendung auf eigenes Risiko.

## Abhängigkeiten und Installation (Debian/Ubuntu)

```bash
# Build-Tools und Libraries
sudo apt update && sudo apt install -y \
    g++ \
    make \
    libzstd-dev \
    python3 \
    qrencode          # Für Swiss QR-Bill QR-Codes (--invoice-html / --invoice-pdf)

# Für PDF-Rechnungen (wkhtmltopdf)
# Optional, nur für --invoice-pdf
sudo apt install -y wkhtmltopdf
```

## Build

```bash
make
```

Erzeugt folgende Programme:

- `vzev_http`
- `leg_cli`
- `virtual_meter_cli`

## Konfiguration

| Datei | Inhalt |
|---|---|
| `vzev_config.txt` | Zuordnung E-Mail → Endpunkt-ID (eine pro Zeile: `email=ID`) |
| `billing.json` | vZEV-Tarife, Zähler und Rechnungssteller |
| `leg_config.json` | LEG-Tarife (**ungetestet**) |

## Schnellstart (Minimalbeispiel)

### 1. Abhängigkeiten installieren

```bash
sudo apt update && sudo apt install -y \
    g++ make libzstd-dev python3 qrencode wkhtmltopdf
```

### 2. Build

```bash
make
```

### 3. Testdaten erzeugen

Erzeugt XML-Dateien sowie `billing.json` und `leg_config.json` im Verzeichnis `./data/`.

```bash
python3 generate_test_xml.py
```

### 4. Einzelrechnung mit QR-Code erstellen

Im vZEV-Modus. Die Angabe von `--meter-id` ist erforderlich.

```bash
./virtual_meter_cli \
    --invoice-html bill.html \
    --epoch $(date -d "2026-07-01 22:00:00 UTC" +%s) \
    --to $(date -d "2026-07-06 21:45:00 UTC" +%s) \
    --meter-id CH11111111111111111111111111111111
```

Die erzeugte Datei `bill.html` öffnen. Die QR-Rechnung befindet sich auf Seite 2.

Alternativ können mit `--invoice-pdfs-dir .` sämtliche PDFs generiert werden.

## HTTP-Server (optional)

Der HTTP-Server dient hier primär als Referenzimplementierung.

Er funktioniert in meiner Umgebung. Das Authentifizierungs-Frontend und die zugehörige nginx-Konfiguration möchte ich allerdings nicht veröffentlichen und auch nicht supporten.

```bash
./vzev_http \
    --data-folder ./data \
    --config ./vzev_config.txt \
    --port 8080
```

API:

```http
GET /api/data?epoch=...&to=...
```

Authentifizierung bzw. Benutzerzuordnung über den HTTP-Header:

```http
X-User-Email: user@example.com
```

## Lizenz

MIT – Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>