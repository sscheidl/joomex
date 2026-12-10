# Markup Ninja im Browser – Anleitung für Mebis

Version 1.0.0 · Lernpaket nach SCORM 1.2 · für die Jahrgangsstufe 7

Diese Anleitung hat drei Teile: das Lernpaket im Kurs anlegen (Lehrkraft), mit Markup Ninja arbeiten und speichern
(Schülerinnen und Schüler) und eine kurze Abnahme vor dem ersten Einsatz (Lehrkraft).

## Die Dateien

| Datei | Wofür |
| --- | --- |
| `markup-ninja-scorm-1.0.0.zip` | Das Lernpaket. **Unverändert** hochladen, nicht entpacken. Es enthält das Übungsprojekt „Weltraum“. |
| `markup-ninja-beispielprojekt-1.0.0.zip` | Ein zweites Schülerprojekt („Schulgarten“: Startseite, drei Unterseiten, zwei Bilder, eine CSS-Datei). **Nicht** als Lernpaket hochladen, sondern als Datei in den Kurs legen; die Kinder öffnen es in Markup Ninja mit **Projekt öffnen …** (Teil 1b). |

SHA-256 zum Vergleich (zum Beispiel mit `Get-FileHash` unter Windows oder `shasum -a 256` auf dem Mac):

```
789d6efcc543fbc7b125c9fee1644e4fa720f3ef452ecb83eb0a1a6b06639dda  markup-ninja-scorm-1.0.0.zip
affee6123cc5ae5a62079746be22403411e9adce4c08b1c65184dd40d239267e  markup-ninja-beispielprojekt-1.0.0.zip
```

## Was das Lernpaket kann – und was nicht

- Es läuft im Browser (Windows, Mac, iPad). Nichts wird installiert, es gibt keine eigene Anmeldung und keinen Server.
- Die Lernplattform erfährt nur zwei Dinge: dass das Lernpaket gestartet wurde („unvollständig“) und – wenn die
  Schülerin oder der Schüler auf **Übung beenden** tippt und bestätigt – dass es abgeschlossen ist. Es gibt **keine
  Note, keine Zeitmessung**, und Markup Ninja liest keine Namen aus der Lernplattform.
- **Die Arbeit wird nicht in der Lernplattform gespeichert.** Markup Ninja zeigt deshalb selbst an:
  „Deine Änderungen bleiben nur in diesem geöffneten Projekt. Lade dein Projekt vor dem Schließen als ZIP herunter.
  Zum Weiterarbeiten öffnest du diese ZIP-Datei wieder.“
  Der Abschluss-Status ist keine Sicherung des Projekts.
- Abgabe: Wenn Sie die Projekte einsammeln wollen, legen Sie zusätzlich eine Aktivität zur Dateiabgabe an (in Moodle
  „Aufgabe“), in die die Kinder ihre heruntergeladene ZIP-Datei hochladen.

## Teil 1: Lernpaket im Kurs anlegen (Lehrkraft)

Die Schritte folgen der ByCS-Hilfe „Lernpaket anlegen“
(<https://www.bycs.de/hilfe-und-tutorials/lernplattform/lernpaket-anlegen/index.html>). Die Namen der weiteren
Einstellungen stammen aus der Moodle-Dokumentation „Lernpaket konfigurieren“
(<https://docs.moodle.org/de/Lernpaket_konfigurieren>); in Mebis können sie leicht anders heißen oder an anderer Stelle
stehen. Was hier nicht bestätigt war, ist allgemein beschrieben.

1. Im Kurs oben in der Leiste den Schalter neben **Bearbeiten** einschalten (Bearbeitungsmodus).
2. An der gewünschten Stelle auf das **Plus-Zeichen** klicken und **Aktivität oder Material** wählen.
3. **Lernpaket** suchen (Suchfeld oder **Alle**) und mit Doppelklick oder **Hinzufügen** auswählen.
4. Einen **Namen** eingeben, zum Beispiel „Markup Ninja – HTML üben“.
5. Im Bereich **Lernpaket** die Datei `markup-ninja-scorm-1.0.0.zip` in das Feld ziehen oder über das Datei-Symbol
   auswählen. Die ZIP-Datei **nicht** entpacken oder neu packen.
6. Über **Ausführliche Eingabe** die weiteren Einstellungen öffnen und so setzen:

   | Einstellung (Moodle-Bezeichnung) | Empfehlung | Warum |
   | --- | --- | --- |
   | **Lernpaket anzeigen** | **In neuem Fenster** *oder* aktuelles Fenster | Beides ist möglich. Geprüft ist in Mebis bisher nur **In neuem Fenster** am Windows-PC (Edge, Firefox): Das Programm startet und ist mit der Lernplattform verbunden. Das aktuelle Fenster und das iPad sind in Mebis noch nicht geprüft; bitte vor dem Einsatz mit der kurzen Abnahme in Teil 3 testen. Ein neues Fenster gibt am meisten Platz; dafür müssen Pop-ups erlaubt sein. |
   | **Breite und Höhe** | so groß wie möglich (Breite 100 %, Höhe mindestens 700 Pixel) | Markup Ninja braucht Platz für Code und Seite. In Moodle gilt laut Dokumentation eine Standardhöhe von 500 Pixeln – das ist zu klein. |
   | **Übersicht überspringen** | **Immer** | Das Paket hat nur ein Lernobjekt; die Kinder landen direkt in Markup Ninja. |
   | **Kursstruktur im Lernpaket anzeigen** / **Navigation anzeigen** | die Auswahl, bei der nichts angezeigt wird | Es gibt nur ein Lernobjekt; Struktur und Navigationsknöpfe nehmen nur Platz weg. |
   | **Bewertungsmethode** | **Zahl der Lernobjekte** | Markup Ninja meldet keine Punkte. |
   | **Zahl der Versuche** | unbegrenzt | Die Kinder öffnen das Paket mehrmals (Weiterarbeiten mit ihrer ZIP-Datei). |
   | **Neuen Versuch erzwingen** | Nein | Sonst zählt jeder Start als neuer Versuch. |
   | **Abschluss einfordern** | **Nein** | Bei „Ja“ setzt die Lernplattform den Abschluss selbst, auch ohne **Übung beenden**. |
   | **Automatische Fortsetzung** | Nein | Nicht nötig bei einem Lernobjekt. |
   | **Aktivitätsabschluss** (unter den weiteren Einstellungen) | Abschluss, wenn das Lernpaket den Status „abgeschlossen“ meldet | So entspricht der Haken im Kurs dem Tippen auf **Übung beenden**. Die genaue Bezeichnung der Bedingung bitte in Mebis nachsehen. |

7. **Speichern und anzeigen** (oder **Speichern und zum Kurs.**).
8. Mit **Start** testen – am besten in der Rolle oder Ansicht als Schüler (siehe Teil 3).

## Teil 1b: Ein Projekt als ZIP-Datei bereitstellen (Lehrkraft)

Das Lernpaket enthält nur das Übungsprojekt „Weltraum“. Jedes weitere Projekt – das Beispielprojekt „Schulgarten“
oder ein eigenes – geben Sie den Kindern als **ZIP-Datei**. Die Kinder öffnen es in Markup Ninja mit
**Projekt öffnen …** (Teil 2, „Ein Projekt von der Lehrkraft öffnen“). Das Lernpaket selbst bleibt unverändert.

### ZIP-Datei in den Kurs legen

1. Bearbeitungsmodus einschalten, beim **Plus-Zeichen** **Aktivität oder Material** wählen.
2. Ein Material zum Bereitstellen einer Datei wählen (in Moodle heißt es „Datei“) und die ZIP-Datei hochladen.
3. Die ZIP-Datei **nicht entpacken** lassen. Moodle bietet bei ZIP-Dateien manchmal an, sie zu entpacken (etwa in
   einem Verzeichnis-Material) – dann bekommen die Kinder einzelne Dateien statt eines Projekts.
4. Einen Namen geben, der zum Lernpaket passt, zum Beispiel „Schulgarten – Projekt zum Öffnen in Markup Ninja“, und
   speichern.
5. Selbst ausprobieren: ZIP-Datei herunterladen, das Lernpaket starten, **Projekt öffnen …** →
   **ZIP-Datei auswählen …**. Unten links steht dann „Projekt geöffnet: …“.

Die genauen Bezeichnungen und Anzeigeoptionen des Materials in Mebis waren beim Schreiben nicht geprüft.

### Ein eigenes Projekt vorbereiten

Ein Projekt, das Markup Ninja öffnet, erfüllt diese Regeln (Markup Ninja nennt beim Öffnen genau, welche Regel
verletzt ist):

| Regel | Einzelheiten |
| --- | --- |
| Startseite | `index.html` liegt direkt im Projekt (nicht in einem Unterordner). |
| Erlaubte Dateien | HTML (`.html`, `.htm`), CSS (`.css`), Bilder PNG, JPEG, GIF, WebP. Keine Skripte, SVG, Schriftarten, Videos, PDF oder Office-Dateien. |
| CSS | ohne `@import`, `url()` und `@font-face`. Die CSS-Datei können die Kinder nur ansehen. |
| Text | in UTF-8 gespeichert (das schreiben heutige Editoren von selbst). |
| Größe | höchstens 50 Dateien; ZIP-Datei höchstens 20 MB; alle Dateien zusammen höchstens 30 MB; jede Seite und CSS-Datei höchstens 1 MB; jedes Bild höchstens 5 MB. |
| Namen | Groß- und Kleinschreibung zählt wie im Internet. Zwei Dateien, die sich nur darin unterscheiden, gehen nicht. Am einfachsten für Kinder: kleine Buchstaben, Ziffern und „-“, ohne Leerzeichen und Umlaute (zum Beispiel `kraeuter-und-tee.html`). |
| Adressen | relativ zur Seite, zum Beispiel `bilder/hund.png` oder `../index.html`; nichts aus dem Internet einbinden. |

So entsteht die ZIP-Datei:

- **Windows:** den Projektordner rechts anklicken → **Senden an** → **ZIP-komprimierter Ordner** (je nach
  Windows-Version auch „In ZIP-Datei komprimieren“).
- **Mac:** den Projektordner mit gedrückter Ctrl-Taste anklicken → **Komprimieren**.
- **Markup Ninja für Windows:** ein dort bearbeitetes Projekt ist ein Ordner und wird genauso gepackt.

Ein Ordner um das ganze Projekt herum stört nicht: Markup Ninja nimmt dann diesen Ordner als Projekt. Dateien, die
Mac und Windows selbst anlegen (`__MACOSX`, `.DS_Store`, `Thumbs.db`), werden übergangen.

Prüfen Sie die ZIP-Datei einmal, indem Sie sie selbst im Lernpaket öffnen.

## Teil 2: Arbeiten und speichern (für Schülerinnen und Schüler)

### Starten

Das Lernpaket im Kurs öffnen. Markup Ninja startet mit dem Übungsprojekt **Weltraum** und zeigt den
**Arbeitsauftrag** (jederzeit wieder über **Auftrag**).

### Der Bildschirm

- Links die **Projektliste**: Seiten (📄), Bilder (🖼) und die CSS-Datei (🎨, nur lesen).
- In der Mitte der **HTML-Code** mit Zeilennummern und Farben.
- Rechts **deine Seite**. Dort kannst du auch direkt schreiben.
- Oben **Code – Beides – Seite**: Auf dem iPad im Hochformat siehst du Code oder Seite; tippe zum Wechseln.
- **Ansehen**: zeigt deine Seite wie im Browser. Dort kannst du Links antippen und so zwischen deinen Seiten wechseln.
- Unten erscheinen **Hinweise zu Adressen**, wenn ein Bild oder Link nicht gefunden wird. Markup Ninja verbessert
  nichts selbst – du prüfst den Namen, den Ordner und die Groß- und Kleinschreibung.

### Bilder einfügen

**Bild einfügen** wählt ein Bild (PNG, JPEG, GIF oder WebP, höchstens 5 MB). Es kommt in den Ordner `bilder/`, und die
richtige Adresse wird eingefügt. Gibt es den Namen schon, bekommt das neue Bild einen neuen Namen (zum Beispiel
`katze-2.png`); kein Bild wird überschrieben.

### Speichern = Projekt herunterladen

1. Auf **Projekt herunterladen** tippen (am Computer auch Strg+S bzw. Cmd+S).
2. Die ZIP-Datei landet in deinen **Downloads**.
   - **iPad:** in der App **Dateien** unter **Downloads** (je nach Einstellung von Safari auch an einem anderen Ort).
     Safari fragt manchmal vorher, ob die Datei geladen werden soll – dann **Laden** antippen.
   - **Windows/Mac:** im Ordner **Downloads**.
3. Neben dem Dateinamen steht danach „heruntergeladen“. Steht dort „nicht heruntergeladen“, sind neue Änderungen noch
   nicht gesichert.
4. Schau nach, ob die Datei wirklich in deinen Downloads ist. Der Browser meldet Markup Ninja nicht, ob das
   Speichern geklappt hat. Bevor du ein anderes Projekt öffnest, fragt Markup Ninja deshalb: **Ist deine ZIP-Datei
   gespeichert?** Tippe nur auf **Ja**, wenn du die Datei gefunden hast.

**Wichtig:** Wenn du das Fenster schließt, ohne herunterzuladen, ist deine Arbeit weg. Die Lernplattform speichert
deine Seiten nicht.

### Ein Projekt von der Lehrkraft öffnen

1. Im Kurs die ZIP-Datei des Projekts antippen und herunterladen. **Nicht entpacken.**
2. Das Lernpaket öffnen.
3. **Projekt öffnen …** → **ZIP-Datei auswählen …** → die ZIP-Datei wählen.
   - **iPad:** in **Dateien** unter **Downloads**.
   - **Windows:** im Ordner **Downloads** die Datei mit dem Reißverschluss-Symbol (nicht den gleichnamigen Ordner,
     falls du sie entpackt hast).
   - **Mac:** Safari packt ZIP-Dateien beim Herunterladen manchmal automatisch aus; dann liegt in **Downloads** ein
     Ordner statt der ZIP-Datei. Den Ordner mit gedrückter Ctrl-Taste anklicken → **Komprimieren**, und die neue
     ZIP-Datei wählen.
4. Unten links steht „Projekt geöffnet: …“, links siehst du die Dateien des Projekts.

Hattest du schon etwas geändert, fragt Markup Ninja vorher, ob du dein bisheriges Projekt herunterladen willst.

### Weiterarbeiten

1. Das Lernpaket wieder öffnen.
2. **Projekt öffnen …** → **ZIP-Datei auswählen …** → deine ZIP-Datei wählen (auf dem iPad: **Dateien** →
   **Downloads**).
3. Weiterarbeiten. Am Ende wieder herunterladen.

### Fertig

1. **Projekt herunterladen** und – wenn gewünscht – die ZIP-Datei bei der Abgabe-Aufgabe hochladen.
2. **Übung beenden** antippen und bestätigen. Danach kannst du nichts mehr ändern; herunterladen geht weiter.

## Teil 3: Kurze Abnahme vor dem ersten Einsatz (Lehrkraft)

Dieser Test ersetzt keine fehlende Programmierung; er prüft das fertige Paket in Ihrer Mebis-Umgebung und auf dem
iPad. Die automatischen Tests liefen nur im Browser Chromium mit einer nachgebauten Lernplattform (siehe
`TEST_REPORT.md`); Mebis, Safari und das iPad sind dort **nicht gemessen**.

1. ZIP als Lernpaket in einen Testkurs hochladen und als Lernender öffnen.
2. Auf Start- und Unterseite Bilder und CSS prüfen; zwei interne Links benutzen (mit **Ansehen**).
3. Einen Text im Code und einen Text visuell (rechts auf der Seite) ändern, Seite wechseln und zurückkehren.
4. Ein Bild hinzufügen und das vollständige Projekt als ZIP herunterladen.
5. Lernpaket neu öffnen, Projekt-ZIP importieren und die Änderungen kontrollieren.
6. „Übung beenden“ bestätigen; anschließend im LMS-Bericht den Abschluss kontrollieren.
7. Die Schritte 1 bis 5 zusätzlich in Safari auf dem iPad durchführen, insbesondere Download und Dateiauswahl.

Bitte notieren: Datum, Mebis-Kurs (ohne Namen von Personen), Gerät und Version (zum Beispiel „iPad, iPadOS 26.x,
Safari“), die gewählte Einstellung bei **Lernpaket anzeigen**, und je Schritt „geht“ oder „geht nicht“ mit einer
kurzen Beschreibung. Damit lässt sich `TEST_REPORT.md` ergänzen.

## Wenn etwas nicht klappt

| Beobachtung | Was hilft |
| --- | --- |
| Rote Meldung „Markup Ninja konnte nicht starten“ | Das Programm ist nicht gestartet. Die Meldung nennt, was der Browser dazu gemeldet hat. Bitte ein Bildschirmfoto davon an die Entwicklung geben; das Projekt-ZIP ist davon nicht betroffen. |
| Nur Knöpfe, oben keine Versionsnummer, links „Kein Projekt“, rechts „Einen Moment …“ | Das Programm ist nicht gestartet, und auch die Startprüfung kam nicht zum Zug. Wie oben: Bildschirmfoto an die Entwicklung, am PC zusätzlich die Konsole der Entwicklerwerkzeuge (F12). |
| „Ohne Verbindung zur Lernplattform“ | Das Paket wurde nicht als Lernpaket geöffnet (zum Beispiel direkt als Datei). Arbeiten und Herunterladen gehen trotzdem; **Übung beenden** fehlt. |
| „Lernplattform: keine Verbindung“ | Die Lernplattform hat den Start nicht angenommen. Arbeiten und Herunterladen gehen; das Lernpaket neu öffnen. |
| „Abschluss nicht gemeldet“ | Die Lernplattform hat den Abschluss nicht angenommen (die Meldung nennt den Fehlercode). Noch einmal versuchen; das Projekt vorher herunterladen. |
| Fenster zu klein | **Breite und Höhe** vergrößern oder **In neuem Fenster** wählen. |
| Neues Fenster öffnet sich nicht | Pop-ups für Mebis erlauben oder das aktuelle Fenster wählen. |
| „Projekt nicht geöffnet“ beim Öffnen einer ZIP-Datei | Der Grund steht in der Meldung (zum Beispiel keine `index.html`, eine Datei, die nicht zu einem Projekt gehört, oder zu groß). Das bisherige Projekt bleibt unverändert. |
| Statt einer ZIP-Datei gibt es nur einen Ordner (Mac) | Safari hat die ZIP-Datei ausgepackt. Den Ordner wieder komprimieren (Teil 2, „Ein Projekt von der Lehrkraft öffnen“). |
| Eine CSS-Datei wird abgelehnt | CSS-Dateien mit `@import`, Schriftarten oder `url()` unterstützt Version 1 nicht. |
