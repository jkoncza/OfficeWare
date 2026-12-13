# OfficeWare

OfficeWare is a small set of office apps made for students. It is for
writing essays and doing homework without the bloat: no subscription,
no account to sign into, and it works offline. You install one thing,
the Hub, and the Hub installs the apps you want and keeps them updated.

There are three apps:

- **Writer** — write essays and documents. It looks and feels like the
  word processors you already know, with a ribbon, spellcheck, pictures,
  headers and footers, and smooth scrolling. Your work saves as a
  `.owdoc` file, and when you need to hand something in, you can export
  it to a Word (`.docx`) file your teacher can open.
- **Sheets** — spreadsheets for homework, budgets, and lists. Formulas
  like `SUM`, `AVERAGE`, `IF`, and `VLOOKUP`, cell styles, formatting,
  sorting, and find and replace. Your work saves as a `.owsheet` file,
  and you can export to Excel (`.xlsx`) or CSV.
- **Presenter** — slides, coming later.

OfficeWare runs on Windows. The current versions are **suite 1.0.0**,
**Writer 1.0.1** (smooth scrolling), and **Sheets 1.0.0**.

| App | Status | Logo |
| --- | --- | --- |
| Writer | Works now. Essays and documents, save as `.owdoc`, export to Word (`.docx`). | Red chair, light blue **W** |
| Sheets | Works now. Spreadsheets, save as `.owsheet`, export to Excel (`.xlsx`) and CSV. Yellow themed. | Red chair, yellow **S** |
| Presenter | Not yet available (far future). | Red chair, light red **P** |

## How you get it

The installer (`OfficeWare-Setup.exe`) is the only thing you need to
get started. It gives you the Hub (`OfficeWare.exe`), and the Hub is
the front door: it lists all three apps, shows the OfficeWare version
you have, and lets you install, open, update, or uninstall each app.
The Hub checks for updates on its own when it opens, so new versions
just show up as an Update button.

Saved files behave the way you expect: a `.owdoc` file shows the Writer
icon and opens in Writer when you double-click it, and a `.owsheet`
file does the same with Sheets. Each app registers its own file type,
so this works even before the app is installed through the Hub.

## Layout

```
OfficeWare/
  README.md            this file
  versions.txt         the update list the Hub checks (versions + download links)
  logos/               the chair logos: officeware, writer, sheets, presenter (.ico + 256px .png)
  hub/                 the Hub app (hub.cpp, hub_versions.h) + build.bat + screenshots
  installer/           the Inno Setup scripts
    officeware.iss         the suite installer (the Hub)
    writer.iss             the Writer-only installer (what the Hub downloads)
    sheets.iss             the Sheets-only installer (what the Hub downloads)
    (no version text files here: each installer writes its own
     version file - writer-version.txt / sheets-version.txt /
     officeware-version.txt - from its MyAppVersion when it
     installs, so the installed version can never go stale)
  writer/              Writer source (writer.cpp, writer.h, main.cpp, ow_graphics.*, spelldict.h)
  sheets/              Sheets source (sheets.cpp, sheets.h, main.cpp, ow_graphics.*, build.bat, BUILD_LOG.md, screenshots/)
```

## How the Hub knows what is available (no rebuild needed)

The Hub reads `versions.txt` from the repo when it opens and when you
click "Check for Updates". An app with a version listed there is
offered (Install / Open / Update). An app with no version listed shows
"not yet available". So when an app ships, just add its two lines to
`versions.txt` and the Hub offers it — no Hub rebuild. For Sheets:

```
sheets=1.0.0
sheets_url=https://github.com/jkoncza/OfficeWare/releases/download/sheets-1.0.0/OfficeWareSheets-Setup.exe
```

The same goes for Presenter, and for a new OfficeWare version
(`suite=` + `suite_url=`). Only add an app's lines after its GitHub
Release exists, or the Hub's download link points at nothing.

The Hub checks for updates at
`https://raw.githubusercontent.com/jkoncza/OfficeWare/main/versions.txt`.
That is Jean's friend's GitHub account (`github.com/jkoncza`). If the
repo ever moves to a different account, change the username in
`hub/hub.cpp` (the `OFFICEWARE_UPDATE_URL` line) and in
`versions.txt`, then rebuild the Hub.

## Build it (on your PC)

You need MSYS2 UCRT64 (for the apps and the Hub) and Inno Setup 6
(free, from jrsoftware.org/isdl.php) for the installers.

```bat
REM 1. Writer (from the writer folder)
g++ -std=c++20 -O2 -DNDEBUG -municode -mwindows -static -static-libgcc -static-libstdc++ -o OfficeWareWriter.exe main.cpp writer.cpp ow_graphics.cpp Writer.res -lgdi32 -luser32 -lcomdlg32 -lwinspool -lshell32 -lole32 -loleaut32 -luuid -lshlwapi -lcomctl32 -lgdiplus

REM 2. Sheets (from the sheets folder, or just run build.bat there)
g++ -std=c++20 -O2 -DNDEBUG -municode -mwindows -static -static-libgcc -static-libstdc++ -o OfficeWareSheets.exe main.cpp sheets.cpp ow_graphics.cpp Sheets.res -lgdi32 -luser32 -lcomdlg32 -lwinspool -lshell32 -lole32 -loleaut32 -luuid -lshlwapi -lcomctl32 -lgdiplus -ladvapi32

REM 3. Hub (from the hub folder, or just run build.bat there)
g++ -std=c++20 -O2 -DNDEBUG -municode -mwindows -static -static-libgcc -static-libstdc++ -o OfficeWare.exe hub.cpp -lgdi32 -luser32 -lshell32 -lurlmon

REM 4. Installers: open installer\officeware.iss, installer\writer.iss,
REM    and installer\sheets.iss in Inno Setup Compiler and press
REM    Compile (F9) on each. They make OfficeWare-Setup.exe,
REM    OfficeWareWriter-Setup.exe, and OfficeWareSheets-Setup.exe.
```

## How a Writer update reaches people

1. Fix Writer, bump the version (for example `1.0.0` -> `1.1.0`).
2. Rebuild Writer and the Writer installer
   (change `MyAppVersion` in `writer.iss` to match - that is the
   only place the version lives now, the installer writes
   `writer-version.txt` itself when it installs).
3. On GitHub, make a Release called `writer-1.1.0` and upload
   `OfficeWareWriter-Setup.exe` to it.
4. Update `versions.txt` in the repo:
   ```
   writer=1.1.0
   writer_url=https://github.com/jkoncza/OfficeWare/releases/download/writer-1.1.0/OfficeWareWriter-Setup.exe
   ```
5. People who have OfficeWare open the Hub, see Writer 1.1.0, click
   Update, and the installer runs and upgrades Writer in place. The
   Hub itself does not need rebuilding for this.

## How a Sheets update reaches people

Same as Writer, with the Sheets names:

1. Fix Sheets, bump the version (for example `1.0.0` -> `1.0.1`).
2. Rebuild Sheets and the Sheets installer
   (change `MyAppVersion` in `sheets.iss` to match - that is the
   only place the version lives now, the installer writes
   `sheets-version.txt` itself when it installs).
3. On GitHub, make a Release called `sheets-1.0.1` and upload
   `OfficeWareSheets-Setup.exe` to it.
4. Update `versions.txt` in the repo:
   ```
   sheets=1.0.1
   sheets_url=https://github.com/jkoncza/OfficeWare/releases/download/sheets-1.0.1/OfficeWareSheets-Setup.exe
   ```
5. People who have OfficeWare open the Hub, see Sheets 1.0.1, click
   Install or Update, and the installer runs. The Hub itself does not
   need rebuilding for this. The first Sheets release is
   `sheets-1.0.0` (same steps, version 1.0.0).

## How a new OfficeWare version reaches people

1. Bump the suite version (for example `1.0.0` -> `1.1.0`).
2. Rebuild the Hub and the suite installer
   (change `MyAppVersion` in `officeware.iss` to match - that is
   the only place the version lives now, the installer writes
   `officeware-version.txt` itself when it installs).
3. On GitHub, make a Release called `suite-1.1.0` and upload
   `OfficeWare-Setup.exe` to it.
4. Update `versions.txt` in the repo:
   ```
   suite=1.1.0
   suite_url=https://github.com/jkoncza/OfficeWare/releases/download/suite-1.1.0/OfficeWare-Setup.exe
   ```
5. People open the Hub and the button becomes "Update OfficeWare",
   which downloads the new installer and runs it.

## What is tested

- The Hub was built and run here: Writer opens from it, Presenter says
  "OfficeWare Presenter is not yet available.", and a failed update
  check says so instead of crashing. Sheets is built and tested here
  (see sheets/BUILD_LOG.md); the Hub offers it the moment `sheets=`
  appears in `versions.txt`, which the unit test already proves (Sheets
  appearing in `versions.txt` makes the Hub offer Install with no
  rebuild). The version logic (comparing `1.1.0` vs `1.0.0`, reading
  `versions.txt` into a list, and deciding Install / Open / Update /
  Not available for each app) passed 27/27 unit tests.
- The full update flow is proven on a real PC: the Hub found the
  Writer 1.0.1 update, downloaded the installer from GitHub, installed
  it, and then correctly showed Writer as up to date.
