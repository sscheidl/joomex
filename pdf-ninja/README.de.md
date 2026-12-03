# PDF Ninja (Kurzfassung auf Deutsch)

Kleines Windows-Programm ohne Installation: Seiten eingescannter Schuldokumente ordnen und ausgewählte Stellen
dauerhaft weiß überdecken, bevor das Dokument weitergegeben wird (z. B. an eine externe Texterkennung).

**Stand: 0.1.0-alpha.1 – interne Testversion, nicht freigegeben.** Vor dem Einsatz mit echten personenbezogenen
Daten sind der Test am Schulrechner (`docs/SCHOOL_PC_ACCEPTANCE.md`) und die unabhängige Prüfung
(`docs/CODEX_REVIEW.md`) nötig.

**Lizenz:** PDF Ninja steht unter MIT. Die EXE enthält Qt, fest eingebunden unter der LGPL-3.0. Wer die EXE
weitergibt, gibt das Quellcode-Archiv desselben Builds (`PDF-Ninja-<Version>-corresponding-source.zip`) mit
(`docs/LICENSES.md`).

## Bedienung

* **Öffnen** (Strg+O, Ziehen auf das Fenster). Links nummerierte Miniaturen, Mitte die Seite.
* Seiten per Ziehen verschieben (auch mehrere), drehen (Strg+L/Strg+R), duplizieren (Strg+D), löschen (Entf, mit
  Rückfrage), Seiten aus weiteren PDFs einfügen. Alles mit Rückgängig (Strg+Z) / Wiederholen (Strg+Y).
* **Anonymisieren**: Schaltfläche anklicken, Rechtecke über die zu entfernenden Stellen ziehen. Rechtecke lassen
  sich auswählen, verschieben, in der Größe ändern und mit Entf löschen. Esc beendet das Werkzeug.
* **Speichern** (Strg+S oder Strg+Umschalt+S) legt immer eine neue Datei an, z. B. `Dokument_anonymisiert.pdf`;
  das Original wird nie überschrieben.

## Was beim Speichern passiert

* Seiten **mit** Rechtecken werden als Bild neu erzeugt (mindestens 300 dpi, verlustfrei); die markierten Stellen
  sind danach dauerhaft weiß. Text, OCR-Schicht, Kommentare, Links und Formularfelder dieser Seiten entfallen.
* Seiten **ohne** Rechtecke bleiben unverändert (nicht gerastert, Text bleibt durchsuchbar).
* Bei einer Anonymisierung werden außerdem Dokumentinformationen, Metadaten, Lesezeichen, Anhänge und ältere
  Dateiversionen entfernt; eine Prüfung stellt sicher, dass nichts von den ersetzten Seiten übrig bleibt.
* Die Datei wird zuerst als Zwischendatei im Zielordner geschrieben, wieder geöffnet, geprüft und erst dann
  umbenannt. Bei Fehlern bleiben Original und Ziel unverändert.

## Grenzen

Nur die markierten Rechtecke werden entfernt. Angaben an anderen Stellen, auf anderen Seiten oder im Dateinamen
muss man selbst prüfen; dasselbe Bild auf einer anderen Seite (z. B. ein Briefkopf) bleibt dort erhalten – das
Programm warnt davor. Verschlüsselte PDFs lassen sich ansehen, aber nicht speichern.

## Herunterladen (Browser, ohne eigene Build-Umgebung)

GitHub → **Actions** → **PDF Ninja (Windows)** → neuester erfolgreicher Lauf → **Artifacts**:
`PDF-Ninja-0.1.0-alpha.1-win-x64-internal` (nur die EXE) und `…-reports` (Prüfsumme, Build-Manifest, Testberichte,
Lizenzen). Prüfsumme vergleichen, dann auf einem zugelassenen Windows-Rechner starten. Blockiert die Schule das
Programm, keine Umgehung versuchen, sondern die IT um Freigabe bitten.
