# VZEV — CLI-Tools fuer Energie-Abrechnung (VZEV / LEG)

Kommandozeilen-Programme zur Verarbeitung von E66-XML (15-Minuten-Werte) und Erstellung von Abrechnungen nach VZEV- oder LEG-Modell.

## Bestandteile

| Tool | Zweck |
|------|-------|
| `vzev_http` | HTTP-Server (API + Dashboard) |
| `leg_cli` | LEG-Abrechnung auf der Konsole |
| `virtual_meter_cli` | vZEV-Abrechnung auf der Konsole |
| `generate_test_xml.py` | Test-XMLs erzeugen |

## Warnungen

- **LEG-Abrechnung UNGETESTET** (`leg_config.json`, `leg_cli`)
- **99% mit KI-generiert** — **keine Garantie**, Nutzung auf eigenes Risiko

## Abhaengigkeiten & Installation (Debian/Ubuntu)

```bash
# Build-Tools & Libraries
sudo apt update && sudo apt install -y \
    g++ \
    make \
    libzstd-dev \
    python3 \
    qrencode          # fuer Swiss QR-Bill QR-Codes (--invoice-html / --invoice-pdf)

# Fuer PDF-Rechnungen (wkhtmltopdf) - optional, nur fuer --invoice-pdf
sudo apt install -y wkhtmltopdf
```


## Build

```bash
make
# erzeugt: vzev_http, leg_cli, virtual_meter_cli
```

## Konfiguration

**`vzev_config.txt`** — E-Mail → Endpunkt-ID (eine pro Zeile: `email=ID`)  
**`billing.json`** — VZEV-Tarife, Zaehler, Gläubiger (IBAN anpassen!)  
**`leg_config.json`** — LEG-Tarife (**ungetestet**)

## Schnellstart (Minimal)

```bash
# 1. Abhaengigkeiten
sudo apt update && sudo apt install -y g++ make libzstd-dev python3 qrencode wkhtmltopdf

# 2. Build
make

# 3. Testdaten erzeugen (legt XMLs + billing.json + leg_config.json in ./data/ an)
python3 generate_test_xml.py

# 4. Einzelrechnung mit QR-Code (VZEV-Modus, erfordert --meter-id)
./virtual_meter_cli --invoice-html bill.html --epoch $(date -d "2026-07-01 22:00:00 UTC" +%s) --to $(date -d "2026-07-06 21:45:00 UTC" +%s) --meter-id CH11111111111111111111111111111111

# Oeffnen: bill.html (QR-Rechnung auf Seite 2)
```

Oder mit ```--invoice-pdfs-dir .``` alle PDFs generieren.


HTTP-Server (optional):

Nur als Referenz, funktioniert für mich, das authentisierungs Frontend und nginx config möchte ich hier nicht online stellen und supporten.

```bash
./vzev_http --data-folder ./data --config ./vzev_config.txt --port 8080
```
API: `GET /api/data?epoch=...&to=...` (Header `X-User-Email`)


## Lizenz

MIT — Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>