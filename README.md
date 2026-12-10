# OfficeWare

OfficeWare is a set of apps for students. One installer, one Hub, and
the apps inside it. The current versions are **suite 1.0.0** and
**Writer 1.0.1** (smooth scrolling).

| App | Status | Logo |
| --- | --- | --- |
| Writer | Works now. Write essays and documents, save as `.owdoc`, export to Word (`.docx`). | Red chair, light blue **W** |
| Sheets | Not yet available. | Red chair, yellow **S** |
| Presenter | Not yet available (far future). | Red chair, light red **P** |

The Hub (`OfficeWare.exe`) is the front door: it lists all three apps,
shows the OfficeWare version you have, and lets you install, open,
update, or uninstall each app. The installer (`OfficeWare-Setup.exe`)
is the only thing people need to get started: it gives them the Hub,
and the Hub gets the apps.

## Layout

```
OfficeWare/
  README.md            this file
  versions.txt         the update list the Hub checks (versions + download links)
  logos/               the chair logos: officeware, writer, sheets, presenter (.ico + 256px .png)
  hub/                 the Hub app (hub.cpp, hub_versions.h) + build.bat + screenshots
  installer/           the Inno Setup scripts + version files
    officeware.iss         the suite installer (the Hub)
    writer.iss             the Writer-only installer (what the Hub downloads)
    officeware-version.txt the suite version (1.0.0)
    writer-version.txt     the Writer version (1.0.1)
  writer/              Writer source (writer.cpp, writer.h, main.cpp, ow_graphics.*, spelldict.h)
```

## How the Hub knows what is available (no rebuild needed)

The Hub reads `versions.txt` from the repo every time you click
"Check for Updates". An app with a version listed there is offered
(Install / Open / Update). An app with no version listed shows
"not yet available". So when Sheets ships, just add these two lines
to `versions.txt` and the Hub offers it — no Hub rebuild:

```
sheets=1.0.0
sheets_url=https://github.com/jkoncza/OfficeWare/releases/download/sheets-1.0.0/OfficeWareSheets-Setup.exe
```

The same goes for Presenter, and for a new OfficeWare version
(`suite=` + `suite_url=`).

The Hub checks for updates at
`https://raw.githubusercontent.com/jkoncza/OfficeWare/main/versions.txt`.
That is Jean's friend's GitHub account (`github.com/jkoncza`). If the
repo ever moves to a different account, change the username in
`hub/hub.cpp` (the `OFFICEWARE_UPDATE_URL` line) and in
`versions.txt`, then rebuild the Hub.

## Build it (on your PC)

You need MSYS2 UCRT64 (for Writer and the Hub) and Inno Setup 6
(free, from jrsoftware.org/isdl.php) for the installers.

```bat
REM 1. Writer (from the writer folder)
g++ -std=c++20 -O2 -DNDEBUG -municode -mwindows -static -static-libgcc -static-libstdc++ -o OfficeWareWriter.exe main.cpp writer.cpp ow_graphics.cpp Writer.res -lgdi32 -luser32 -lcomdlg32 -lwinspool -lshell32 -lole32 -loleaut32 -luuid -lshlwapi -lcomctl32 -lgdiplus

REM 2. Hub (from the hub folder)
g++ -std=c++20 -O2 -DNDEBUG -municode -mwindows -static -static-libgcc -static-libstdc++ -o OfficeWare.exe hub.cpp -lgdi32 -luser32 -lshell32 -lurlmon

REM 3. Installers: open installer\officeware.iss and installer\writer.iss
REM    in Inno Setup Compiler and press Compile (F9) on each.
REM    They make OfficeWare-Setup.exe and OfficeWareWriter-Setup.exe.
```

There are also `build.bat` files in the `writer` and `hub` folders
with the same commands in them.

## How a Writer update reaches people

1. Fix Writer, bump the version (for example `1.0.0` -> `1.1.0`).
2. Rebuild Writer and the Writer installer
   (change `MyAppVersion` in `writer.iss` to match).
3. Update `installer/writer-version.txt` to the new version.
4. On GitHub, make a Release called `writer-1.1.0` and upload
   `OfficeWareWriter-Setup.exe` to it.
5. Update `versions.txt` in the repo:
   ```
   writer=1.1.0
   writer_url=https://github.com/jkoncza/OfficeWare/releases/download/writer-1.1.0/OfficeWareWriter-Setup.exe
   ```
6. People who have OfficeWare click "Check for Updates" in the Hub,
   see Writer 1.1.0, click Update, and the installer runs and upgrades
   Writer in place. The Hub itself does not need rebuilding for this.

## How a new OfficeWare version reaches people

1. Bump the suite version (for example `1.0.0` -> `1.1.0`).
2. Rebuild the Hub and the suite installer
   (change `MyAppVersion` in `officeware.iss` to match).
3. Update `installer/officeware-version.txt` to the new version.
4. On GitHub, make a Release called `suite-1.1.0` and upload
   `OfficeWare-Setup.exe` to it.
5. Update `versions.txt` in the repo:
   ```
   suite=1.1.0
   suite_url=https://github.com/jkoncza/OfficeWare/releases/download/suite-1.1.0/OfficeWare-Setup.exe
   ```
6. People click "Check for Updates" and the button becomes
   "Update OfficeWare", which downloads the new installer and runs it.

## What is tested

- The Hub was built and run here: Writer opens from it, Sheets says
  "OfficeWare Sheets is not yet available.", Presenter says
  "OfficeWare Presenter is not yet available.", and a failed update
  check says so instead of crashing. The version logic (comparing
  `1.1.0` vs `1.0.0`, reading `versions.txt` into a list, and deciding
  Install / Open / Update / Not available for each app) passed 27/27
  unit tests, including the case where Sheets appears in
  `versions.txt` and the Hub offers it with no rebuild.
- One thing still needs a real PC to prove: the actual download of
  the installer from GitHub, because the test machine here cannot
  download files from a Windows program at all. The Hub uses the
  normal Windows download call for it, and the rest of the flow is
  proven, but try "Check for Updates" yourself once the repo is live
  and tell me what it says.
