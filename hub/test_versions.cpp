// Unit test for the Hub's version logic. Console program; prints PASS/FAIL.
// Plain standard C++ only, so it builds and runs on Linux as well as
// under MinGW/Wine.
#include <cstdio>
#include <cstring>
#include <string>
#include "hub_versions.h"

static int failures = 0;
static void check(bool ok, const char* name)
{
    printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}
static std::wstring ws(const char* s)
{
    return std::wstring(s, s + strlen(s));
}
static void writeFile(const char* name, const char* content)
{
    FILE* f = fopen(name, "w");
    fputs(content, f);
    fclose(f);
}
int main()
{
    // Version comparison.
    check(compareVersions(ws("1.1"), ws("1.0")) == 1, "1.1 > 1.0");
    check(compareVersions(ws("1.0"), ws("1.0")) == 0, "1.0 == 1.0");
    check(compareVersions(ws("1.0"), ws("1.1")) == -1, "1.0 < 1.1");
    check(compareVersions(ws("1.10"), ws("1.9")) == 1, "1.10 > 1.9 (not string compare)");
    check(compareVersions(ws("2.0"), ws("1.9")) == 1, "2.0 > 1.9");
    check(compareVersions(ws("1.0"), ws("1.0.0")) == 0, "1.0 == 1.0.0");
    check(compareVersions(ws("1.0.0"), ws("1.0.1")) == -1, "1.0.0 < 1.0.1");

    // What the Hub should do for one app.
    check(decideAppAction(false, ws(""), ws("")) == ACTION_NOT_AVAILABLE,
          "not installed, no version listed -> not available");
    check(decideAppAction(false, ws(""), ws("1.0.0")) == ACTION_INSTALL,
          "not installed, version listed -> install");
    check(decideAppAction(true, ws("1.0.0"), ws("1.0.0")) == ACTION_OPEN,
          "installed, same version -> open");
    check(decideAppAction(true, ws("1.0.0"), ws("1.1.0")) == ACTION_UPDATE,
          "installed, newer listed -> update");
    check(decideAppAction(true, ws(""), ws("1.0.0")) == ACTION_UPDATE,
          "installed, version unknown -> update");
    check(decideAppAction(true, ws("1.0.0"), ws("")) == ACTION_OPEN,
          "installed, nothing listed -> open");

    // Parsing a real versions.txt into a map.
    {
        writeFile("test-versions.txt",
                  "suite=1.0.0\n"
                  "suite_url=https://github.com/jkoncza/OfficeWare/releases/download/suite-1.0.0/OfficeWare-Setup.exe\n"
                  "writer=1.0.0\n"
                  "writer_url=https://github.com/jkoncza/OfficeWare/releases/download/writer-1.0.0/OfficeWareWriter-Setup.exe\n");
        std::map<std::wstring, std::wstring> m;
        check(parseVersionsMap(ws("test-versions.txt"), m), "parse real versions.txt");
        check(m[ws("suite")] == ws("1.0.0"), "suite == 1.0.0");
        check(m[ws("writer")] == ws("1.0.0"), "writer == 1.0.0");
        check(m[ws("writer_url")] ==
                  ws("https://github.com/jkoncza/OfficeWare/releases/download/writer-1.0.0/OfficeWareWriter-Setup.exe"),
              "writer_url parsed");
        check(m.find(ws("sheets")) == m.end(), "sheets absent -> not available");
        check(m.find(ws("presenter")) == m.end(), "presenter absent -> not available");
    }
    // CRLF endings, empty values, and extra keys.
    {
        writeFile("test-versions2.txt",
                  "suite=1.0.0\r\n"
                  "writer=1.1.0\r\n"
                  "sheets=\r\n"
                  "writer_url=https://example.com/setup.exe\r\n");
        std::map<std::wstring, std::wstring> m;
        check(parseVersionsMap(ws("test-versions2.txt"), m), "parse CRLF + empty value");
        check(m[ws("writer")] == ws("1.1.0"), "writer == 1.1.0 with CRLF");
        check(m[ws("sheets")].empty(), "sheets empty -> not available");
        check(m[ws("writer_url")] == ws("https://example.com/setup.exe"), "url with CRLF");
    }
    // A versions.txt that only lists Sheets (the day it ships): the Hub
    // offers it with no rebuild.
    {
        writeFile("test-versions3.txt",
                  "suite=1.0.0\n"
                  "writer=1.0.0\n"
                  "sheets=1.0.0\n"
                  "sheets_url=https://example.com/sheets-setup.exe\n");
        std::map<std::wstring, std::wstring> m;
        check(parseVersionsMap(ws("test-versions3.txt"), m), "parse with sheets listed");
        check(m[ws("sheets")] == ws("1.0.0"), "sheets == 1.0.0 once listed");
        check(decideAppAction(false, ws(""), m[ws("sheets")]) == ACTION_INSTALL,
              "sheets listed + not installed -> install (no Hub rebuild)");
    }
    // Empty file: nothing to do.
    {
        writeFile("test-versions4.txt", "");
        std::map<std::wstring, std::wstring> m;
        check(!parseVersionsMap(ws("test-versions4.txt"), m), "empty file -> no versions");
    }
    printf(failures == 0 ? "ALL PASS\n" : "FAILURES: %d\n", failures);
    return failures == 0 ? 0 : 1;
}
