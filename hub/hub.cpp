// OfficeWare Hub - the front door to OfficeWare.
//
// One window, all the apps. Which apps are available, and which version
// is the newest, comes from versions.txt on GitHub - NOT from this code.
// That is the whole point: when Sheets or Presenter ship, Jean just adds
// their version and download link to versions.txt and the Hub offers
// them, with no rebuild of the Hub.
//
// versions.txt looks like this:
//   suite=1.0.0
//   suite_url=https://github.com/jkoncza/OfficeWare/releases/download/suite-1.0.0/OfficeWare-Setup.exe
//   writer=1.0.0
//   writer_url=https://github.com/jkoncza/OfficeWare/releases/download/writer-1.0.0/OfficeWareWriter-Setup.exe
// An app with no version listed is "not yet available". An app with a
// version listed can be installed, opened, updated, or uninstalled
// from here. Uninstalling runs that app's own uninstaller
// (unins000.exe in the app's folder, put there by its installer).
//
// The Hub checks this repo for updates. It is Jean's friend's account
// (github.com/jkoncza). If the repo ever moves, change the username here
// and in versions.txt, then rebuild the Hub.
// (The test build overrides it with -DOFFICEWARE_UPDATE_URL=...)

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <windowsx.h>
#include <urlmon.h>
#include <shellapi.h>
#include <shlwapi.h>

#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "hub_versions.h"

// ------------------------------------------------------------------
// Settings.
// ------------------------------------------------------------------
#ifndef OFFICEWARE_UPDATE_URL
#define OFFICEWARE_UPDATE_URL \
    L"https://raw.githubusercontent.com/jkoncza/OfficeWare/main/versions.txt"
#endif

// The OfficeWare version this Hub was built as. The file
// officeware-version.txt (written by the installer) wins over this
// when it exists, so the Hub shows the version actually installed.
static const wchar_t* kSuiteVersion = L"1.0.0";
static const wchar_t* kSuiteVersionFile = L"officeware-version.txt";
static const wchar_t* kSuiteUninstaller = L"unins000.exe";

// ------------------------------------------------------------------
// Small helpers.
// ------------------------------------------------------------------
static std::wstring hubFolder()
{
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(NULL, path, MAX_PATH);
    std::wstring folder = path;
    const size_t slash = folder.find_last_of(L"\\/");
    if (slash != std::wstring::npos)
        folder = folder.substr(0, slash);
    return folder;
}

static std::wstring tempFilePath(const std::wstring& name)
{
    wchar_t dir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, dir);
    return std::wstring(dir) + name;
}

static bool fileExists(const std::wstring& path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static std::wstring readFirstLine(const std::wstring& path)
{
    std::ifstream in(narrow(path));
    if (!in)
        return L"";
    std::string line;
    if (!std::getline(in, line))
        return L"";
    std::wstring wide(line.begin(), line.end());
    return trim(wide);
}

static bool fileNonEmpty(const std::wstring& path)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    const DWORD size = GetFileSize(h, NULL);
    CloseHandle(h);
    return size != 0 && size != INVALID_FILE_SIZE;
}

static bool downloadFile(const std::wstring& url, const std::wstring& dest)
{
    // A download that leaves an empty file is a failed download:
    // URLDownloadToFile can report success while writing nothing.
    const HRESULT hr = URLDownloadToFileW(NULL, url.c_str(), dest.c_str(), 0, NULL);
    return SUCCEEDED(hr) && fileNonEmpty(dest);
}

// ------------------------------------------------------------------
// Apps. The rows are the suite's apps; whether each one is available
// and which version is newest comes from versions.txt, not from here.
// ------------------------------------------------------------------
struct AppInfo
{
    const wchar_t* key;         // "writer" - the versions.txt key
    const wchar_t* name;        // "Writer"
    const wchar_t* desc;        // "Write essays and documents."
    const wchar_t* iconFile;    // "writer.ico"
    wchar_t letter;             // 'W'
    const wchar_t* exeRel;      // L"Writer\\OfficeWareWriter.exe"
    const wchar_t* versionFile; // L"writer-version.txt"
    const wchar_t* uninsRel;    // L"Writer\\unins000.exe"
    const wchar_t* setupName;   // L"OfficeWareWriter-Setup.exe"

    std::wstring installedVersion{};
    std::wstring latestVersion{};
    std::wstring latestUrl{};
    std::wstring exePath{}; // empty when not installed
    bool installed = false;
};

static AppInfo g_apps[3] = {
    {.key = L"writer", .name = L"Writer", .desc = L"Write essays and documents.",
     .iconFile = L"writer.ico", .letter = L'W',
     .exeRel = L"Writer\\OfficeWareWriter.exe", .versionFile = L"writer-version.txt",
     .uninsRel = L"Writer\\unins000.exe", .setupName = L"OfficeWareWriter-Setup.exe"},
    {.key = L"sheets", .name = L"Sheets", .desc = L"Spreadsheets and tables.",
     .iconFile = L"sheets.ico", .letter = L'S',
     .exeRel = L"Sheets\\OfficeWareSheets.exe", .versionFile = L"sheets-version.txt",
     .uninsRel = L"Sheets\\unins000.exe", .setupName = L"OfficeWareSheets-Setup.exe"},
    {.key = L"presenter", .name = L"Presenter", .desc = L"Slides and presentations.",
     .iconFile = L"presenter.ico", .letter = L'P',
     .exeRel = L"Presenter\\OfficeWarePresenter.exe", .versionFile = L"presenter-version.txt",
     .uninsRel = L"Presenter\\unins000.exe", .setupName = L"OfficeWarePresenter-Setup.exe"},
};

static const int kAppCount = 3;

// ------------------------------------------------------------------
// State.
// ------------------------------------------------------------------
static HWND g_hwnd = NULL;
static HICON g_iconOffice = NULL;
static HICON g_icons[3] = {NULL, NULL, NULL};
static HFONT g_fontTitle = NULL;
static HFONT g_fontName = NULL;
static HFONT g_fontBody = NULL;
static HFONT g_fontSmall = NULL;

static std::wstring g_folder;
static std::wstring g_suiteVersion;      // installed, from officeware-version.txt
static std::wstring g_suiteLatest;       // from versions.txt
static std::wstring g_suiteUrl;          // from versions.txt
static bool g_suiteUpdateAvailable = false;
static bool g_checking = false;
static std::wstring g_status =
    L"Click \"Check for Updates\" to see if a newer OfficeWare is out.";

enum ButtonId
{
    BTN_NONE = 0,
    BTN_APP_WRITER = 1,
    BTN_APP_SHEETS = 2,
    BTN_APP_PRESENTER = 3,
    BTN_UNINSTALL_WRITER = 11,
    BTN_UNINSTALL_SHEETS = 12,
    BTN_UNINSTALL_PRESENTER = 13,
    BTN_CHECK = 21,
    BTN_UNINSTALL_SUITE = 22
};
static int g_hoverButton = BTN_NONE;
static int g_pressedButton = BTN_NONE;

// ------------------------------------------------------------------
// Layout. One function, so drawing and hit-testing always agree.
// Window client size is 560 x 600.
// ------------------------------------------------------------------
struct HubLayout
{
    RECT logo = {0, 0, 0, 0};
    RECT title = {0, 0, 0, 0};
    RECT subtitle = {0, 0, 0, 0};
    RECT versionLine = {0, 0, 0, 0};
    RECT rows[3] = {};
    RECT appButtons[3] = {};
    RECT uninstallLinks[3] = {};
    RECT checkButton = {0, 0, 0, 0};
    RECT uninstallSuiteButton = {0, 0, 0, 0};
    RECT status = {0, 0, 0, 0};
};

static HubLayout layout()
{
    HubLayout l;
    l.logo = {232, 16, 328, 112};
    l.title = {0, 120, 560, 152};
    l.subtitle = {0, 152, 560, 176};
    l.versionLine = {0, 176, 560, 196};
    for (int i = 0; i < kAppCount; ++i)
    {
        const int top = 204 + i * 96;
        l.rows[i] = {16, top, 544, top + 84};
        l.appButtons[i] = {424, top + 12, 528, top + 48};
        l.uninstallLinks[i] = {424, top + 54, 528, top + 74};
    }
    l.checkButton = {100, 496, 270, 532};
    l.uninstallSuiteButton = {290, 496, 460, 532};
    l.status = {16, 542, 544, 566};
    return l;
}

static bool insideRect(const RECT& r, int x, int y)
{
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

static int buttonAt(int x, int y)
{
    const HubLayout l = layout();
    for (int i = 0; i < kAppCount; ++i)
    {
        if (insideRect(l.appButtons[i], x, y))
            return BTN_APP_WRITER + i;
        if (g_apps[i].installed && insideRect(l.uninstallLinks[i], x, y))
            return BTN_UNINSTALL_WRITER + i;
    }
    if (insideRect(l.checkButton, x, y))
        return BTN_CHECK;
    if (insideRect(l.uninstallSuiteButton, x, y))
        return BTN_UNINSTALL_SUITE;
    return BTN_NONE;
}

// ------------------------------------------------------------------
// Install state: what is here, and what is newest.
// ------------------------------------------------------------------
static void refreshAllState()
{
    g_suiteVersion = readFirstLine(g_folder + L"\\" + kSuiteVersionFile);
    if (g_suiteVersion.empty())
        g_suiteVersion = kSuiteVersion;

    for (int i = 0; i < kAppCount; ++i)
    {
        AppInfo& app = g_apps[i];
        app.exePath.clear();
        const std::wstring installed = g_folder + L"\\" + app.exeRel;
        if (fileExists(installed))
            app.exePath = installed;
        else if (i == 0)
        {
            // Writer also runs beside the Hub while testing.
            const std::wstring beside = g_folder + L"\\OfficeWareWriter.exe";
            if (fileExists(beside))
                app.exePath = beside;
        }
        app.installed = !app.exePath.empty();
        app.installedVersion = readFirstLine(g_folder + L"\\" + app.versionFile);
    }

    g_suiteUpdateAvailable =
        !g_suiteLatest.empty() &&
        compareVersions(g_suiteLatest, g_suiteVersion) > 0;
}

static int appAction(const AppInfo& app)
{
    return decideAppAction(app.installed, app.installedVersion, app.latestVersion);
}

static std::wstring appButtonText(const AppInfo& app)
{
    switch (appAction(app))
    {
    case ACTION_INSTALL: return L"Install";
    case ACTION_OPEN: return L"Open";
    case ACTION_UPDATE: return L"Update";
    default: return L"Not yet available";
    }
}

static std::wstring appStatusText(const AppInfo& app)
{
    switch (appAction(app))
    {
    case ACTION_INSTALL:
        return L"Version " + app.latestVersion + L" available";
    case ACTION_OPEN:
        if (!app.installedVersion.empty())
            return L"Installed - version " + app.installedVersion;
        return L"Installed";
    case ACTION_UPDATE:
        return L"Update available - version " + app.latestVersion;
    default:
        return L"Not yet available";
    }
}

// ------------------------------------------------------------------
// Actions.
// ------------------------------------------------------------------
static void setStatus(const std::wstring& text)
{
    g_status = text;
    InvalidateRect(g_hwnd, NULL, TRUE);
    UpdateWindow(g_hwnd);
}

static bool runFile(const std::wstring& path)
{
    const HINSTANCE result = ShellExecuteW(
        NULL, L"open", path.c_str(), NULL, NULL, SW_SHOWNORMAL);
    return (INT_PTR)result > 32;
}

static void openApp(AppInfo& app)
{
    if (app.exePath.empty())
        return;
    if (!runFile(app.exePath))
    {
        std::wstring text = L"OfficeWare ";
        text += app.name;
        text += L" could not be opened.";
        MessageBoxW(g_hwnd, text.c_str(), app.name, MB_OK | MB_ICONERROR);
    }
}

static void showNotAvailable(const wchar_t* appName)
{
    std::wstring text = L"OfficeWare ";
    text += appName;
    text += L" is not yet available.";
    MessageBoxW(g_hwnd, text.c_str(), appName, MB_OK | MB_ICONINFORMATION);
}

static void installOrUpdateApp(AppInfo& app)
{
    if (app.latestUrl.empty())
    {
        std::wstring text = L"Click \"Check for Updates\" first, so OfficeWare knows where to get ";
        text += app.name;
        text += L".";
        MessageBoxW(g_hwnd, text.c_str(), app.name, MB_OK | MB_ICONINFORMATION);
        return;
    }
    setStatus(std::wstring(L"Downloading ") + app.name + L"...");
    const std::wstring dest = tempFilePath(app.setupName);
    if (!downloadFile(app.latestUrl, dest))
    {
        setStatus(L"Download failed. Check your internet connection and try again.");
        return;
    }
    setStatus(L"Starting the installer. Follow its steps.");
    if (!runFile(dest))
    {
        setStatus(L"The installer could not be started.");
        return;
    }
    setStatus(L"Installer running. OfficeWare will refresh when it finishes.");
}

static void uninstallApp(AppInfo& app)
{
    std::wstring text = L"Uninstall OfficeWare ";
    text += app.name;
    text += L"? This removes it from your PC.";
    const int answer = MessageBoxW(g_hwnd, text.c_str(), app.name,
                                   MB_YESNO | MB_ICONQUESTION);
    if (answer != IDYES)
        return;
    const std::wstring unins = g_folder + L"\\" + app.uninsRel;
    if (!fileExists(unins))
    {
        std::wstring msg = app.name;
        msg += L" was installed with OfficeWare, so it has no uninstaller of its own yet. "
               L"Update it from here once and it will get one - or use "
               L"\"Uninstall OfficeWare\" below to remove everything.";
        MessageBoxW(g_hwnd, msg.c_str(), app.name, MB_OK | MB_ICONINFORMATION);
        return;
    }
    setStatus(std::wstring(L"Uninstalling ") + app.name + L"...");
    if (!runFile(unins))
        setStatus(L"The uninstaller could not be started.");
}

static void updateSuite()
{
    if (g_suiteUrl.empty())
        return;
    setStatus(L"Downloading OfficeWare...");
    const std::wstring dest = tempFilePath(L"OfficeWare-Setup.exe");
    if (!downloadFile(g_suiteUrl, dest))
    {
        setStatus(L"Download failed. Check your internet connection and try again.");
        return;
    }
    setStatus(L"Starting the OfficeWare installer. Follow its steps.");
    if (!runFile(dest))
    {
        setStatus(L"The installer could not be started.");
        return;
    }
    // The installer replaces this Hub, so close it now.
    DestroyWindow(g_hwnd);
}

static void uninstallSuite()
{
    const int answer = MessageBoxW(
        g_hwnd,
        L"Uninstall all of OfficeWare? This removes the Hub, Writer, Sheets and Presenter.",
        L"OfficeWare", MB_YESNO | MB_ICONQUESTION);
    if (answer != IDYES)
        return;
    const std::wstring unins = g_folder + L"\\" + kSuiteUninstaller;
    if (!fileExists(unins))
    {
        MessageBoxW(g_hwnd,
                    L"OfficeWare's uninstaller was not found. Remove it from Windows Settings > Apps instead.",
                    L"OfficeWare", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (!runFile(unins))
    {
        MessageBoxW(g_hwnd, L"The uninstaller could not be started.",
                    L"OfficeWare", MB_OK | MB_ICONERROR);
        return;
    }
    // The uninstaller removes this Hub, so close it now.
    DestroyWindow(g_hwnd);
}

static void checkForUpdates()
{
    if (g_checking)
        return;
    g_checking = true;
    setStatus(L"Checking for updates...");
    const std::wstring dest = tempFilePath(L"officeware-versions.txt");
    DeleteFileW(dest.c_str());
    if (!downloadFile(OFFICEWARE_UPDATE_URL, dest))
    {
        g_checking = false;
        setStatus(L"Could not check for updates. Check your internet connection.");
        return;
    }
    std::map<std::wstring, std::wstring> versions;
    g_checking = false;
    if (!parseVersionsMap(dest, versions))
    {
        setStatus(L"Could not read the update list. Try again later.");
        return;
    }
    g_suiteLatest.clear();
    g_suiteUrl.clear();
    auto suiteIt = versions.find(L"suite");
    if (suiteIt != versions.end())
        g_suiteLatest = suiteIt->second;
    auto suiteUrlIt = versions.find(L"suite_url");
    if (suiteUrlIt != versions.end())
        g_suiteUrl = suiteUrlIt->second;
    for (int i = 0; i < kAppCount; ++i)
    {
        AppInfo& app = g_apps[i];
        app.latestVersion.clear();
        app.latestUrl.clear();
        auto it = versions.find(app.key);
        if (it != versions.end())
            app.latestVersion = it->second;
        auto urlIt = versions.find(std::wstring(app.key) + L"_url");
        if (urlIt != versions.end())
            app.latestUrl = urlIt->second;
    }
    refreshAllState();

    if (g_suiteUpdateAvailable)
    {
        setStatus(L"OfficeWare " + g_suiteLatest +
                  L" is available. Click \"Update OfficeWare\" to get it.");
        return;
    }
    // Name the apps with an update, or one that can be installed.
    std::wstring updates;
    std::wstring installs;
    for (int i = 0; i < kAppCount; ++i)
    {
        const int action = appAction(g_apps[i]);
        if (action == ACTION_UPDATE)
        {
            if (!updates.empty())
                updates += L" and ";
            updates += g_apps[i].name;
        }
        else if (action == ACTION_INSTALL)
        {
            if (!installs.empty())
                installs += L" and ";
            installs += g_apps[i].name;
        }
    }
    if (!updates.empty())
    {
        setStatus(updates + L" has an update. Click Update to get it.");
    }
    else if (!installs.empty())
    {
        setStatus(installs + L" is available. Click Install to get it.");
    }
    else
    {
        setStatus(L"You're up to date.");
    }
}

// ------------------------------------------------------------------
// Drawing.
// ------------------------------------------------------------------
static void fillRounded(HDC hdc, const RECT& r, COLORREF fill, COLORREF border)
{
    const HBRUSH brush = CreateSolidBrush(fill);
    const HPEN pen = CreatePen(PS_SOLID, 1, border);
    const HGDIOBJ oldBrush = SelectObject(hdc, brush);
    const HGDIOBJ oldPen = SelectObject(hdc, pen);
    RoundRect(hdc, r.left, r.top, r.right, r.bottom, 12, 12);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

static void drawCenteredText(HDC hdc, const std::wstring& text, const RECT& r, HFONT font, COLORREF color)
{
    const HFONT old = (HFONT)SelectObject(hdc, font);
    SetTextColor(hdc, color);
    SetBkMode(hdc, TRANSPARENT);
    RECT copy = r;
    DrawTextW(hdc, text.c_str(), (int)text.size(), &copy,
              DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    SelectObject(hdc, old);
}

static void drawLeftText(HDC hdc, const std::wstring& text, int x, int y, HFONT font, COLORREF color)
{
    const HFONT old = (HFONT)SelectObject(hdc, font);
    SetTextColor(hdc, color);
    SetBkMode(hdc, TRANSPARENT);
    TextOutW(hdc, x, y, text.c_str(), (int)text.size());
    SelectObject(hdc, old);
}

static void drawIconOrLetter(HDC hdc, HICON icon, const RECT& r, wchar_t letter, COLORREF letterColor)
{
    if (icon != NULL)
    {
        DrawIconEx(hdc, r.left, r.top, icon,
                   r.right - r.left, r.bottom - r.top, 0, NULL, DI_NORMAL);
        return;
    }
    // Fallback if the .ico file is missing: a red square with the letter.
    const HBRUSH brush = CreateSolidBrush(RGB(178, 34, 34));
    const HGDIOBJ oldBrush = SelectObject(hdc, brush);
    RoundRect(hdc, r.left, r.top, r.right, r.bottom, 10, 10);
    SelectObject(hdc, oldBrush);
    DeleteObject(brush);
    std::wstring s(1, letter);
    drawCenteredText(hdc, s, r, g_fontName, letterColor);
}

static void drawButton(HDC hdc, const RECT& r, const std::wstring& text, int id, bool blue)
{
    COLORREF fill = RGB(240, 240, 240);
    COLORREF border = RGB(200, 200, 200);
    COLORREF textColor = RGB(30, 30, 30);
    if (blue)
    {
        fill = RGB(0, 120, 215);
        border = RGB(0, 100, 190);
        textColor = RGB(255, 255, 255);
    }
    if (g_pressedButton == id)
        fill = blue ? RGB(0, 95, 180) : RGB(220, 220, 220);
    else if (g_hoverButton == id)
        fill = blue ? RGB(20, 135, 225) : RGB(228, 228, 228);
    fillRounded(hdc, r, fill, border);
    drawCenteredText(hdc, text, r, g_fontBody, textColor);
}

static void drawRow(HDC hdc, const AppInfo& app, HICON icon, const RECT& row,
                    const RECT& button, int buttonId, const RECT& uninstallLink,
                    int uninstallId)
{
    fillRounded(hdc, row, RGB(255, 255, 255), RGB(225, 225, 225));
    const RECT iconRect = {row.left + 16, row.top + 18, row.left + 64, row.top + 66};
    drawIconOrLetter(hdc, icon, iconRect, app.letter, RGB(255, 255, 255));
    drawLeftText(hdc, app.name, row.left + 80, row.top + 12, g_fontName, RGB(30, 30, 30));
    drawLeftText(hdc, app.desc, row.left + 80, row.top + 38, g_fontBody, RGB(110, 110, 110));
    drawLeftText(hdc, appStatusText(app), row.left + 80, row.top + 60, g_fontSmall, RGB(110, 110, 110));
    const int action = appAction(app);
    drawButton(hdc, button, appButtonText(app), buttonId,
               action == ACTION_INSTALL || action == ACTION_UPDATE);
    if (app.installed)
    {
        const COLORREF color = (g_hoverButton == uninstallId || g_pressedButton == uninstallId)
                                   ? RGB(30, 30, 30)
                                   : RGB(140, 140, 140);
        drawCenteredText(hdc, L"Uninstall", uninstallLink, g_fontSmall, color);
    }
}

static void onPaint()
{
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(g_hwnd, &ps);
    RECT client{};
    GetClientRect(g_hwnd, &client);
    const HBRUSH bg = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(hdc, &client, bg);
    DeleteObject(bg);

    const HubLayout l = layout();

    // Logo, title, and the installed OfficeWare version.
    if (g_iconOffice != NULL)
    {
        DrawIconEx(hdc, l.logo.left, l.logo.top, g_iconOffice, 96, 96, 0, NULL, DI_NORMAL);
    }
    else
    {
        fillRounded(hdc, l.logo, RGB(178, 34, 34), RGB(178, 34, 34));
        drawCenteredText(hdc, L"O", l.logo, g_fontTitle, RGB(255, 255, 255));
    }
    drawCenteredText(hdc, L"OfficeWare", l.title, g_fontTitle, RGB(30, 30, 30));
    drawCenteredText(hdc, L"Your OfficeWare apps, in one place.", l.subtitle, g_fontBody, RGB(110, 110, 110));
    drawCenteredText(hdc, L"OfficeWare version " + g_suiteVersion,
                     l.versionLine, g_fontSmall, RGB(110, 110, 110));

    // Rows.
    for (int i = 0; i < kAppCount; ++i)
    {
        drawRow(hdc, g_apps[i], g_icons[i], l.rows[i], l.appButtons[i],
                BTN_APP_WRITER + i, l.uninstallLinks[i], BTN_UNINSTALL_WRITER + i);
    }

    // Check for Updates / Update OfficeWare, and Uninstall OfficeWare.
    drawButton(hdc, l.checkButton,
               g_suiteUpdateAvailable ? L"Update OfficeWare" : L"Check for Updates",
               BTN_CHECK, g_suiteUpdateAvailable);
    drawButton(hdc, l.uninstallSuiteButton, L"Uninstall OfficeWare",
               BTN_UNINSTALL_SUITE, false);
    drawCenteredText(hdc, g_status, l.status, g_fontSmall, RGB(110, 110, 110));

    EndPaint(g_hwnd, &ps);
}

// ------------------------------------------------------------------
// Window.
// ------------------------------------------------------------------
static HFONT makeFont(int size, bool bold)
{
    return CreateFontW(-size, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL,
                       FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                       L"Segoe UI");
}

static HICON loadIconFile(const std::wstring& name, int size)
{
    const std::wstring path = g_folder + L"\\" + name;
    return (HICON)LoadImageW(NULL, path.c_str(), IMAGE_ICON,
                             size, size, LR_LOADFROMFILE);
}

static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_CREATE:
        g_fontTitle = makeFont(28, true);
        g_fontName = makeFont(16, true);
        g_fontBody = makeFont(13, false);
        g_fontSmall = makeFont(12, false);
        g_iconOffice = loadIconFile(L"officeware.ico", 96);
        for (int i = 0; i < kAppCount; ++i)
            g_icons[i] = loadIconFile(g_apps[i].iconFile, 48);
        refreshAllState();
        // Check for updates as soon as the window is up, so the rows
        // show the real Install/Open/Update state without the user
        // having to click "Check for Updates" first. The timer lets
        // the window paint once before the download blocks the UI.
        SetTimer(hwnd, 1, 500, NULL);
        return 0;

    case WM_TIMER:
        KillTimer(hwnd, 1);
        checkForUpdates();
        return 0;

    case WM_PAINT:
        onPaint();
        return 0;

    case WM_MOUSEMOVE:
    {
        const int hover = buttonAt(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        if (hover != g_hoverButton)
        {
            g_hoverButton = hover;
            InvalidateRect(hwnd, NULL, TRUE);
        }
        return 0;
    }

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT && g_hoverButton != BTN_NONE)
        {
            SetCursor(LoadCursorW(NULL, IDC_HAND));
            return TRUE;
        }
        break;

    case WM_LBUTTONDOWN:
    {
        const int hit = buttonAt(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        if (hit != BTN_NONE)
        {
            g_pressedButton = hit;
            SetCapture(hwnd);
            InvalidateRect(hwnd, NULL, TRUE);
        }
        return 0;
    }

    case WM_LBUTTONUP:
    {
        const int hit = buttonAt(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        const int pressed = g_pressedButton;
        g_pressedButton = BTN_NONE;
        ReleaseCapture();
        InvalidateRect(hwnd, NULL, TRUE);
        if (pressed != BTN_NONE && hit == pressed)
        {
            if (pressed >= BTN_APP_WRITER && pressed <= BTN_APP_PRESENTER)
            {
                AppInfo& app = g_apps[pressed - BTN_APP_WRITER];
                const int action = appAction(app);
                if (action == ACTION_NOT_AVAILABLE)
                    showNotAvailable(app.name);
                else if (action == ACTION_OPEN)
                    openApp(app);
                else
                    installOrUpdateApp(app);
            }
            else if (pressed >= BTN_UNINSTALL_WRITER && pressed <= BTN_UNINSTALL_PRESENTER)
            {
                uninstallApp(g_apps[pressed - BTN_UNINSTALL_WRITER]);
            }
            else if (pressed == BTN_CHECK)
            {
                if (g_suiteUpdateAvailable)
                    updateSuite();
                else
                    checkForUpdates();
            }
            else if (pressed == BTN_UNINSTALL_SUITE)
            {
                uninstallSuite();
            }
        }
        return 0;
    }

    case WM_SETFOCUS:
        // An installer or uninstaller may have just finished: re-read
        // what is installed.
        refreshAllState();
        InvalidateRect(hwnd, NULL, TRUE);
        return 0;

    case WM_DESTROY:
        if (g_fontTitle) DeleteObject(g_fontTitle);
        if (g_fontName) DeleteObject(g_fontName);
        if (g_fontBody) DeleteObject(g_fontBody);
        if (g_fontSmall) DeleteObject(g_fontSmall);
        if (g_iconOffice) DestroyIcon(g_iconOffice);
        for (int i = 0; i < kAppCount; ++i)
            if (g_icons[i]) DestroyIcon(g_icons[i]);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show)
{
    g_folder = hubFolder();

    const wchar_t* className = L"OfficeWareHub";
    WNDCLASSW wc{};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = instance;
    wc.lpszClassName = className;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassW(&wc);

    RECT windowRect = {0, 0, 560, 600};
    AdjustWindowRectEx(&windowRect, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                       FALSE, 0);
    const int width = windowRect.right - windowRect.left;
    const int height = windowRect.bottom - windowRect.top;
    const int x = (GetSystemMetrics(SM_CXSCREEN) - width) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - height) / 2;

    g_hwnd = CreateWindowExW(0, className, L"OfficeWare",
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                             x, y, width, height, NULL, NULL, instance, NULL);
    if (g_hwnd == NULL)
        return 0;

    ShowWindow(g_hwnd, show);
    UpdateWindow(g_hwnd);

    MSG msg{};
    while (GetMessageW(&msg, NULL, 0, 0))
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}
