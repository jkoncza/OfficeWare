// OfficeWare Hub - version-file helpers.
//
// Shared by hub.cpp and the unit test (test_versions.cpp), so the test
// checks the exact code the Hub runs. Plain standard C++ only, so the
// unit test can also build and run on Linux.
#pragma once

#include <fstream>
#include <map>
#include <string>
#include <vector>

static std::wstring trim(const std::wstring& s)
{
    const wchar_t* ws = L" \t\r\n";
    const size_t first = s.find_first_not_of(ws);
    if (first == std::wstring::npos)
        return L"";
    const size_t last = s.find_last_not_of(ws);
    return s.substr(first, last - first + 1);
}

// Wide string to narrow string (these paths and version files are
// ASCII). Lets the file code stay portable instead of depending on
// std::filesystem::path.
static std::string narrow(const std::wstring& s)
{
    std::string out;
    out.reserve(s.size());
    for (wchar_t c : s)
        out.push_back(c < 128 ? static_cast<char>(c) : '?');
    return out;
}

// One dotted version piece ("1", "10") as a number, read by hand so
// this stays portable (no _wtoi).
static int versionPart(const std::wstring& piece)
{
    int value = 0;
    for (wchar_t c : piece)
    {
        if (c < L'0' || c > L'9')
            break;
        value = value * 10 + (c - L'0');
    }
    return value;
}

// Compare dotted versions ("1.1" vs "1.0", "1.10" vs "1.9").
// Returns -1 if a < b, 0 if equal, 1 if a > b.
static int compareVersions(const std::wstring& a, const std::wstring& b)
{
    auto parts = [](const std::wstring& v)
    {
        std::vector<int> out;
        size_t start = 0;
        while (start <= v.size())
        {
            const size_t dot = v.find(L'.', start);
            const std::wstring piece =
                v.substr(start, dot == std::wstring::npos
                                    ? std::wstring::npos
                                    : dot - start);
            out.push_back(versionPart(piece));
            if (dot == std::wstring::npos)
                break;
            start = dot + 1;
        }
        return out;
    };
    const std::vector<int> pa = parts(a);
    const std::vector<int> pb = parts(b);
    const size_t n = pa.size() > pb.size() ? pa.size() : pb.size();
    for (size_t i = 0; i < n; ++i)
    {
        const int x = i < pa.size() ? pa[i] : 0;
        const int y = i < pb.size() ? pb[i] : 0;
        if (x < y)
            return -1;
        if (x > y)
            return 1;
    }
    return 0;
}

// What the Hub should do for one app, from what it knows:
//   0 = not available yet (no version listed in versions.txt)
//   1 = install (listed, not installed here)
//   2 = open (installed, up to date)
//   3 = update (installed, a newer one is listed)
enum AppAction
{
    ACTION_NOT_AVAILABLE = 0,
    ACTION_INSTALL = 1,
    ACTION_OPEN = 2,
    ACTION_UPDATE = 3
};

static int decideAppAction(bool installed, const std::wstring& installedVersion,
                           const std::wstring& latestVersion)
{
    if (latestVersion.empty())
        return installed ? ACTION_OPEN : ACTION_NOT_AVAILABLE;
    if (!installed)
        return ACTION_INSTALL;
    if (installedVersion.empty())
        return ACTION_UPDATE;
    return compareVersions(latestVersion, installedVersion) > 0
               ? ACTION_UPDATE
               : ACTION_OPEN;
}

// Read versions.txt into a map: every "key=value" line becomes one
// entry. Keys are the app names ("writer", "sheets", "presenter",
// "suite") and each one's download link lives under "<key>_url", for
// example "writer_url=https://...". An app with no version listed
// (or an empty one) is not available yet. Returns false if the file
// cannot be read or has no entries.
static bool parseVersionsMap(const std::wstring& path,
                             std::map<std::wstring, std::wstring>& out)
{
    std::ifstream in(narrow(path));
    if (!in)
        return false;
    std::string line;
    out.clear();
    while (std::getline(in, line))
    {
        std::wstring wide(line.begin(), line.end());
        wide = trim(wide);
        const size_t eq = wide.find(L'=');
        if (eq == std::wstring::npos)
            continue;
        const std::wstring key = trim(wide.substr(0, eq));
        const std::wstring value = trim(wide.substr(eq + 1));
        if (!key.empty())
            out[key] = value;
    }
    return !out.empty();
}
