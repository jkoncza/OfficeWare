#include "writer.h"
#include "spelldict.h"

#include <windows.h>
#include <gdiplus.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commctrl.h>

#pragma comment(lib, "Comctl32.lib")

#include <fstream>
#include <sstream>
#include <algorithm>
#include <filesystem>
#include <cwctype>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <tuple>

namespace
{
    // Fluent / modern Word palette: white ribbon, one blue accent,
    // soft grey canvas. No product names are shown in the UI.
    constexpr OW::Color BG{
        238, 236, 234
    };

    constexpr OW::Color TOOLBAR{
        255, 255, 255
    };

    constexpr OW::Color BORDER{
        225, 223, 221
    };

    constexpr OW::Color BLUE{
        15, 108, 189
    };

    constexpr OW::Color ACCENT_DARK{
        11, 87, 152
    };

    constexpr OW::Color HOVER{
        243, 242, 241
    };

    constexpr OW::Color HOVER_BLUE{
        229, 241, 251
    };

    constexpr OW::Color SELECTED_BG{
        214, 232, 248
    };

    constexpr OW::Color MUTED{
        96, 94, 92
    };

    constexpr OW::Color DARK{
        35, 36, 40
    };

    constexpr OW::Color WHITE{
        255, 255, 255
    };

    constexpr OW::Color TEXT{
        32, 31, 30
    };

    constexpr int MENU_HEIGHT = 40;
    constexpr int TOOLBAR_HEIGHT = 98;
    constexpr int STATUS_BAR_HEIGHT = 28;
    constexpr UINT_PTR CARET_TIMER = 1;
    constexpr UINT_PTR SCROLL_TIMER = 2;
    constexpr int EDIT_BODY = 0;
    constexpr int EDIT_HEADER = 1;
    constexpr int EDIT_FOOTER = 2;

    // Spellcheck helpers. Words are kept as plain lowercase ASCII;
    // anything with other letters (accents, symbols) is not in the
    // dictionary and is treated as misspelled.
    std::string lowerAscii(const std::wstring& word)
    {
        std::string out;
        out.reserve(word.size());
        for (wchar_t ch : word)
        {
            if (ch >= L'A' && ch <= L'Z')
                out.push_back(static_cast<char>(ch - L'A' + 'a'));
            else if (ch >= L'a' && ch <= L'z')
                out.push_back(static_cast<char>(ch));
            else if (ch == L'\'')
                out.push_back('\'');
            else
                return std::string();
        }
        return out;
    }

    bool spellWordExists(const std::string& word)
    {
        const char* blob = SpellDict::kWords;
        const int blobSize =
            static_cast<int>(sizeof(SpellDict::kWords)) - 1;
        int lo = 0;
        int hi = SpellDict::kWordCount - 1;
        while (lo <= hi)
        {
            const int mid = lo + (hi - lo) / 2;
            const int start = SpellDict::kWordOffsets[mid];
            const int end =
                (mid + 1 < SpellDict::kWordCount)
                    ? SpellDict::kWordOffsets[mid + 1] - 1
                    : blobSize - 1;
            const int len = end - start;
            const int cmpLen =
                std::min<int>(static_cast<int>(word.size()), len);
            int cmp = 0;
            for (int k = 0; k < cmpLen; ++k)
            {
                if (word[k] != blob[start + k])
                {
                    cmp = word[k] < blob[start + k] ? -1 : 1;
                    break;
                }
            }
            if (cmp == 0)
            {
                if (static_cast<int>(word.size()) == len)
                    return true;
                cmp = static_cast<int>(word.size()) < len ? -1 : 1;
            }
            if (cmp < 0)
                hi = mid - 1;
            else
                lo = mid + 1;
        }
        return false;
    }

    int marginPixels(int points)
    {
        points = std::clamp(points, 0, 2000);

        return (points * 4 + 1) / 3;
    }

    std::wstring utf8ToWide(
        const std::string& input
    )
    {
        if (input.empty())
            return {};

        if (input.size() >
            static_cast<size_t>(
                std::numeric_limits<int>::max()
            ))
        {
            return {};
        }

        const int inputLength =
            static_cast<int>(input.size());

        int length =
            MultiByteToWideChar(
                CP_UTF8,
                MB_ERR_INVALID_CHARS,
                input.data(),
                inputLength,
                nullptr,
                0
            );

        if (length <= 0)
            return {};

        std::wstring result(
            static_cast<size_t>(length),
            L'\0'
        );

        if (MultiByteToWideChar(
                CP_UTF8,
                MB_ERR_INVALID_CHARS,
                input.data(),
                inputLength,
                result.data(),
                length
            ) != length)
        {
            return {};
        }

        return result;
    }

    std::string wideToUTF8(
        const std::wstring& input
    )
    {
        if (input.empty())
            return {};

        if (input.size() >
            static_cast<size_t>(
                std::numeric_limits<int>::max()
            ))
        {
            return {};
        }

        const int inputLength =
            static_cast<int>(input.size());

        int length =
            WideCharToMultiByte(
                CP_UTF8,
                WC_ERR_INVALID_CHARS,
                input.data(),
                inputLength,
                nullptr,
                0,
                nullptr,
                nullptr
            );

        if (length <= 0)
            return {};

        std::string result(
            static_cast<size_t>(length),
            '\0'
        );

        if (WideCharToMultiByte(
                CP_UTF8,
                WC_ERR_INVALID_CHARS,
                input.data(),
                inputLength,
                result.data(),
                length,
                nullptr,
                nullptr
            ) != length)
        {
            return {};
        }

        return result;
    }

    void writeU32(
        std::ofstream& file,
        unsigned int value
    )
    {
        file.write(
            reinterpret_cast<const char*>(&value),
            sizeof(value)
        );
    }

    bool readU32(
        std::ifstream& file,
        unsigned int& value
    )
    {
        value = 0;

        return static_cast<bool>(
            file.read(
                reinterpret_cast<char*>(&value),
                sizeof(value)
            )
        );
    }

    void writeString(
        std::ofstream& file,
        const std::string& value
    )
    {
        if (value.size() >
            static_cast<size_t>(
                std::numeric_limits<unsigned int>::max()
            ))
        {
            return;
        }

        writeU32(
            file,
            static_cast<unsigned int>(
                value.size()
            )
        );

        if (!value.empty())
        {
            file.write(
                value.data(),
                static_cast<std::streamsize>(
                    value.size()
                )
            );
        }
    }

    bool readString(
        std::ifstream& file,
        std::string& value
    )
    {
        unsigned int length = 0;

        if (!readU32(file, length))
            return false;

        constexpr unsigned int MAX_STRING_SIZE =
            10000000;

        if (length > MAX_STRING_SIZE)
            return false;

        value.clear();
        value.resize(length);

        if (length == 0)
            return true;

        return static_cast<bool>(
            file.read(
                value.data(),
                static_cast<std::streamsize>(length)
            )
        );
    }

    bool isValidAlignment(int alignment)
    {
        return alignment >= 0 &&
               alignment <= 3;
    }

    bool isValidDocumentString(
        const std::string& value
    )
    {
        if (value.empty())
            return true;

        return !utf8ToWide(value).empty();
    }
}

void Writer::writeTextStyle(
    std::ofstream& file,
    const TextStyle& style
)
{
    writeString(
        file,
        wideToUTF8(style.font)
    );

    writeU32(
        file,
        static_cast<unsigned int>(
            std::clamp(style.size, 8, 200)
        )
    );

    writeU32(file, style.bold ? 1u : 0u);
    writeU32(file, style.italic ? 1u : 0u);
    writeU32(file, style.underline ? 1u : 0u);

    writeU32(
        file,
        static_cast<unsigned int>(
            std::clamp(
                static_cast<int>(style.color.r),
                0,
                255
            )
        )
    );

    writeU32(
        file,
        static_cast<unsigned int>(
            std::clamp(
                static_cast<int>(style.color.g),
                0,
                255
            )
        )
    );

    writeU32(
        file,
        static_cast<unsigned int>(
            std::clamp(
                static_cast<int>(style.color.b),
                0,
                255
            )
        )
    );

    writeU32(
        file,
        static_cast<unsigned int>(
            std::clamp(style.alignment, 0, 3)
        )
    );
}

bool Writer::readTextStyle(
    std::ifstream& file,
    TextStyle& style
)
{
    std::string font;

    if (!readString(file, font))
        return false;

    if (!font.empty())
    {
        style.font = utf8ToWide(font);

        if (style.font.empty())
            return false;
    }
    else
    {
        style.font = L"Segoe UI";
    }

    unsigned int value = 0;

    if (!readU32(file, value))
        return false;

    style.size = std::clamp(
        static_cast<int>(
            std::min(
                value,
                static_cast<unsigned int>(
                    std::numeric_limits<int>::max()
                )
            )
        ),
        8,
        200
    );

    if (!readU32(file, value))
        return false;

    style.bold = value != 0;

    if (!readU32(file, value))
        return false;

    style.italic = value != 0;

    if (!readU32(file, value))
        return false;

    style.underline = value != 0;

    if (!readU32(file, value))
        return false;

    style.color.r = static_cast<BYTE>(
        std::min(value, 255u)
    );

    if (!readU32(file, value))
        return false;

    style.color.g = static_cast<BYTE>(
        std::min(value, 255u)
    );

    if (!readU32(file, value))
        return false;

    style.color.b = static_cast<BYTE>(
        std::min(value, 255u)
    );

    if (!readU32(file, value))
        return false;

    if (!isValidAlignment(
            static_cast<int>(
                std::min(
                    value,
                    static_cast<unsigned int>(
                        std::numeric_limits<int>::max()
                    )
                )
            )))
    {
        return false;
    }

    style.alignment =
        static_cast<int>(value);

    return true;
}

namespace
{
    LRESULT CALLBACK writerCloseSubclassProc(
        HWND hwnd,
        UINT message,
        WPARAM wParam,
        LPARAM lParam,
        UINT_PTR subclassId,
        DWORD_PTR referenceData
    )
    {
        Writer* writer = reinterpret_cast<Writer*>(referenceData);

        if (message == WM_CLOSE && writer)
        {
            // Handle every Windows close request, including the title-bar X,
            // through the same unsaved-document guard.
            if (!writer->confirmClose())
                return 0;
        }
        else if (message == WM_NCDESTROY)
        {
            RemoveWindowSubclass(hwnd, writerCloseSubclassProc, subclassId);
        }

        return DefSubclassProc(hwnd, message, wParam, lParam);
    }
}

Writer::Writer(HINSTANCE instance)
    : m_instance(instance)
{
    loadCustomDictionary();
}

Writer::~Writer()
{
    clearImageBitmaps();
    if (m_gdiplusToken != 0)
    {
        Gdiplus::GdiplusShutdown(m_gdiplusToken);
        m_gdiplusToken = 0;
    }
    if (window())
    {
        KillTimer(
            window(),
            CARET_TIMER
        );
        KillTimer(
            window(),
            SCROLL_TIMER
        );
    }
}

bool Writer::start(
    int argc,
    wchar_t** argv
)
{
    {
        Gdiplus::GdiplusStartupInput input;
        if (Gdiplus::GdiplusStartup(&m_gdiplusToken, &input, nullptr) != Gdiplus::Ok)
            m_gdiplusToken = 0;
    }

    m_graphics.setPaintCallback(
        [](void* data, HDC dc)
        {
            Writer* writer =
                static_cast<Writer*>(data);

            if (writer)
                writer->paint(dc);
        },
        this
    );

    if (!m_graphics.create(
        m_instance,
        L"OfficeWare Writer",
        1280,
        850,
        this))
    {
        return false;
    }

    if (!SetWindowSubclass(
            window(),
            writerCloseSubclassProc,
            1,
            reinterpret_cast<DWORD_PTR>(this)
        ))
    {
        MessageBoxW(
            nullptr,
            L"Could not initialize safe window-close handling.",
            L"OfficeWare Writer",
            MB_OK | MB_ICONERROR
        );
        return false;
    }

    if (!SetTimer(
            window(),
            CARET_TIMER,
            500,
            nullptr
        ))
    {
        return false;
    }

    registerFileAssociation();

    newDocument();

    if (argc > 1 && argv && argv[1])
    {
        std::wstring filename = argv[1];

        if (!filename.empty())
            loadOWDOC(filename);
    }

    setTitle();

    return true;
}

int Writer::run()
{
    MSG msg{};

    for (;;)
    {
        const BOOL result =
            GetMessageW(
                &msg,
                nullptr,
                0,
                0
            );

        if (result == -1)
        {
            return -1;
        }

        if (result == 0)
        {
            break;
        }

        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    return static_cast<int>(
        msg.wParam
    );
}

HWND Writer::window() const
{
    return m_graphics.hwnd();
}

void Writer::setTitle()
{
    std::wstring title =
        L"OfficeWare Writer";

    if (!m_document.filename.empty())
    {
        title += L" - ";
        title += getFileNameOnly(
            m_document.filename
        );
    }

    if (m_document.modified)
        title += L" *";

    if (window())
    {
        SetWindowTextW(
            window(),
            title.c_str()
        );
    }
}

void Writer::clearHistory()
{
    m_undoStack.clear();
    m_redoStack.clear();
    m_currentHistoryState = m_nextHistoryState++;
    m_savedHistoryState = m_currentHistoryState;
    m_document.modified = false;
}

void Writer::pushUndo(EditOperation operation, bool allowMerge)
{
    // Every undoable edit goes through here, so this is the one place
    // that has to notice the text changed for spellcheck.
    markSpellDirty();
    operation.oldState = m_currentHistoryState;
    operation.newState = m_nextHistoryState++;
    m_currentHistoryState = operation.newState;
    if (operation.oldEditTarget == 0 && operation.newEditTarget == 0)
    {
        operation.oldEditTarget = m_editTarget;
        operation.newEditTarget = m_editTarget;
    }
    if (allowMerge && !m_undoStack.empty())
    {
        EditOperation& previous = m_undoStack.back();
        if (previous.type == EditOperation::InsertText &&
            operation.type == EditOperation::InsertText &&
            previous.target == operation.target &&
            previous.position + static_cast<int>(previous.text.size()) == operation.position &&
            previous.newStyles.size() == previous.text.size() &&
            operation.newStyles.size() == operation.text.size())
        {
            previous.text += operation.text;
            previous.newStyles.insert(previous.newStyles.end(),
                                      operation.newStyles.begin(),
                                      operation.newStyles.end());
            previous.newCursor = operation.newCursor;
            previous.newSelectionStart = operation.newSelectionStart;
            previous.newSelectionEnd = operation.newSelectionEnd;
            previous.newState = operation.newState;
            m_redoStack.clear();
            return;
        }
        if (previous.type == EditOperation::DeleteText &&
            operation.type == EditOperation::DeleteText &&
            previous.target == operation.target &&
            operation.text.size() > 0)
        {
            if (operation.position == previous.position)
            {
                previous.text += operation.text;
                previous.oldStyles.insert(previous.oldStyles.end(),
                                          operation.oldStyles.begin(),
                                          operation.oldStyles.end());
            }
            else if (operation.position + static_cast<int>(operation.text.size()) == previous.position)
            {
                previous.position = operation.position;
                previous.text = operation.text + previous.text;
                std::vector<TextStyle> merged = operation.oldStyles;
                merged.insert(merged.end(), previous.oldStyles.begin(), previous.oldStyles.end());
                previous.oldStyles = std::move(merged);
            }
            else
            {
                goto no_delete_merge;
            }
            previous.newCursor = operation.newCursor;
            previous.newSelectionStart = operation.newSelectionStart;
            previous.newSelectionEnd = operation.newSelectionEnd;
            previous.newState = operation.newState;
            m_redoStack.clear();
            return;
        }
        no_delete_merge:;
    }

    m_undoStack.push_back(std::move(operation));
    m_redoStack.clear();
}

bool Writer::canUndo() const
{
    return !m_undoStack.empty();
}

bool Writer::canRedo() const
{
    return !m_redoStack.empty();
}

void Writer::finishEditOperation(EditOperation& operation)
{
    operation.newCursor = m_cursor;
    operation.newSelectionStart = m_selectionStart;
    operation.newSelectionEnd = m_selectionEnd;
    pushUndo(std::move(operation), false);
}

void Writer::coalesceSelectionReplacement()
{
    if (m_undoStack.size() < 2)
        return;

    const EditOperation& deletion = m_undoStack[m_undoStack.size() - 2];
    const EditOperation& insertion = m_undoStack.back();
    if (deletion.type != EditOperation::DeleteText ||
        insertion.type != EditOperation::InsertText ||
        deletion.target != insertion.target ||
        deletion.position != insertion.position ||
        deletion.newCursor != insertion.position ||
        insertion.oldCursor != deletion.newCursor)
        return;

    EditOperation replacement;
    replacement.type = EditOperation::ReplaceText;
    replacement.target = insertion.target;
    replacement.position = insertion.position;
    replacement.text = insertion.text;
    replacement.replacedText = deletion.text;
    replacement.oldStyles = deletion.oldStyles;
    replacement.newStyles = insertion.newStyles;
    replacement.oldParagraphLists = deletion.oldParagraphLists;
    replacement.newParagraphLists = insertion.newParagraphLists;
    replacement.deletedImages = deletion.deletedImages;
    replacement.oldCursor = deletion.oldCursor;
    replacement.oldSelectionStart = deletion.oldSelectionStart;
    replacement.oldSelectionEnd = deletion.oldSelectionEnd;
    replacement.newCursor = insertion.newCursor;
    replacement.newSelectionStart = insertion.newSelectionStart;
    replacement.newSelectionEnd = insertion.newSelectionEnd;
    replacement.oldEditTarget = deletion.oldEditTarget;
    replacement.newEditTarget = insertion.newEditTarget;
    replacement.oldState = deletion.oldState;
    replacement.newState = insertion.newState;

    m_undoStack.pop_back();
    m_undoStack.pop_back();
    m_undoStack.push_back(std::move(replacement));
}

void Writer::normalizeStyleRuns()
{
    const int textLength = static_cast<int>(m_document.text.size());
    std::sort(m_document.runs.begin(), m_document.runs.end(), [](const TextRun& a, const TextRun& b) {
        return a.start < b.start;
    });
    std::vector<TextRun> normalized;
    normalized.reserve(m_document.runs.size() + 1);

    for (TextRun run : m_document.runs)
    {
        if (run.length <= 0)
            continue;

        run.start = std::max(0, run.start);
        if (run.start >= textLength)
            continue;

        run.length = std::min(run.length, textLength - run.start);
        if (run.length <= 0)
            continue;

        if (!normalized.empty())
        {
            TextRun& last = normalized.back();
            const bool sameStyle =
                last.style.font == run.style.font &&
                last.style.size == run.style.size &&
                last.style.bold == run.style.bold &&
                last.style.italic == run.style.italic &&
                last.style.underline == run.style.underline &&
                last.style.color.r == run.style.color.r &&
                last.style.color.g == run.style.color.g &&
                last.style.color.b == run.style.color.b &&
                last.style.alignment == run.style.alignment;

            if (last.start + last.length == run.start && sameStyle)
            {
                last.length += run.length;
                continue;
            }
        }

        normalized.push_back(run);
    }

    if (normalized.empty() && textLength > 0)
        normalized.push_back({0, textLength, m_document.style});

    m_document.runs = std::move(normalized);
}

void Writer::rebuildRunsFromStyleCache()
{
    if (m_document.characterStyles.size() != m_document.text.size())
    {
        m_document.characterStyles.assign(m_document.text.size(), m_document.style);
    }

    m_document.runs.clear();
    if (m_document.text.empty())
        return;

    int start = 0;
    for (int i = 1; i <= static_cast<int>(m_document.characterStyles.size()); ++i)
    {
        bool split = i == static_cast<int>(m_document.characterStyles.size());
        if (!split)
        {
            const TextStyle& a = m_document.characterStyles[start];
            const TextStyle& b = m_document.characterStyles[i];
            split = a.font != b.font || a.size != b.size || a.bold != b.bold ||
                    a.italic != b.italic || a.underline != b.underline ||
                    a.color.r != b.color.r || a.color.g != b.color.g ||
                    a.color.b != b.color.b || a.alignment != b.alignment;
        }
        if (split)
        {
            m_document.runs.push_back({start, i - start, m_document.characterStyles[start]});
            start = i;
        }
    }
}

void Writer::rebuildStyleCache()
{
    const int length = static_cast<int>(m_document.text.size());
    m_document.characterStyles.assign(length, m_document.style);

    for (const TextRun& run : m_document.runs)
    {
        const int first = std::clamp(run.start, 0, length);
        const int last = std::clamp(run.start + run.length, first, length);
        for (int i = first; i < last; ++i)
            m_document.characterStyles[i] = run.style;
    }
}

Writer::TextStyle Writer::styleAtPosition(int position) const
{
    if (position < 0 || position >= static_cast<int>(m_document.text.size()))
        return m_document.style;

    for (const TextRun& run : m_document.runs)
    {
        if (position >= run.start && position < run.start + run.length)
            return run.style;
        if (run.start > position)
            break;
    }

    return m_document.style;
}

std::vector<Writer::TextStyle> Writer::stylesForRange(int start, int length) const
{
    std::vector<TextStyle> result;
    if (length <= 0)
        return result;

    const int first = std::clamp(start, 0, static_cast<int>(m_document.text.size()));
    const int last = std::clamp(first + length, first, static_cast<int>(m_document.text.size()));
    result.reserve(static_cast<size_t>(last - first));
    for (int i = first; i < last; ++i)
        result.push_back(styleAtPosition(i));
    return result;
}

void Writer::insertStyleRange(int position, const std::vector<TextStyle>& styles)
{
    if (styles.empty())
        return;

    if (m_document.runs.empty() && !m_document.text.empty())
        rebuildRunsFromStyleCache();

    const int pos = std::clamp(position, 0, static_cast<int>(m_document.text.size()));
    std::vector<TextRun> updated;
    updated.reserve(m_document.runs.size() + styles.size());

    for (const TextRun& run : m_document.runs)
    {
        if (run.start + run.length <= pos)
        {
            updated.push_back(run);
        }
        else if (run.start >= pos)
        {
            TextRun shifted = run;
            shifted.start += static_cast<int>(styles.size());
            updated.push_back(shifted);
        }
        else
        {
            TextRun left = run;
            left.length = pos - run.start;
            if (left.length > 0)
                updated.push_back(left);

            TextRun right = run;
            right.start = pos + static_cast<int>(styles.size());
            right.length = run.start + run.length - pos;
            if (right.length > 0)
                updated.push_back(right);
        }
    }

    int runStart = pos;
    size_t index = 0;
    while (index < styles.size())
    {
        size_t end = index + 1;
        while (end < styles.size())
        {
            const TextStyle& a = styles[index];
            const TextStyle& b = styles[end];
            if (a.font != b.font || a.size != b.size || a.bold != b.bold ||
                a.italic != b.italic || a.underline != b.underline ||
                a.color.r != b.color.r || a.color.g != b.color.g ||
                a.color.b != b.color.b || a.alignment != b.alignment)
                break;
            ++end;
        }
        updated.push_back({runStart, static_cast<int>(end - index), styles[index]});
        runStart += static_cast<int>(end - index);
        index = end;
    }

    std::sort(updated.begin(), updated.end(), [](const TextRun& a, const TextRun& b) {
        return a.start < b.start;
    });
    m_document.runs = std::move(updated);
    normalizeStyleRuns();
    rebuildStyleCache();
}

void Writer::eraseStyleRange(int position, int length)
{
    if (length <= 0)
        return;

    if (m_document.runs.empty() && !m_document.text.empty())
        rebuildRunsFromStyleCache();

    const int first = std::clamp(position, 0, static_cast<int>(m_document.text.size()));
    const int last = std::clamp(first + length, first, static_cast<int>(m_document.text.size()));
    if (first >= last)
        return;

    const int removed = last - first;
    std::vector<TextRun> updated;
    updated.reserve(m_document.runs.size());

    for (const TextRun& run : m_document.runs)
    {
        const int runEnd = run.start + run.length;
        if (runEnd <= first)
        {
            updated.push_back(run);
            continue;
        }
        if (run.start >= last)
        {
            TextRun shifted = run;
            shifted.start -= removed;
            updated.push_back(shifted);
            continue;
        }

        if (run.start < first)
        {
            TextRun left = run;
            left.length = first - run.start;
            if (left.length > 0)
                updated.push_back(left);
        }

        if (runEnd > last)
        {
            TextRun right = run;
            right.start = first;
            right.length = runEnd - last;
            updated.push_back(right);
        }
    }

    m_document.runs = std::move(updated);
    normalizeStyleRuns();
    rebuildStyleCache();
}


Writer::TextStyle Writer::styleAtHeaderPosition(int position) const
{
    if (position >= 0 && position < static_cast<int>(m_document.headerCharacterStyles.size()))
        return m_document.headerCharacterStyles[position];
    return m_document.headerStyle;
}

Writer::TextStyle Writer::styleAtFooterPosition(int position) const
{
    if (position >= 0 && position < static_cast<int>(m_document.footerCharacterStyles.size()))
        return m_document.footerCharacterStyles[position];
    return m_document.footerStyle;
}

std::vector<Writer::TextStyle> Writer::stylesForHeaderRange(int start, int length) const
{
    std::vector<TextStyle> result;
    if (length <= 0) return result;
    const int first = std::clamp(start, 0, static_cast<int>(m_document.headerText.size()));
    const int last = std::clamp(first + length, first, static_cast<int>(m_document.headerText.size()));
    result.reserve(static_cast<size_t>(last - first));
    for (int i = first; i < last; ++i) result.push_back(styleAtHeaderPosition(i));
    return result;
}

std::vector<Writer::TextStyle> Writer::stylesForFooterRange(int start, int length) const
{
    std::vector<TextStyle> result;
    if (length <= 0) return result;
    const int first = std::clamp(start, 0, static_cast<int>(m_document.footerText.size()));
    const int last = std::clamp(first + length, first, static_cast<int>(m_document.footerText.size()));
    result.reserve(static_cast<size_t>(last - first));
    for (int i = first; i < last; ++i) result.push_back(styleAtFooterPosition(i));
    return result;
}

void Writer::insertHeaderStyleRange(int position, const std::vector<TextStyle>& styles)
{
    if (styles.empty()) return;
    const int pos = std::clamp(position, 0, static_cast<int>(m_document.headerCharacterStyles.size()));
    m_document.headerCharacterStyles.insert(m_document.headerCharacterStyles.begin() + pos, styles.begin(), styles.end());
}

void Writer::insertFooterStyleRange(int position, const std::vector<TextStyle>& styles)
{
    if (styles.empty()) return;
    const int pos = std::clamp(position, 0, static_cast<int>(m_document.footerCharacterStyles.size()));
    m_document.footerCharacterStyles.insert(m_document.footerCharacterStyles.begin() + pos, styles.begin(), styles.end());
}

void Writer::eraseHeaderStyleRange(int position, int length)
{
    if (length <= 0) return;
    const int first = std::clamp(position, 0, static_cast<int>(m_document.headerCharacterStyles.size()));
    const int last = std::clamp(first + length, first, static_cast<int>(m_document.headerCharacterStyles.size()));
    if (first < last)
        m_document.headerCharacterStyles.erase(m_document.headerCharacterStyles.begin() + first,
                                               m_document.headerCharacterStyles.begin() + last);
}

void Writer::eraseFooterStyleRange(int position, int length)
{
    if (length <= 0) return;
    const int first = std::clamp(position, 0, static_cast<int>(m_document.footerCharacterStyles.size()));
    const int last = std::clamp(first + length, first, static_cast<int>(m_document.footerCharacterStyles.size()));
    if (first < last)
        m_document.footerCharacterStyles.erase(m_document.footerCharacterStyles.begin() + first,
                                               m_document.footerCharacterStyles.begin() + last);
}

void Writer::replaceHeaderStyleRange(int start, int length, const std::vector<TextStyle>& styles)
{
    eraseHeaderStyleRange(start, length);
    insertHeaderStyleRange(start, styles);
}

void Writer::replaceFooterStyleRange(int start, int length, const std::vector<TextStyle>& styles)
{
    eraseFooterStyleRange(start, length);
    insertFooterStyleRange(start, styles);
}

void Writer::rebuildHeaderFooterStyleRuns()
{
    auto rebuild = [](const std::vector<TextStyle>& styles, std::vector<TextRun>& runs)
    {
        runs.clear();
        if (styles.empty()) return;
        int start = 0;
        for (int i = 1; i <= static_cast<int>(styles.size()); ++i)
        {
            bool split = i == static_cast<int>(styles.size());
            if (!split)
            {
                const TextStyle& a = styles[start];
                const TextStyle& b = styles[i];
                split = a.font != b.font || a.size != b.size || a.bold != b.bold ||
                        a.italic != b.italic || a.underline != b.underline ||
                        a.color.r != b.color.r || a.color.g != b.color.g ||
                        a.color.b != b.color.b || a.alignment != b.alignment;
            }
            if (split)
            {
                runs.push_back({start, i - start, styles[start]});
                start = i;
            }
        }
    };
    rebuild(m_document.headerCharacterStyles, m_document.headerRuns);
    rebuild(m_document.footerCharacterStyles, m_document.footerRuns);
}

void Writer::syncHeaderFooterInsertionStyle()
{
    if (m_editTarget != EDIT_HEADER && m_editTarget != EDIT_FOOTER)
        return;

    const std::wstring& text =
        m_editTarget == EDIT_HEADER
            ? m_document.headerText
            : m_document.footerText;

    TextStyle style =
        m_editTarget == EDIT_HEADER
            ? m_document.headerStyle
            : m_document.footerStyle;

    const int cursor = std::clamp(
        m_cursor,
        0,
        static_cast<int>(text.size())
    );

    // Prefer the character at the insertion point. This is important when
    // the cursor is moved into an already-formatted line.
    if (cursor < static_cast<int>(text.size()))
    {
        style =
            m_editTarget == EDIT_HEADER
                ? styleAtHeaderPosition(cursor)
                : styleAtFooterPosition(cursor);
    }
    // At the end of a line, inherit the preceding character unless the
    // preceding character is the newline itself. After a newline, use the
    // header/footer insertion style so a newly typed line can have its own
    // formatting.
    else if (cursor > 0 && text[cursor - 1] != L'\n')
    {
        style =
            m_editTarget == EDIT_HEADER
                ? styleAtHeaderPosition(cursor - 1)
                : styleAtFooterPosition(cursor - 1);
    }

    if (m_editTarget == EDIT_HEADER)
    {
        m_document.headerStyle = style;
        m_document.headerAlignment = style.alignment;
    }
    else
    {
        m_document.footerStyle = style;
        m_document.footerAlignment = style.alignment;
    }

    m_document.style = style;
}

void Writer::replaceStyleRange(int start, int length, const std::vector<TextStyle>& styles)
{
    if (length <= 0)
        return;
    eraseStyleRange(start, length);
    insertStyleRange(start, styles);
}

void Writer::rebuildParagraphs()
{
    // Keep paragraph metadata attached to the text as edits shift boundaries.
    // A newly split paragraph inherits the list state of the paragraph it came from.
    const std::vector<Paragraph> previous = m_document.paragraphs;
    m_document.paragraphs.clear();
    const int length = static_cast<int>(m_document.text.size());
    int start = 0;

    for (int i = 0; i <= length; ++i)
    {
        if (i != length && m_document.text[i] != L'\n')
            continue;

        Paragraph paragraph;
        paragraph.start = start;
        paragraph.length = i - start;
        paragraph.alignment = paragraph.length > 0
            ? styleAtPosition(start).alignment
            : m_document.style.alignment;

        const Paragraph* best = nullptr;
        // Prefer exact starts; otherwise preserve metadata from the old paragraph
        // containing this position, including the paragraph immediately after a split.
        for (const Paragraph& old : previous)
        {
            if (old.start == start) { best = &old; break; }
            const int oldEnd = old.start + old.length;
            if (start >= old.start && start <= oldEnd + 1 && !best)
                best = &old;
        }
        if (best)
        {
            paragraph.listType = std::clamp(best->listType, 0, 2);
            paragraph.leftIndent = best->leftIndent;
            paragraph.rightIndent = best->rightIndent;
            paragraph.firstLineIndent = best->firstLineIndent;
            paragraph.spaceBefore = best->spaceBefore;
            paragraph.spaceAfter = best->spaceAfter;
            paragraph.lineSpacing = best->lineSpacing;
        }
        m_document.paragraphs.push_back(paragraph);
        start = i + 1;
    }

    if (m_document.paragraphs.empty())
    {
        Paragraph paragraph;
        paragraph.alignment = m_document.style.alignment;
        m_document.paragraphs.push_back(paragraph);
    }
}

int Writer::paragraphIndexAt(int position) const
{
    if (m_document.paragraphs.empty()) return 0;
    position = std::clamp(position, 0, static_cast<int>(m_document.text.size()));
    for (int i = 0; i < static_cast<int>(m_document.paragraphs.size()); ++i)
    {
        const Paragraph& p = m_document.paragraphs[i];
        if (position >= p.start && position <= p.start + p.length)
            return i;
    }
    return static_cast<int>(m_document.paragraphs.size()) - 1;
}

void Writer::toggleList(int listType)
{
    if (m_editTarget != EDIT_BODY || (listType != 1 && listType != 2)) return;
    rebuildParagraphs();
    const int a = std::clamp(std::min(m_selectionStart, m_selectionEnd), 0, static_cast<int>(m_document.text.size()));
    const int b = std::clamp(std::max(m_selectionStart, m_selectionEnd), 0, static_cast<int>(m_document.text.size()));
    int first = paragraphIndexAt(a);
    int last = paragraphIndexAt(b);
    if (b > a && last > first && b == m_document.paragraphs[last].start) --last;
    first = std::clamp(first, 0, static_cast<int>(m_document.paragraphs.size()) - 1);
    last = std::clamp(last, first, static_cast<int>(m_document.paragraphs.size()) - 1);

    EditOperation op;
    op.type = EditOperation::SetList;
    op.target = EDIT_BODY;
    op.oldCursor = m_cursor; op.newCursor = m_cursor;
    op.oldSelectionStart = m_selectionStart; op.newSelectionStart = m_selectionStart;
    op.oldSelectionEnd = m_selectionEnd; op.newSelectionEnd = m_selectionEnd;
    for (const Paragraph& p : m_document.paragraphs) op.oldParagraphLists.push_back(p.listType);
    bool allSame = true;
    for (int i = first; i <= last; ++i)
        if (m_document.paragraphs[i].listType != listType) allSame = false;
    const int newType = allSame ? 0 : listType;
    for (int i = first; i <= last; ++i) m_document.paragraphs[i].listType = newType;
    for (const Paragraph& p : m_document.paragraphs) op.newParagraphLists.push_back(p.listType);
    pushUndo(std::move(op), false);
    m_document.modified = true;
    setTitle();
    m_graphics.invalidate();
}

std::vector<Writer::LayoutLine> Writer::buildLayoutLines()
{
    std::vector<LayoutLine> result;
    const int textLength = static_cast<int>(m_document.text.size());
    const int baseAvailableWidth = std::max(1, 816 - marginPixels(m_document.marginLeft) - marginPixels(m_document.marginRight));
    const int bodyTop = std::max(marginPixels(m_document.marginTop), headerAreaHeight());
    const int bodyHeight = pageBodyHeight();

    if (textLength == 0)
    {
        result.push_back({0, 0, true});
        return result;
    }

    // A floating (Square-wrap) picture narrows the lines beside it.
    struct ActiveFloat { bool on = false; int top = 0; int bottom = 0; int width = 0; };
    ActiveFloat floating;
    int y = bodyTop;
    bool nextLinePageBreak = false;

    for (const Paragraph& paragraph : m_document.paragraphs)
    {
        const int start = std::clamp(paragraph.start, 0, textLength);
        const int end = std::clamp(paragraph.start + paragraph.length, start, textLength);

        if (start == end)
        {
            LayoutLine empty{start, 0, true};
            empty.pageBreakBefore = nextLinePageBreak;
            nextLinePageBreak = false;
            result.push_back(empty);
            y += bodyLineHeight(start, 0);
            if (y > bodyTop + bodyHeight) y = bodyTop;
            continue;
        }

        int lineStart = start;
        while (lineStart < end)
        {
            // Page break character (Ctrl+Enter): the rest of the text
            // starts on a fresh page. The character itself takes no space.
            if (m_document.text[lineStart] == L'\f')
            {
                nextLinePageBreak = true;
                ++lineStart;
                continue;
            }
            if (floating.on && y >= floating.bottom)
                floating.on = false;
            const int floatWidth = floating.on ? floating.width + 12 : 0;
            const int availableWidth = std::max(1, baseAvailableWidth - (paragraph.listType != 0 ? 28 : 0) - floatWidth);

            int scan = lineStart;
            int lastBreak = -1;
            int width = 0;
            int breakWidth = 0;

            while (scan < end)
            {
                if (m_document.text[scan] == L'\f')
                    break;
                if (m_document.text[scan] == L'\xFFFC')
                {
                    const EmbeddedImage* image = imageAtPosition(scan);
                    if (image && image->wrap == 1)
                        break; // Floating picture: handled below, not as text.
                    const int characterWidth = std::max(1, imageWidthAt(scan));
                    if (width > 0 && width + characterWidth > availableWidth)
                        break;
                    width += characterWidth;
                    ++scan;
                    continue;
                }
                const TextStyle style = styleAtPosition(scan);
                m_graphics.setFontFamily(style.font);
                const SIZE measured = m_graphics.measureSpan(m_document.text.data() + scan, 1, style.size, style.bold);
                const int characterWidth = std::max(1, static_cast<int>(measured.cx));

                if (width > 0 && width + characterWidth > availableWidth)
                    break;

                width += characterWidth;
                if (iswspace(m_document.text[scan]))
                {
                    lastBreak = scan;
                    breakWidth = width;
                }
                ++scan;
            }

            if (scan < end && m_document.text[scan] == L'\xFFFC' &&
                imageAtPosition(scan) && imageAtPosition(scan)->wrap == 1)
            {
                // Text before the picture on this line, if any.
                if (scan > lineStart)
                {
                    LayoutLine line{lineStart, scan - lineStart, false};
                    line.xOffset = floatWidth;
                    line.pageBreakBefore = nextLinePageBreak;
                    nextLinePageBreak = false;
                    result.push_back(line);
                    y += bodyLineHeight(line.start, line.length);
                    if (y > bodyTop + bodyHeight) y = bodyTop;
                }
                // The floating picture's anchor line (no height, no text).
                const EmbeddedImage* image = imageAtPosition(scan);
                LayoutLine anchor{scan, 1, false};
                anchor.floatAnchor = true;
                anchor.pageBreakBefore = nextLinePageBreak;
                nextLinePageBreak = false;
                result.push_back(anchor);
                floating.on = true;
                floating.top = y;
                floating.bottom = y + image->height;
                floating.width = image->width;
                lineStart = scan + 1;
                continue;
            }

            if (scan == end)
            {
                LayoutLine line{lineStart, end - lineStart, true};
                line.xOffset = floatWidth;
                line.pageBreakBefore = nextLinePageBreak;
                nextLinePageBreak = false;
                result.push_back(line);
                y += bodyLineHeight(line.start, line.length);
                if (y > bodyTop + bodyHeight) y = bodyTop;
                break;
            }

            if (scan < end && m_document.text[scan] == L'\f')
            {
                LayoutLine line{lineStart, scan - lineStart, true};
                line.xOffset = floatWidth;
                line.pageBreakBefore = nextLinePageBreak;
                nextLinePageBreak = false;
                result.push_back(line);
                y += bodyLineHeight(line.start, line.length);
                if (y > bodyTop + bodyHeight) y = bodyTop;
                lineStart = scan + 1;
                nextLinePageBreak = true;
                continue;
            }

            if (lastBreak >= lineStart)
            {
                LayoutLine line{lineStart, lastBreak - lineStart + 1, false};
                line.xOffset = floatWidth;
                line.pageBreakBefore = nextLinePageBreak;
                nextLinePageBreak = false;
                result.push_back(line);
                y += bodyLineHeight(line.start, line.length);
                if (y > bodyTop + bodyHeight) y = bodyTop;
                lineStart = lastBreak + 1;
            }
            else
            {
                const int breakAt = std::max(lineStart + 1, scan);
                LayoutLine line{lineStart, breakAt - lineStart, false};
                line.xOffset = floatWidth;
                line.pageBreakBefore = nextLinePageBreak;
                nextLinePageBreak = false;
                result.push_back(line);
                y += bodyLineHeight(line.start, line.length);
                if (y > bodyTop + bodyHeight) y = bodyTop;
                lineStart = breakAt;
            }
        }
    }

    if (result.empty())
        result.push_back({0, 0, true});
    return result;
}

int Writer::layoutLineHeight(const LayoutLine& line) const
{
    return bodyLineHeight(line.start, line.length);
}

std::vector<int> Writer::calculateLayoutPages(const std::vector<LayoutLine>& lines) const
{
    std::vector<int> pages(lines.size(), 0);
    int page = 0;
    int used = 0;
    const int bodyHeight = pageBodyHeight();
    for (size_t i = 0; i < lines.size(); ++i)
    {
        const int height = layoutLineHeight(lines[i]);
        if (lines[i].pageBreakBefore && used > 0)
        {
            ++page;
            used = 0;
        }
        else if (used > 0 && used + height > bodyHeight)
        {
            ++page;
            used = 0;
        }
        pages[i] = page;
        used += height;
    }
    return pages;
}

void Writer::applyEditOperation(const EditOperation& operation, bool reverse)
{
    const int target = operation.target;
    std::wstring* text = nullptr;
    if (target == EDIT_HEADER)
        text = &m_document.headerText;
    else if (target == EDIT_FOOTER)
        text = &m_document.footerText;
    else
        text = &m_document.text;

    switch (operation.type)
    {
    case EditOperation::ReplaceText:
        if (reverse)
        {
            if (target == EDIT_BODY)
                eraseStyleRange(operation.position, static_cast<int>(operation.text.size()));
            else if (target == EDIT_HEADER)
                eraseHeaderStyleRange(operation.position, static_cast<int>(operation.text.size()));
            else
                eraseFooterStyleRange(operation.position, static_cast<int>(operation.text.size()));
            if (operation.position >= 0 && operation.position <= static_cast<int>(text->size()))
                text->erase(static_cast<size_t>(operation.position), operation.text.size());
            text->insert(static_cast<size_t>(std::clamp(operation.position, 0, static_cast<int>(text->size()))), operation.replacedText);
            if (target == EDIT_BODY)
                insertStyleRange(operation.position, operation.oldStyles);
            else if (target == EDIT_HEADER)
                insertHeaderStyleRange(operation.position, operation.oldStyles);
            else
                insertFooterStyleRange(operation.position, operation.oldStyles);
        }
        else
        {
            if (target == EDIT_BODY)
                eraseStyleRange(operation.position, static_cast<int>(operation.replacedText.size()));
            else if (target == EDIT_HEADER)
                eraseHeaderStyleRange(operation.position, static_cast<int>(operation.replacedText.size()));
            else
                eraseFooterStyleRange(operation.position, static_cast<int>(operation.replacedText.size()));
            if (operation.position >= 0 && operation.position <= static_cast<int>(text->size()))
                text->erase(static_cast<size_t>(operation.position), operation.replacedText.size());
            text->insert(static_cast<size_t>(std::clamp(operation.position, 0, static_cast<int>(text->size()))), operation.text);
            if (target == EDIT_BODY)
                insertStyleRange(operation.position, operation.newStyles);
            else if (target == EDIT_HEADER)
                insertHeaderStyleRange(operation.position, operation.newStyles);
            else
                insertFooterStyleRange(operation.position, operation.newStyles);
        }
        break;

    case EditOperation::SetLineSpacing:
        if (operation.paragraphIndex >= 0 &&
            operation.paragraphIndex < static_cast<int>(m_document.paragraphs.size()))
        {
            m_document.paragraphs[operation.paragraphIndex].lineSpacing =
                reverse ? operation.oldSpacing : operation.newSpacing;
        }
        break;

    case EditOperation::SetImageSize:
        for (EmbeddedImage& image : m_document.images)
        {
            if (image.id != operation.imageId)
                continue;
            image.width = reverse ? operation.oldImageWidth : operation.newImageWidth;
            image.height = reverse ? operation.oldImageHeight : operation.newImageHeight;
        }
        break;

    case EditOperation::SetImageWrap:
        for (EmbeddedImage& image : m_document.images)
        {
            if (image.id != operation.imageId)
                continue;
            image.wrap = reverse ? operation.oldWrap : operation.newWrap;
        }
        break;

    case EditOperation::InsertStroke:
        if (reverse)
        {
            m_document.strokes.erase(
                std::remove_if(m_document.strokes.begin(), m_document.strokes.end(),
                               [&](const InkStroke& stroke) { return stroke.id == operation.stroke.id; }),
                m_document.strokes.end());
        }
        else if (operation.hasStroke)
        {
            m_document.strokes.push_back(operation.stroke);
        }
        break;

    case EditOperation::DeleteStroke:
        if (reverse)
        {
            if (operation.hasStroke)
                m_document.strokes.push_back(operation.stroke);
        }
        else
        {
            m_document.strokes.erase(
                std::remove_if(m_document.strokes.begin(), m_document.strokes.end(),
                               [&](const InkStroke& stroke) { return stroke.id == operation.stroke.id; }),
                m_document.strokes.end());
        }
        break;

    case EditOperation::InsertImage:
        if (reverse)
        {
            eraseStyleRange(operation.position, static_cast<int>(operation.text.size()));
            if (operation.position >= 0 && operation.position <= static_cast<int>(text->size()))
                text->erase(static_cast<size_t>(operation.position), operation.text.size());
            removeImagesInRange(operation.position, operation.position + static_cast<int>(operation.text.size()));
        }
        else
        {
            text->insert(static_cast<size_t>(std::clamp(operation.position, 0, static_cast<int>(text->size()))), operation.text);
            insertStyleRange(operation.position, operation.newStyles);
            if (operation.hasImage)
            {
                EmbeddedImage image = operation.image;
                m_document.images.push_back(image);
                std::sort(m_document.images.begin(), m_document.images.end(),
                          [](const EmbeddedImage& a, const EmbeddedImage& b) { return a.position < b.position; });
            }
        }
        break;

    case EditOperation::InsertText:
        if (reverse)
        {
            if (target == EDIT_BODY)
                eraseStyleRange(operation.position, static_cast<int>(operation.text.size()));
            else if (target == EDIT_HEADER)
                eraseHeaderStyleRange(operation.position, static_cast<int>(operation.text.size()));
            else if (target == EDIT_FOOTER)
                eraseFooterStyleRange(operation.position, static_cast<int>(operation.text.size()));
            if (operation.position >= 0 && operation.position <= static_cast<int>(text->size()))
                text->erase(static_cast<size_t>(operation.position), operation.text.size());
        }
        else
        {
            text->insert(static_cast<size_t>(std::clamp(operation.position, 0, static_cast<int>(text->size()))), operation.text);
            if (target == EDIT_BODY)
                insertStyleRange(operation.position, operation.newStyles);
            else if (target == EDIT_HEADER)
                insertHeaderStyleRange(operation.position, operation.newStyles);
            else if (target == EDIT_FOOTER)
                insertFooterStyleRange(operation.position, operation.newStyles);
        }
        break;

    case EditOperation::DeleteText:
        if (reverse)
        {
            text->insert(static_cast<size_t>(std::clamp(operation.position, 0, static_cast<int>(text->size()))), operation.text);
            if (target == EDIT_BODY)
                insertStyleRange(operation.position, operation.oldStyles);
            else if (target == EDIT_HEADER)
                insertHeaderStyleRange(operation.position, operation.oldStyles);
            else if (target == EDIT_FOOTER)
                insertFooterStyleRange(operation.position, operation.oldStyles);
        }
        else
        {
            if (target == EDIT_BODY)
                eraseStyleRange(operation.position, static_cast<int>(operation.text.size()));
            else if (target == EDIT_HEADER)
                eraseHeaderStyleRange(operation.position, static_cast<int>(operation.text.size()));
            else if (target == EDIT_FOOTER)
                eraseFooterStyleRange(operation.position, static_cast<int>(operation.text.size()));
            if (operation.position >= 0 && operation.position <= static_cast<int>(text->size()))
                text->erase(static_cast<size_t>(operation.position), operation.text.size());
        }
        break;

    case EditOperation::ApplyStyle:
        if (target == EDIT_BODY)
        {
            if (!operation.oldStyles.empty() || !operation.newStyles.empty())
            {
                const auto& styles = reverse ? operation.oldStyles : operation.newStyles;
                replaceStyleRange(operation.position, static_cast<int>(styles.size()), styles);
                if (!styles.empty())
                    m_document.style = styles.back();
            }
            else
            {
                m_document.style = reverse ? operation.oldStyle : operation.newStyle;
            }
        }
        else
        {
            const auto& styles = reverse ? operation.oldStyles : operation.newStyles;
            if (!styles.empty())
            {
                if (target == EDIT_HEADER) replaceHeaderStyleRange(operation.position, static_cast<int>(styles.size()), styles);
                else replaceFooterStyleRange(operation.position, static_cast<int>(styles.size()), styles);
                m_document.style = styles.back();
            }
            else
            {
                TextStyle& style = target == EDIT_HEADER ? m_document.headerStyle : m_document.footerStyle;
                style = reverse ? operation.oldStyle : operation.newStyle;
                if (target == EDIT_HEADER) m_document.headerAlignment = style.alignment;
                else m_document.footerAlignment = style.alignment;
                m_document.style = style;
            }
        }
        break;

    case EditOperation::SetAlignment:
        if (target == EDIT_BODY)
        {
            const auto& styles = reverse ? operation.oldStyles : operation.newStyles;
            if (!styles.empty())
            {
                replaceStyleRange(operation.position, static_cast<int>(styles.size()), styles);
                m_document.style = styles.back();
            }
            else
            {
                m_document.style = reverse ? operation.oldStyle : operation.newStyle;
            }
        }
        else
        {
            const int alignment = reverse ? operation.oldAlignment : operation.newAlignment;
            const auto& styles = reverse ? operation.oldStyles : operation.newStyles;
            if (!styles.empty())
            {
                if (target == EDIT_HEADER) replaceHeaderStyleRange(operation.position, static_cast<int>(styles.size()), styles);
                else replaceFooterStyleRange(operation.position, static_cast<int>(styles.size()), styles);
                m_document.style = styles.back();
            }
            else if (target == EDIT_HEADER)
            {
                m_document.headerAlignment = alignment;
                m_document.headerStyle.alignment = alignment;
                m_document.style = m_document.headerStyle;
            }
            else
            {
                m_document.footerAlignment = alignment;
                m_document.footerStyle.alignment = alignment;
                m_document.style = m_document.footerStyle;
            }
        }
        break;

    case EditOperation::SetMargins:
        m_document.marginLeft = reverse ? operation.oldMarginLeft : operation.newMarginLeft;
        m_document.marginRight = reverse ? operation.oldMarginRight : operation.newMarginRight;
        m_document.marginTop = reverse ? operation.oldMarginTop : operation.newMarginTop;
        m_document.marginBottom = reverse ? operation.oldMarginBottom : operation.newMarginBottom;
        break;

    case EditOperation::SetHeader:
        m_document.header = reverse ? operation.oldEnabled : operation.newEnabled;
        break;

    case EditOperation::SetFooter:
        m_document.footer = reverse ? operation.oldEnabled : operation.newEnabled;
        break;

    case EditOperation::SetList:
        // Applied after paragraph boundaries are rebuilt below.
        break;
    }

    if (operation.type == EditOperation::InsertText)
    {
        if (reverse)
        {
            removeImagesInRange(operation.position, operation.position + static_cast<int>(operation.text.size()));
            shiftImages(operation.position, -static_cast<int>(operation.text.size()));
        }
        else
        {
            shiftImages(operation.position, static_cast<int>(operation.text.size()));
        }
    }
    else if (operation.type == EditOperation::DeleteText)
    {
        if (reverse)
        {
            shiftImages(operation.position, static_cast<int>(operation.text.size()));
            for (const EmbeddedImage& image : operation.deletedImages)
            {
                m_document.images.push_back(image);
            }
            std::sort(m_document.images.begin(), m_document.images.end(),
                      [](const EmbeddedImage& a, const EmbeddedImage& b) { return a.position < b.position; });
        }
        else
        {
            removeImagesInRange(operation.position, operation.position + static_cast<int>(operation.text.size()));
            shiftImages(operation.position, -static_cast<int>(operation.text.size()));
        }
    }
    else if (operation.type == EditOperation::ReplaceText)
    {
        const int removed = static_cast<int>(reverse ? operation.text.size() : operation.replacedText.size());
        const int inserted = static_cast<int>(reverse ? operation.replacedText.size() : operation.text.size());
        if (reverse)
        {
            shiftImages(operation.position + removed, inserted - removed);
            for (const EmbeddedImage& image : operation.deletedImages)
                m_document.images.push_back(image);
            std::sort(m_document.images.begin(), m_document.images.end(),
                      [](const EmbeddedImage& a, const EmbeddedImage& b) { return a.position < b.position; });
        }
        else
        {
            removeImagesInRange(operation.position, operation.position + removed);
            shiftImages(operation.position + removed, inserted - removed);
        }
    }

    m_editTarget = reverse ? operation.oldEditTarget : operation.newEditTarget;
    const std::wstring& activeText =
        m_editTarget == EDIT_HEADER ? m_document.headerText :
        m_editTarget == EDIT_FOOTER ? m_document.footerText : m_document.text;
    const int activeLength = static_cast<int>(activeText.size());
    m_cursor = std::clamp(reverse ? operation.oldCursor : operation.newCursor, 0, activeLength);
    m_selectionStart = std::clamp(reverse ? operation.oldSelectionStart : operation.newSelectionStart, 0, activeLength);
    m_selectionEnd = std::clamp(reverse ? operation.oldSelectionEnd : operation.newSelectionEnd, 0, activeLength);
    syncHeaderFooterInsertionStyle();
    rebuildParagraphs();
    if (!operation.oldParagraphLists.empty() || !operation.newParagraphLists.empty())
    {
        const auto& states = reverse ? operation.oldParagraphLists : operation.newParagraphLists;
        for (size_t i = 0; i < std::min(states.size(), m_document.paragraphs.size()); ++i)
            m_document.paragraphs[i].listType = std::clamp(states[i], 0, 2);
    }
    normalizeStyleRuns();
    rebuildStyleCache();
}

void Writer::undo()
{
    if (m_undoStack.empty())
        return;

    EditOperation operation = m_undoStack.back();
    m_undoStack.pop_back();
    applyEditOperation(operation, true);
    markSpellDirty();
    m_currentHistoryState = operation.oldState;
    m_redoStack.push_back(std::move(operation));
    m_document.modified = (m_currentHistoryState != m_savedHistoryState);
    setTitle();
    m_graphics.invalidate();
}

void Writer::redo()
{
    if (m_redoStack.empty())
        return;

    EditOperation operation = m_redoStack.back();
    m_redoStack.pop_back();
    applyEditOperation(operation, false);
    markSpellDirty();
    m_currentHistoryState = operation.newState;
    m_undoStack.push_back(std::move(operation));
    m_document.modified = (m_currentHistoryState != m_savedHistoryState);
    setTitle();
    m_graphics.invalidate();
}

void Writer::newDocument()
{
    if (m_document.modified)
    {
        const int choice = MessageBoxW(
            window(),
            L"Save changes to the current document before creating a new one?",
            L"OfficeWare Writer",
            MB_YESNOCANCEL | MB_ICONWARNING | MB_DEFBUTTON1
        );

        if (choice == IDCANCEL)
            return;
        if (choice == IDYES && !saveDocument())
            return;
    }

    m_document = Document{};
    clearImageBitmaps();
    m_nextImageId = 1;
    m_nextStrokeId = 1;
    m_selectedImageId = 0;

    m_document.runs.clear();
    m_document.characterStyles.clear();
    m_document.paragraphs = { Paragraph{} };
    clearHistory();
    markSpellDirty();

    m_scrollY = 0;
    m_scrollTargetY = 0;
    m_scrollAnimFrom = 0;

    m_cursor = 0;
    m_selectionStart = 0;
    m_selectionEnd = 0;
    m_editTarget = EDIT_BODY;

    m_fileMenu = false;
    m_previewMode = false;
    m_selecting = false;

    resetCursorBlink();

    setTitle();

    m_graphics.invalidate();
}

const Writer::EmbeddedImage* Writer::imageAtPosition(int position) const
{
    for (const EmbeddedImage& image : m_document.images)
        if (image.position == position)
            return &image;
    return nullptr;
}

Writer::EmbeddedImage* Writer::imageAtPosition(int position)
{
    for (EmbeddedImage& image : m_document.images)
        if (image.position == position)
            return &image;
    return nullptr;
}

int Writer::imageWidthAt(int position) const
{
    const EmbeddedImage* image = imageAtPosition(position);
    if (!image)
        return 0;
    const int available = std::max(1, 816 - marginPixels(m_document.marginLeft) - marginPixels(m_document.marginRight));
    return std::clamp(image->width, 1, available);
}

void* Writer::bitmapForImage(const EmbeddedImage& image)
{
    if (m_gdiplusToken == 0 || image.data.empty())
        return nullptr;
    auto it = m_imageBitmaps.find(image.id);
    if (it != m_imageBitmaps.end())
        return it->second;
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, image.data.size());
    if (!memory)
        return nullptr;
    void* locked = GlobalLock(memory);
    if (!locked)
    {
        GlobalFree(memory);
        return nullptr;
    }
    memcpy(locked, image.data.data(), image.data.size());
    GlobalUnlock(memory);
    IStream* stream = nullptr;
    if (CreateStreamOnHGlobal(memory, TRUE, &stream) != S_OK)
    {
        GlobalFree(memory);
        return nullptr;
    }
    Gdiplus::Bitmap* bitmap = Gdiplus::Bitmap::FromStream(stream);
    stream->Release();
    if (!bitmap || bitmap->GetLastStatus() != Gdiplus::Ok)
    {
        delete bitmap;
        return nullptr;
    }
    m_imageBitmaps[image.id] = bitmap;
    return bitmap;
}

void Writer::clearImageBitmaps()
{
    for (auto& entry : m_imageBitmaps)
        delete static_cast<Gdiplus::Bitmap*>(entry.second);
    m_imageBitmaps.clear();
}

void Writer::shiftImages(int fromPosition, int delta)
{
    if (delta == 0)
        return;
    for (EmbeddedImage& image : m_document.images)
        if (image.position >= fromPosition)
            image.position += delta;
}

void Writer::removeImagesInRange(int first, int last)
{
    if (first >= last)
        return;
    std::vector<EmbeddedImage> kept;
    for (const EmbeddedImage& image : m_document.images)
    {
        if (image.position >= first && image.position < last)
        {
            auto it = m_imageBitmaps.find(image.id);
            if (it != m_imageBitmaps.end())
            {
                delete static_cast<Gdiplus::Bitmap*>(it->second);
                m_imageBitmaps.erase(it);
            }
        }
        else
            kept.push_back(image);
    }
    m_document.images = std::move(kept);
}

bool Writer::loadImageFile(const std::wstring& filename, EmbeddedImage& image)
{
    std::ifstream file(std::filesystem::path(filename), std::ios::binary | std::ios::ate);
    if (!file)
        return false;
    const std::streamoff size = file.tellg();
    if (size <= 0 || size > 20 * 1024 * 1024)
        return false;
    file.seekg(0, std::ios::beg);
    image.data.assign(static_cast<size_t>(size), 0);
    if (!file.read(reinterpret_cast<char*>(image.data.data()), size))
        return false;
    if (m_gdiplusToken == 0)
        return false;
    Gdiplus::Bitmap* bitmap = Gdiplus::Bitmap::FromFile(filename.c_str());
    if (!bitmap || bitmap->GetLastStatus() != Gdiplus::Ok)
    {
        delete bitmap;
        return false;
    }
    const UINT originalWidth = bitmap->GetWidth();
    const UINT originalHeight = bitmap->GetHeight();
    delete bitmap;
    if (originalWidth == 0 || originalHeight == 0)
        return false;
    // Fit the page text width, and cap the height so one picture cannot
    // swallow the whole page.
    const int maxWidth = std::max(1, 816 - marginPixels(m_document.marginLeft) - marginPixels(m_document.marginRight));
    const int maxHeight = 480;
    double scale = 1.0;
    if (static_cast<int>(originalWidth) > maxWidth)
        scale = std::min(scale, static_cast<double>(maxWidth) / static_cast<double>(originalWidth));
    if (static_cast<int>(originalHeight) * scale > maxHeight)
        scale = std::min(scale, static_cast<double>(maxHeight) / (static_cast<double>(originalHeight) * scale) * scale);
    // Recompute cleanly: scale so both limits hold.
    scale = 1.0;
    if (static_cast<int>(originalWidth) > maxWidth)
        scale = static_cast<double>(maxWidth) / static_cast<double>(originalWidth);
    if (static_cast<double>(originalHeight) * scale > maxHeight)
        scale = static_cast<double>(maxHeight) / static_cast<double>(originalHeight);
    image.width = std::max(1, static_cast<int>(originalWidth * scale));
    image.height = std::max(1, static_cast<int>(originalHeight * scale));
    image.id = m_nextImageId++;
    return true;
}

std::wstring Writer::wrapModeName() const
{
    const EmbeddedImage* target = nullptr;
    if (m_selectedImageId != 0)
        for (const EmbeddedImage& image : m_document.images)
            if (image.id == m_selectedImageId) target = &image;
    if (!target && !m_document.images.empty())
        target = &m_document.images.back();
    const int wrap = target ? target->wrap : 0;
    return wrap == 1 ? L"Square" : wrap == 2 ? L"Top & Bottom" : L"Inline";
}

void Writer::cycleWrapText()
{
    EmbeddedImage* target = nullptr;
    if (m_selectedImageId != 0)
        for (EmbeddedImage& image : m_document.images)
            if (image.id == m_selectedImageId) target = &image;
    if (!target && !m_document.images.empty())
        target = &m_document.images.back();
    if (!target)
        return;
    EditOperation operation;
    operation.type = EditOperation::SetImageWrap;
    operation.target = EDIT_BODY;
    operation.imageId = target->id;
    operation.oldWrap = target->wrap;
    operation.newWrap = (target->wrap + 1) % 3;
    operation.oldCursor = m_cursor;
    operation.oldSelectionStart = m_selectionStart;
    operation.oldSelectionEnd = m_selectionEnd;
    target->wrap = operation.newWrap;
    operation.newCursor = m_cursor;
    operation.newSelectionStart = m_selectionStart;
    operation.newSelectionEnd = m_selectionEnd;
    pushUndo(std::move(operation), false);
    m_document.modified = true;
    setTitle();
    m_graphics.invalidate();
}

bool Writer::pictureScreenRect(const EmbeddedImage& image, OW::Rect& rect)
{
    const std::vector<LayoutLine> lines = buildLayoutLines();
    const std::vector<int> linePages = calculateLayoutPages(lines);
    const int pageLeft = pageX();
    const int pageTop = MENU_HEIGHT + TOOLBAR_HEIGHT + 25 - m_scrollY;
    const int bodyTop = std::max(marginPixels(m_document.marginTop), headerAreaHeight());
    const int textX = pageLeft + marginPixels(m_document.marginLeft);
    const int textWidth = std::max(1, 816 - marginPixels(m_document.marginLeft) - marginPixels(m_document.marginRight));
    for (int page = 0; page <= (linePages.empty() ? 0 : linePages.back()); ++page)
    {
        const int pageY = pageTop + page * (1056 + 25);
        int drawY = pageY + bodyTop;
        for (size_t i = 0; i < lines.size(); ++i)
        {
            if (linePages[i] != page)
                continue;
            const LayoutLine& line = lines[i];
            const int lineHeight = layoutLineHeight(line);
            if (line.floatAnchor && line.length == 1 && line.start < static_cast<int>(m_document.text.size()) &&
                m_document.text[line.start] == L'\xFFFC')
            {
                const EmbeddedImage* found = imageAtPosition(line.start);
                if (found && found->id == image.id)
                {
                    rect = {textX, drawY, image.width, image.height};
                    return true;
                }
            }
            else
            {
                // Inline picture: find its x by measuring the chars before it.
                for (int c = 0; c < line.length; ++c)
                {
                    if (m_document.text[line.start + c] != L'\xFFFC')
                        continue;
                    const EmbeddedImage* found = imageAtPosition(line.start + c);
                    if (!found || found->id != image.id)
                        continue;
                    const int align = line.length == 0 ? m_document.style.alignment : std::clamp(styleAt(line.start).alignment, 0, 3);
                    int widthPx = 0;
                    for (int k = 0; k < line.length; ++k)
                    {
                        const TextStyle& style = styleAt(line.start + k);
                        widthPx += m_document.text[line.start + k] == L'\xFFFC' ? imageWidthAt(line.start + k)
                            : static_cast<int>(m_graphics.measureSpan(m_document.text.data() + line.start + k, 1, style.size, style.bold).cx);
                    }
                    const int para = paragraphIndexAt(line.start);
                    const bool inList = para >= 0 && para < static_cast<int>(m_document.paragraphs.size()) &&
                                        m_document.paragraphs[para].listType != 0;
                    int charX = textX + (inList ? 28 : 0) + line.xOffset;
                    const int avail = std::max(1, textWidth - (inList ? 28 : 0) - line.xOffset);
                    if (line.xOffset == 0 && align == 1) charX += std::max(0, avail - widthPx) / 2;
                    else if (line.xOffset == 0 && align == 2) charX += std::max(0, avail - widthPx);
                    for (int k = 0; k < c; ++k)
                    {
                        const TextStyle& style = styleAt(line.start + k);
                        charX += m_document.text[line.start + k] == L'\xFFFC' ? imageWidthAt(line.start + k)
                            : static_cast<int>(m_graphics.measureSpan(m_document.text.data() + line.start + k, 1, style.size, style.bold).cx);
                    }
                    rect = {charX, drawY, image.width, image.height};
                    return true;
                }
            }
            drawY += lineHeight;
        }
    }
    return false;
}

void Writer::selectImageAt(int x, int y)
{
    m_selectedImageId = 0;
    for (auto it = m_document.images.rbegin(); it != m_document.images.rend(); ++it)
    {
        OW::Rect rect{};
        if (pictureScreenRect(*it, rect) && rect.contains(x, y))
        {
            m_selectedImageId = it->id;
            break;
        }
    }
}

void Writer::deleteSelectedImage()
{
    if (m_selectedImageId == 0)
        return;
    for (const EmbeddedImage& image : m_document.images)
    {
        if (image.id != m_selectedImageId)
            continue;
        m_editTarget = EDIT_BODY;
        m_cursor = image.position + 1;
        m_selectionStart = image.position;
        m_selectionEnd = image.position + 1;
        m_selectedImageId = 0;
        deleteSelection();
        return;
    }
    m_selectedImageId = 0;
}

void Writer::beginInkStroke(int x, int y)
{
    const int pageLeft = pageX();
    const int pageTop = MENU_HEIGHT + TOOLBAR_HEIGHT + 25 - m_scrollY;
    const int page = y >= pageTop ? (y - pageTop) / (1056 + 25) : 0;
    const int pageY = pageTop + page * (1056 + 25);
    const int localX = x - pageLeft;
    const int localY = y - pageY;
    if (localX < 0 || localX > 816 || localY < 0 || localY > 1056)
        return;
    m_currentStroke = InkStroke{};
    m_currentStroke.id = m_nextStrokeId++;
    m_currentStroke.page = page;
    m_currentStroke.color = m_inkTool == 2 ? OW::Color{255, 235, 59} : m_inkColor;
    m_currentStroke.width = m_inkTool == 2 ? 12 : 2;
    m_currentStroke.points.push_back(POINT{localX, localY});
    m_drawingInk = true;
}

void Writer::addInkPoint(int x, int y)
{
    if (!m_drawingInk)
        return;
    const int pageLeft = pageX();
    const int pageTop = MENU_HEIGHT + TOOLBAR_HEIGHT + 25 - m_scrollY;
    const int pageY = pageTop + m_currentStroke.page * (1056 + 25);
    const POINT point{std::clamp(x - pageLeft, 0, 816), std::clamp(y - pageY, 0, 1056)};
    if (!m_currentStroke.points.empty())
    {
        const POINT& last = m_currentStroke.points.back();
        if (last.x == point.x && last.y == point.y)
            return;
    }
    m_currentStroke.points.push_back(point);
    m_graphics.invalidate();
}

void Writer::endInkStroke()
{
    if (!m_drawingInk)
        return;
    m_drawingInk = false;
    if (m_currentStroke.points.size() < 2)
        return;
    EditOperation operation;
    operation.type = EditOperation::InsertStroke;
    operation.target = EDIT_BODY;
    operation.stroke = m_currentStroke;
    operation.hasStroke = true;
    operation.oldCursor = m_cursor;
    operation.oldSelectionStart = m_selectionStart;
    operation.oldSelectionEnd = m_selectionEnd;
    operation.newCursor = m_cursor;
    operation.newSelectionStart = m_selectionStart;
    operation.newSelectionEnd = m_selectionEnd;
    m_document.strokes.push_back(m_currentStroke);
    pushUndo(std::move(operation), false);
    m_document.modified = true;
    setTitle();
    m_graphics.invalidate();
}

void Writer::eraseStrokeAt(int x, int y)
{
    const int pageLeft = pageX();
    const int pageTop = MENU_HEIGHT + TOOLBAR_HEIGHT + 25 - m_scrollY;
    const int page = y >= pageTop ? (y - pageTop) / (1056 + 25) : 0;
    const int pageY = pageTop + page * (1056 + 25);
    const int localX = x - pageLeft;
    const int localY = y - pageY;
    for (const InkStroke& stroke : m_document.strokes)
    {
        if (stroke.page != page || stroke.points.size() < 2)
            continue;
        bool hit = false;
        for (size_t i = 1; i < stroke.points.size() && !hit; ++i)
        {
            const POINT& a = stroke.points[i - 1];
            const POINT& b = stroke.points[i];
            const double dx = static_cast<double>(b.x - a.x);
            const double dy = static_cast<double>(b.y - a.y);
            const double len2 = dx * dx + dy * dy;
            double t = len2 > 0 ? ((localX - a.x) * dx + (localY - a.y) * dy) / len2 : 0.0;
            t = std::clamp(t, 0.0, 1.0);
            const double px = a.x + t * dx - localX;
            const double py = a.y + t * dy - localY;
            if (px * px + py * py <= 100.0)
                hit = true;
        }
        if (!hit)
            continue;
        EditOperation operation;
        operation.type = EditOperation::DeleteStroke;
        operation.target = EDIT_BODY;
        operation.stroke = stroke;
        operation.hasStroke = true;
        operation.oldCursor = m_cursor;
        operation.oldSelectionStart = m_selectionStart;
        operation.oldSelectionEnd = m_selectionEnd;
        operation.newCursor = m_cursor;
        operation.newSelectionStart = m_selectionStart;
        operation.newSelectionEnd = m_selectionEnd;
        m_document.strokes.erase(
            std::remove_if(m_document.strokes.begin(), m_document.strokes.end(),
                           [&](const InkStroke& other) { return other.id == stroke.id; }),
            m_document.strokes.end());
        pushUndo(std::move(operation), false);
        m_document.modified = true;
        setTitle();
        m_graphics.invalidate();
        return;
    }
}

void Writer::clearInkStrokes()
{
    if (m_document.strokes.empty())
        return;
    for (const InkStroke& stroke : m_document.strokes)
    {
        EditOperation operation;
        operation.type = EditOperation::DeleteStroke;
        operation.target = EDIT_BODY;
        operation.stroke = stroke;
        operation.hasStroke = true;
        operation.oldCursor = m_cursor;
        operation.oldSelectionStart = m_selectionStart;
        operation.oldSelectionEnd = m_selectionEnd;
        operation.newCursor = m_cursor;
        operation.newSelectionStart = m_selectionStart;
        operation.newSelectionEnd = m_selectionEnd;
        pushUndo(std::move(operation), false);
    }
    m_document.strokes.clear();
    m_document.modified = true;
    setTitle();
    m_graphics.invalidate();
}

void Writer::setLineSpacing(float spacing)
{
    spacing = std::clamp(spacing, 1.0f, 2.0f);
    const int first = paragraphIndexAt(std::min(m_selectionStart, m_selectionEnd));
    const int last = paragraphIndexAt(std::max(m_selectionStart, m_selectionEnd));
    if (first < 0)
        return;
    bool changed = false;
    for (int i = first; i <= last && i < static_cast<int>(m_document.paragraphs.size()); ++i)
    {
        if (m_document.paragraphs[i].lineSpacing == spacing)
            continue;
        EditOperation operation;
        operation.type = EditOperation::SetLineSpacing;
        operation.target = EDIT_BODY;
        operation.paragraphIndex = i;
        operation.oldSpacing = m_document.paragraphs[i].lineSpacing;
        operation.newSpacing = spacing;
        operation.oldCursor = m_cursor;
        operation.oldSelectionStart = m_selectionStart;
        operation.oldSelectionEnd = m_selectionEnd;
        operation.newCursor = m_cursor;
        operation.newSelectionStart = m_selectionStart;
        operation.newSelectionEnd = m_selectionEnd;
        m_document.paragraphs[i].lineSpacing = spacing;
        pushUndo(std::move(operation), false);
        changed = true;
    }
    if (changed)
    {
        m_document.modified = true;
        setTitle();
        m_graphics.invalidate();
    }
}

void Writer::insertPageBreak()
{
    if (m_editTarget != EDIT_BODY)
        return;
    if (m_selectionStart != m_selectionEnd)
        deleteSelection();
    const int position = std::clamp(m_cursor, 0, static_cast<int>(m_document.text.size()));
    EditOperation operation;
    operation.type = EditOperation::InsertText;
    operation.target = EDIT_BODY;
    operation.position = position;
    operation.text = L"\f";
    operation.newStyles.push_back(m_document.style);
    operation.oldCursor = m_cursor;
    operation.oldSelectionStart = m_selectionStart;
    operation.oldSelectionEnd = m_selectionEnd;
    for (const Paragraph& p : m_document.paragraphs) operation.oldParagraphLists.push_back(p.listType);
    m_document.text.insert(static_cast<size_t>(position), operation.text);
    insertStyleRange(position, operation.newStyles);
    shiftImages(position, 1);
    m_cursor = position + 1;
    m_selectionStart = m_cursor;
    m_selectionEnd = m_cursor;
    rebuildParagraphs();
    operation.newCursor = m_cursor;
    operation.newSelectionStart = m_selectionStart;
    operation.newSelectionEnd = m_selectionEnd;
    for (const Paragraph& p : m_document.paragraphs) operation.newParagraphLists.push_back(p.listType);
    pushUndo(std::move(operation), false);
    m_document.modified = true;
    setTitle();
    m_graphics.invalidate();
}

void Writer::insertImage()
{
    if (m_editTarget != EDIT_BODY)
    {
        m_editTarget = EDIT_BODY;
        m_cursor = static_cast<int>(m_document.text.size());
        m_selectionStart = m_cursor;
        m_selectionEnd = m_cursor;
    }
    wchar_t filename[MAX_PATH]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = window();
    dialog.lpstrFilter = L"Pictures (*.png;*.jpg;*.jpeg;*.bmp;*.gif)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0All Files (*.*)\0*.*\0";
    dialog.lpstrFile = filename;
    dialog.nMaxFile = MAX_PATH;
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&dialog))
        return;

    EmbeddedImage image;
    image.position = 0;
    if (!loadImageFile(filename, image))
    {
        MessageBoxW(window(), L"That picture could not be opened. Try a PNG, JPG, BMP or GIF file.",
                    L"OfficeWare Writer", MB_OK | MB_ICONWARNING);
        return;
    }

    if (m_selectionStart != m_selectionEnd)
        deleteSelection();

    const int position = std::clamp(m_cursor, 0, static_cast<int>(m_document.text.size()));
    EditOperation operation;
    operation.type = EditOperation::InsertImage;
    operation.target = EDIT_BODY;
    operation.position = position;
    operation.text = L"\n\xFFFC\n";
    operation.image = image;
    operation.image.position = position + 1;
    operation.hasImage = true;
    operation.oldCursor = m_cursor;
    operation.oldSelectionStart = m_selectionStart;
    operation.oldSelectionEnd = m_selectionEnd;
    operation.newStyles.assign(3, m_document.style);

    m_document.text.insert(static_cast<size_t>(position), operation.text);
    insertStyleRange(position, operation.newStyles);
    m_document.images.push_back(image);
    m_document.images.back().position = position + 1;
    std::sort(m_document.images.begin(), m_document.images.end(),
              [](const EmbeddedImage& a, const EmbeddedImage& b) { return a.position < b.position; });
    m_cursor = position + 3;
    m_selectionStart = m_cursor;
    m_selectionEnd = m_cursor;
    operation.newCursor = m_cursor;
    operation.newSelectionStart = m_selectionStart;
    operation.newSelectionEnd = m_selectionEnd;
    rebuildParagraphs();
    pushUndo(std::move(operation), false);
    m_document.modified = true;
    setTitle();
    m_graphics.invalidate();
}

int Writer::pageX() const
{
    if (!window())
        return 232;
    RECT client{};
    GetClientRect(window(), &client);
    if (client.right <= 816 + 48)
        return 150;
    return std::max(24, static_cast<int>(client.right - 816) / 2);
}

Writer::RibbonLayout Writer::ribbonLayout() const
{
    RibbonLayout layout;
    if (window())
    {
        RECT client{};
        GetClientRect(window(), &client);
        layout.clientWidth = std::max(320, static_cast<int>(client.right));
    }
    layout.controlsY = MENU_HEIGHT + 12;
    layout.controlsH = 34;
    layout.fileTab = {0, 0, 64, MENU_HEIGHT};
    layout.homeTab = {64, 0, 68, MENU_HEIGHT};
    layout.insertTab = {132, 0, 68, MENU_HEIGHT};
    layout.drawTab = {200, 0, 62, MENU_HEIGHT};
    layout.layoutTab = {262, 0, 72, MENU_HEIGHT};
    const int w = layout.clientWidth;
    layout.save = {w - 122, 6, 34, 28};
    layout.undo = {w - 84, 6, 34, 28};
    layout.redo = {w - 46, 6, 34, 28};
    const int y = layout.controlsY;
    const int h = layout.controlsH;
    layout.font = {12, y, 148, h};
    layout.size = {166, y, 60, h};
    layout.bold = {232, y, 34, h};
    layout.italic = {270, y, 34, h};
    layout.underline = {308, y, 34, h};
    layout.color = {348, y, 58, h};
    layout.alignLeft = {426, y, 36, h};
    layout.alignCenter = {466, y, 36, h};
    layout.alignRight = {506, y, 36, h};
    layout.alignJustify = {546, y, 36, h};
    layout.bullets = {602, y, 84, h};
    layout.numbered = {692, y, 96, h};
    if (m_activeTab == TAB_INSERT)
    {
        layout.picture = {12, y, 92, h};
        layout.pageBreak = {114, y, 104, h};
        layout.header = {228, y, 78, h};
        layout.footer = {312, y, 78, h};
        layout.wrap = {400, y, 132, h};
    }
    else if (m_activeTab == TAB_DRAW)
    {
        layout.inkBlack = {12, y, 84, h};
        layout.inkBlue = {102, y, 84, h};
        layout.inkRed = {192, y, 74, h};
        layout.inkHighlighter = {272, y, 100, h};
        layout.inkEraser = {378, y, 80, h};
        layout.inkClear = {464, y, 90, h};
    }
    else if (m_activeTab == TAB_LAYOUT)
    {
        layout.margin = {12, y, 88, h};
        layout.lineSpacing = {106, y, 118, h};
        layout.pageBreak = {230, y, 104, h};
    }
    else
    {
        layout.margin = {808, y, 88, h};
        layout.header = {902, y, 78, h};
        layout.footer = {986, y, 78, h};
        layout.picture = {1072, y, 92, h};
    }
    return layout;
}

int Writer::ribbonCommandAt(int x, int y) const
{
    const RibbonLayout layout = ribbonLayout();
    if (y < layout.controlsY || y >= layout.controlsY + layout.controlsH)
        return 0;
    std::vector<std::pair<OW::Rect, int>> buttons;
    if (m_activeTab == TAB_INSERT)
    {
        buttons = {
            {layout.picture, CMD_INSERT_IMAGE},
            {layout.pageBreak, CMD_PAGE_BREAK},
            {layout.header, CMD_HEADER},
            {layout.footer, CMD_FOOTER},
            {layout.wrap, CMD_WRAP_TEXT},
        };
    }
    else if (m_activeTab == TAB_DRAW)
    {
        buttons = {
            {layout.inkBlack, CMD_INK_PEN_BLACK},
            {layout.inkBlue, CMD_INK_PEN_BLUE},
            {layout.inkRed, CMD_INK_PEN_RED},
            {layout.inkHighlighter, CMD_INK_HIGHLIGHTER},
            {layout.inkEraser, CMD_INK_ERASER},
            {layout.inkClear, CMD_INK_CLEAR},
        };
    }
    else if (m_activeTab == TAB_LAYOUT)
    {
        buttons = {
            {layout.margin, CMD_MARGIN},
            {layout.lineSpacing, CMD_LINE_SPACING},
            {layout.pageBreak, CMD_PAGE_BREAK},
        };
    }
    else
    {
        buttons = {
            {layout.font, CMD_FONT},
            {layout.size, CMD_FONT_SIZE},
            {layout.bold, CMD_BOLD},
            {layout.italic, CMD_ITALIC},
            {layout.underline, CMD_UNDERLINE},
            {layout.color, CMD_FONT_COLOR},
            {layout.alignLeft, CMD_ALIGN_LEFT},
            {layout.alignCenter, CMD_ALIGN_CENTER},
            {layout.alignRight, CMD_ALIGN_RIGHT},
            {layout.alignJustify, CMD_ALIGN_JUSTIFY},
            {layout.bullets, CMD_BULLET_LIST},
            {layout.numbered, CMD_NUMBERED_LIST},
            {layout.margin, CMD_MARGIN},
            {layout.header, CMD_HEADER},
            {layout.footer, CMD_FOOTER},
            {layout.picture, CMD_INSERT_IMAGE},
        };
    }
    for (const auto& button : buttons)
        if (button.first.contains(x, y))
            return button.second;
    return 0;
}

int Writer::titleCommandAt(int x, int y) const
{
    if (y < 0 || y >= MENU_HEIGHT)
        return 0;
    const RibbonLayout layout = ribbonLayout();
    if (layout.fileTab.contains(x, y))
        return CMD_PRINT_PREVIEW + 100; // File tab (not a real command)
    if (layout.homeTab.contains(x, y))
        return -10; // Home tab
    if (layout.insertTab.contains(x, y))
        return -11; // Insert tab
    if (layout.drawTab.contains(x, y))
        return -12; // Draw tab
    if (layout.layoutTab.contains(x, y))
        return -13; // Layout tab
    if (layout.save.contains(x, y))
        return CMD_SAVE;
    if (layout.undo.contains(x, y))
        return CMD_UNDO;
    if (layout.redo.contains(x, y))
        return CMD_REDO;
    return 0;
}

int Writer::fileMenuItemAt(int x, int y) const
{
    if (!m_fileMenu)
        return -1;
    if (x < 8 || x >= 280 || y < MENU_HEIGHT + 8 ||
        y >= MENU_HEIGHT + 8 + 8 * 42)
        return -1;
    return (y - MENU_HEIGHT - 8) / 42;
}

void Writer::drawButton(
    const OW::Rect& rect,
    const std::wstring& label,
    bool selected,
    bool hover,
    bool disabled,
    bool textBold,
    bool textItalic,
    bool textUnderline
)
{
    if (selected)
        m_graphics.fillRounded(rect, SELECTED_BG, 6);
    else if (hover)
        m_graphics.fillRounded(rect, HOVER_BLUE, 6);

    if (selected)
        m_graphics.outlineRounded(rect, OW::Color{142, 188, 228}, 1, 6);
    else if (hover)
        m_graphics.outlineRounded(rect, OW::Color{200, 200, 200}, 1, 6);

    m_graphics.text(
        label,
        {
            rect.x + 4,
            rect.y + 2,
            rect.w - 8,
            rect.h - 4
        },
        disabled ? OW::Color{160, 158, 156} : selected ? ACCENT_DARK : TEXT,
        13,
        textBold || selected,
        textItalic,
        textUnderline
    );
}

void Writer::drawDropdownButton(
    const OW::Rect& rect,
    const std::wstring& label,
    bool hover
)
{
    m_graphics.fillRounded(rect, WHITE, 6);
    m_graphics.outlineRounded(
        rect,
        hover ? BLUE : BORDER,
        1,
        6
    );
    m_graphics.text(
        label,
        {
            rect.x + 10,
            rect.y + 2,
            rect.w - 28,
            rect.h - 4
        },
        TEXT,
        13,
        false,
        false,
        false,
        DT_LEFT
    );
    // Drawn chevron: the U+2304 glyph is missing from Segoe UI under
    // Wine (and on some Windows installs), where it shows as a box.
    const int chevX = rect.x + rect.w - 17;
    const int chevY = rect.y + rect.h / 2;
    m_graphics.line(chevX, chevY - 3, chevX + 5, chevY + 2, MUTED, 2);
    m_graphics.line(chevX + 5, chevY + 2, chevX + 10, chevY - 3, MUTED, 2);
}

void Writer::drawAlignButton(
    const OW::Rect& rect,
    int alignment,
    bool selected,
    bool hover
)
{
    if (selected)
        m_graphics.fillRounded(rect, SELECTED_BG, 6);
    else if (hover)
        m_graphics.fillRounded(rect, HOVER_BLUE, 6);
    if (selected)
        m_graphics.outlineRounded(rect, OW::Color{142, 188, 228}, 1, 6);
    else if (hover)
        m_graphics.outlineRounded(rect, OW::Color{200, 200, 200}, 1, 6);

    // Three ruled lines, like Word's alignment icons.
    const OW::Color lineColor = selected ? ACCENT_DARK : TEXT;
    for (int row = 0; row < 3; ++row)
    {
        const int lineY = rect.y + 10 + row * 7;
        int x1 = rect.x + 9;
        int x2 = rect.x + rect.w - 9;
        if (alignment == 0)
            x2 = rect.x + 9 + (row == 1 ? 14 : 18);
        else if (alignment == 2)
            x1 = rect.x + rect.w - 9 - (row == 1 ? 14 : 18);
        else if (alignment == 1)
        {
            const int len = row == 1 ? 14 : 18;
            x1 = rect.x + (rect.w - len) / 2;
            x2 = x1 + len;
        }
        else // justify: full width every line
        {
        }
        m_graphics.line(x1, lineY, x2, lineY, lineColor, 2);
    }
}

void Writer::drawColorButton(
    const OW::Rect& rect,
    const TextStyle& activeStyle,
    bool hover
)
{
    m_graphics.fillRounded(rect, hover ? HOVER_BLUE : WHITE, 6);
    if (hover)
        m_graphics.outlineRounded(rect, OW::Color{200, 200, 200}, 1, 6);
    m_graphics.text(
        L"A",
        {
            rect.x,
            rect.y,
            rect.w,
            rect.h - 8
        },
        TEXT,
        16,
        true
    );
    m_graphics.fill(
        {
            rect.x + (rect.w - 22) / 2,
            rect.y + rect.h - 9,
            22,
            4
        },
        activeStyle.color
    );
}

void Writer::drawMenu()
{
    m_graphics.setFontFamily(L"Segoe UI");
    RECT client{};
    GetClientRect(window(), &client);
    const int width = std::max(320, static_cast<int>(client.right));
    const RibbonLayout layout = ribbonLayout();

    // Title bar: white, with the blue File tab, the active Home tab,
    // the document name centred, and Save / Undo / Redo on the right.
    m_graphics.fill({0, 0, width, MENU_HEIGHT}, WHITE);
    m_graphics.line(0, MENU_HEIGHT - 1, width, MENU_HEIGHT - 1, BORDER);

    const bool fileHover = m_hoverTitleCommand == CMD_PRINT_PREVIEW + 100;
    m_graphics.fillRounded(
        {layout.fileTab.x, 0, layout.fileTab.w, MENU_HEIGHT},
        m_fileMenu ? ACCENT_DARK : fileHover ? ACCENT_DARK : BLUE,
        0);
    // Square off the bottom of the File tab so it meets the ribbon cleanly.
    m_graphics.fill(
        {layout.fileTab.x, MENU_HEIGHT - 8, layout.fileTab.w, 8},
        m_fileMenu ? ACCENT_DARK : BLUE);
    m_graphics.text(
        L"File",
        {layout.fileTab.x, 0, layout.fileTab.w, MENU_HEIGHT},
        WHITE,
        13,
        true);

    auto drawTab = [&](const OW::Rect& tab, const wchar_t* label, int tabCode, int tabId)
    {
        if (m_hoverTitleCommand == tabCode)
            m_graphics.fill({tab.x, 0, tab.w, MENU_HEIGHT}, HOVER);
        m_graphics.text(
            label,
            {tab.x, 0, tab.w, MENU_HEIGHT},
            TEXT,
            13,
            true);
        if (m_activeTab == tabId)
            m_graphics.fill(
                {tab.x + 10, MENU_HEIGHT - 3, tab.w - 20, 3},
                BLUE);
    };
    drawTab(layout.homeTab, L"Home", -10, TAB_HOME);
    drawTab(layout.insertTab, L"Insert", -11, TAB_INSERT);
    drawTab(layout.drawTab, L"Draw", -12, TAB_DRAW);
    drawTab(layout.layoutTab, L"Layout", -13, TAB_LAYOUT);

    std::wstring centreTitle = L"Document1 - OfficeWare Writer";
    if (!m_document.filename.empty())
        centreTitle = getFileNameOnly(m_document.filename) + L" - OfficeWare Writer";
    if (m_document.modified)
        centreTitle += L" *";
    m_graphics.text(
        centreTitle,
        {200, 0, std::max(100, width - 360), MENU_HEIGHT},
        TEXT,
        13,
        false,
        false,
        false,
        DT_CENTER);

    // Quick access: Save (floppy icon), Undo, Redo.
    const auto drawQuickButton = [&](const OW::Rect& rect, int command, bool disabled)
    {
        const bool hover = m_hoverTitleCommand == command;
        if (hover)
            m_graphics.fillRounded(rect, HOVER_BLUE, 6);
        const int cx = rect.x + rect.w / 2;
        const int cy = rect.y + rect.h / 2;
        const OW::Color icon = disabled ? OW::Color{160, 158, 156} : TEXT;
        if (command == CMD_SAVE)
        {
            // Floppy disk: white body, blue outline, blue shutter on top,
            // pale label at the bottom. (The old version filled the whole
            // body blue, which read as a letter H.)
            m_graphics.fill({cx - 8, cy - 7, 16, 14}, WHITE);
            m_graphics.outline({cx - 8, cy - 7, 16, 14}, BLUE);
            m_graphics.fill({cx - 4, cy - 7, 8, 5}, BLUE);
            m_graphics.fill({cx - 5, cy + 1, 10, 5}, OW::Color{214, 232, 248});
            m_graphics.line(cx - 5, cy + 3, cx + 5, cy + 3, BLUE, 1);
        }
        else if (command == CMD_UNDO)
        {
            // Left arrow. The U+21A9 glyph shows as a box under Wine.
            m_graphics.line(cx + 7, cy, cx - 4, cy, icon, 2);
            m_graphics.line(cx - 4, cy, cx + 1, cy - 4, icon, 2);
            m_graphics.line(cx - 4, cy, cx + 1, cy + 4, icon, 2);
        }
        else
        {
            // Right arrow.
            m_graphics.line(cx - 7, cy, cx + 4, cy, icon, 2);
            m_graphics.line(cx + 4, cy, cx - 1, cy - 4, icon, 2);
            m_graphics.line(cx + 4, cy, cx - 1, cy + 4, icon, 2);
        }
    };
    drawQuickButton(layout.save, CMD_SAVE, false);
    drawQuickButton(layout.undo, CMD_UNDO, !canUndo());
    drawQuickButton(layout.redo, CMD_REDO, !canRedo());

    if (!m_fileMenu)
        return;

    // File menu: soft shadow, rounded white card, hover highlight,
    // separators, and the real keyboard shortcuts.
    m_graphics.fillRounded({11, MENU_HEIGHT + 3, 272, 352}, OW::Color{210, 208, 206}, 8);
    m_graphics.fillRounded({8, MENU_HEIGHT, 272, 352}, WHITE, 8);
    m_graphics.outlineRounded({8, MENU_HEIGHT, 272, 352}, BORDER, 1, 8);

    const wchar_t* items[] =
    {
        L"New",
        L"Open...",
        L"Save",
        L"Save As...",
        L"Export to Word (.docx)...",
        L"Print...",
        L"Print Preview",
        L"Exit"
    };
    const wchar_t* shortcuts[] =
    {
        L"Ctrl+N",
        L"Ctrl+O",
        L"Ctrl+S",
        L"",
        L"",
        L"Ctrl+P",
        L"",
        L""
    };

    for (int i = 0; i < 8; ++i)
    {
        const int itemY = MENU_HEIGHT + 8 + i * 42;
        if (m_hoverFileItem == i)
            m_graphics.fillRounded({16, itemY, 256, 38}, HOVER_BLUE, 6);
        m_graphics.text(
            items[i],
            {28, itemY, 150, 38},
            TEXT,
            13,
            false,
            false,
            false,
            DT_LEFT);
        if (shortcuts[i][0] != L'\0')
            m_graphics.text(
                shortcuts[i],
                {180, itemY, 80, 38},
                MUTED,
                11,
                false,
                false,
                false,
                DT_RIGHT);
    }
    m_graphics.line(24, MENU_HEIGHT + 8 + 4 * 42, 264, MENU_HEIGHT + 8 + 4 * 42, BORDER);
    m_graphics.line(24, MENU_HEIGHT + 8 + 7 * 42, 264, MENU_HEIGHT + 8 + 7 * 42, BORDER);
}

void Writer::drawToolbar()
{
    m_graphics.setFontFamily(L"Segoe UI");
    RECT client{};
    GetClientRect(window(), &client);
    const int width = std::max(320, static_cast<int>(client.right));
    const int y = MENU_HEIGHT;
    const RibbonLayout layout = ribbonLayout();

    m_graphics.fill({0, y, width, TOOLBAR_HEIGHT}, TOOLBAR);
    m_graphics.line(0, y + TOOLBAR_HEIGHT - 1, width, y + TOOLBAR_HEIGHT - 1, BORDER);

    TextStyle activeStyle =
        m_editTarget == EDIT_HEADER
            ? m_document.headerStyle
            : m_editTarget == EDIT_FOOTER
                ? m_document.footerStyle
                : m_document.style;
    const int activeAlignment = activeStyle.alignment;
    if (m_editTarget == EDIT_BODY &&
        m_cursor > 0 &&
        m_cursor <= static_cast<int>(m_document.characterStyles.size()))
    {
        activeStyle = m_document.characterStyles[m_cursor - 1];
    }

    auto hoverIs = [&](int command) { return m_hoverCommand == command; };

    if (m_activeTab == TAB_INSERT)
    {
        // Insert tab: pictures, page breaks, headers/footers, wrap.
        drawButton(layout.picture, L"Picture", false, hoverIs(CMD_INSERT_IMAGE));
        drawButton(layout.pageBreak, L"Page Break", false, hoverIs(CMD_PAGE_BREAK));
        drawButton(layout.header, L"Header", m_document.header, hoverIs(CMD_HEADER));
        drawButton(layout.footer, L"Footer", m_document.footer, hoverIs(CMD_FOOTER));
        drawButton(layout.wrap, L"Wrap: " + wrapModeName(), false, hoverIs(CMD_WRAP_TEXT));
    }
    else if (m_activeTab == TAB_DRAW)
    {
        // Draw tab: freehand pens, highlighter, eraser.
        drawButton(layout.inkBlack, L"Black Pen", m_inkTool == 1 && m_inkColor.r == 0 && m_inkColor.g == 0 && m_inkColor.b == 0, hoverIs(CMD_INK_PEN_BLACK));
        drawButton(layout.inkBlue, L"Blue Pen", m_inkTool == 1 && m_inkColor.r == 15 && m_inkColor.g == 108 && m_inkColor.b == 189, hoverIs(CMD_INK_PEN_BLUE));
        drawButton(layout.inkRed, L"Red Pen", m_inkTool == 1 && m_inkColor.r == 220 && m_inkColor.g == 38 && m_inkColor.b == 38, hoverIs(CMD_INK_PEN_RED));
        drawButton(layout.inkHighlighter, L"Highlighter", m_inkTool == 2, hoverIs(CMD_INK_HIGHLIGHTER));
        drawButton(layout.inkEraser, L"Eraser", m_inkTool == 3, hoverIs(CMD_INK_ERASER));
        drawButton(layout.inkClear, L"Clear Ink", false, hoverIs(CMD_INK_CLEAR));
    }
    else if (m_activeTab == TAB_LAYOUT)
    {
        // Layout tab: margins, line spacing, page breaks.
        const int activeParagraph = paragraphIndexAt(m_cursor);
        const float spacing = activeParagraph >= 0 && activeParagraph < static_cast<int>(m_document.paragraphs.size())
            ? m_document.paragraphs[activeParagraph].lineSpacing : 1.0f;
        std::wstring spacingLabel = L"Spacing ";
        spacingLabel += spacing < 1.1f ? L"1.0" : spacing < 1.3f ? L"1.15" : spacing < 1.75f ? L"1.5" : L"2.0";
        drawButton(layout.margin, L"Margin " + std::to_wstring(m_document.marginLeft), false, hoverIs(CMD_MARGIN));
        drawButton(layout.lineSpacing, spacingLabel, false, hoverIs(CMD_LINE_SPACING));
        drawButton(layout.pageBreak, L"Page Break", false, hoverIs(CMD_PAGE_BREAK));
    }
    else
    {
    auto hoverIs = [&](int command) { return m_hoverCommand == command; };

    // Font group.
    drawDropdownButton(layout.font, activeStyle.font, hoverIs(CMD_FONT));
    drawDropdownButton(layout.size, std::to_wstring(activeStyle.size), hoverIs(CMD_FONT_SIZE));
    drawButton(layout.bold, L"B", activeStyle.bold, hoverIs(CMD_BOLD), false, true);
    drawButton(layout.italic, L"I", activeStyle.italic, hoverIs(CMD_ITALIC), false, false, true);
    drawButton(layout.underline, L"U", activeStyle.underline, hoverIs(CMD_UNDERLINE), false, false, false, true);
    drawColorButton(layout.color, activeStyle, hoverIs(CMD_FONT_COLOR));

    // Paragraph group.
    drawAlignButton(layout.alignLeft, 0, activeAlignment == 0, hoverIs(CMD_ALIGN_LEFT));
    drawAlignButton(layout.alignCenter, 1, activeAlignment == 1, hoverIs(CMD_ALIGN_CENTER));
    drawAlignButton(layout.alignRight, 2, activeAlignment == 2, hoverIs(CMD_ALIGN_RIGHT));
    drawAlignButton(layout.alignJustify, 3, activeAlignment == 3, hoverIs(CMD_ALIGN_JUSTIFY));

    // Lists group.
    const int activeParagraph = paragraphIndexAt(m_cursor);
    const int activeListType = activeParagraph >= 0 && activeParagraph < static_cast<int>(m_document.paragraphs.size())
        ? m_document.paragraphs[activeParagraph].listType : 0;
    drawButton(layout.bullets, L"\u2022  Bullets", activeListType == 1, hoverIs(CMD_BULLET_LIST));
    drawButton(layout.numbered, L"1.  Numbered", activeListType == 2, hoverIs(CMD_NUMBERED_LIST));

    // Page group.
    drawButton(layout.margin, L"Margin " + std::to_wstring(m_document.marginLeft), false, hoverIs(CMD_MARGIN));
    drawButton(layout.header, L"Header", m_document.header, hoverIs(CMD_HEADER));
    drawButton(layout.footer, L"Footer", m_document.footer, hoverIs(CMD_FOOTER));

    // Insert group.
    drawButton(layout.picture, L"Picture", false, hoverIs(CMD_INSERT_IMAGE));
    }

    // Group separators and labels.
    const int sepTop = y + 12;
    const int sepBottom = y + TOOLBAR_HEIGHT - 26;
    const int labelY = y + TOOLBAR_HEIGHT - 22;
    auto groupLabel = [&](int x1, int x2, const wchar_t* label)
    {
        m_graphics.text(label, {x1, labelY, x2 - x1, 18}, MUTED, 11,
                        false, false, false, DT_CENTER);
    };
    auto separator = [&](int sepX)
    {
        m_graphics.line(sepX, sepTop, sepX, sepBottom, BORDER);
    };
    if (m_activeTab == TAB_INSERT)
    {
        separator(104);
        separator(218);
        separator(390);
        groupLabel(12, 104, L"Pictures");
        groupLabel(114, 218, L"Pages");
        groupLabel(228, 390, L"Header & Footer");
        groupLabel(400, 532, L"Picture Layout");
    }
    else if (m_activeTab == TAB_DRAW)
    {
        separator(272);
        separator(378);
        separator(464);
        groupLabel(12, 272, L"Pens");
        groupLabel(272, 378, L"Highlighter");
        groupLabel(378, 464, L"Eraser");
        groupLabel(464, 554, L"Ink");
    }
    else if (m_activeTab == TAB_LAYOUT)
    {
        separator(100);
        separator(224);
        groupLabel(12, 100, L"Page Setup");
        groupLabel(106, 224, L"Paragraph");
        groupLabel(230, 334, L"Pages");
    }
    else
    {
        for (int sepX : {414, 590, 796, 1064})
            separator(sepX);
        groupLabel(12, 406, L"Font");
        groupLabel(426, 582, L"Paragraph");
        groupLabel(602, 788, L"Lists");
        groupLabel(808, 1064, L"Page");
        groupLabel(1072, 1164, L"Insert");
    }
}

std::vector<std::wstring>
Writer::splitLines(
    const std::wstring& text
) const
{
    std::vector<std::wstring> lines;

    std::wstring current;

    for (wchar_t c : text)
    {
        if (c == L'\n')
        {
            lines.push_back(current);
            current.clear();
        }
        else
        {
            current += c;
        }
    }

    lines.push_back(current);

    return lines;
}

int Writer::headerAreaHeight() const
{
    if (!m_document.header) return 0;
    const std::wstring text = m_document.headerText.empty() ? L"Header" : m_document.headerText;
    int total = 0;
    int lineStart = 0;
    for (int i = 0; i <= static_cast<int>(text.size()); ++i)
    {
        if (i != static_cast<int>(text.size()) && text[i] != L'\n')
            continue;
        int lineHeight = std::max(18, m_document.headerStyle.size + 9);
        for (int p = lineStart; p < i; ++p)
            lineHeight = std::max(lineHeight, styleAtHeaderPosition(p).size + 9);
        total += lineHeight;
        lineStart = i + 1;
    }
    return std::max(42, marginPixels(m_document.marginTop) / 2 + total + 8);
}

int Writer::footerAreaHeight() const
{
    if (!m_document.footer) return 0;
    const std::wstring text = m_document.footerText.empty() ? L"Footer" : m_document.footerText;
    int total = 0;
    int lineStart = 0;
    for (int i = 0; i <= static_cast<int>(text.size()); ++i)
    {
        if (i != static_cast<int>(text.size()) && text[i] != L'\n')
            continue;
        int lineHeight = std::max(18, m_document.footerStyle.size + 9);
        for (int p = lineStart; p < i; ++p)
            lineHeight = std::max(lineHeight, styleAtFooterPosition(p).size + 9);
        total += lineHeight;
        lineStart = i + 1;
    }
    return std::max(42, marginPixels(m_document.marginBottom) / 2 + total + 8);
}

int Writer::bodyLineHeight(int lineStart, int lineLength) const
{
    if (lineLength == 1 && lineStart < static_cast<int>(m_document.text.size()) &&
        m_document.text[lineStart] == L'\xFFFC')
    {
        const EmbeddedImage* image = imageAtPosition(lineStart);
        if (image && image->wrap == 1)
            return 0; // Floating picture: its anchor line takes no space.
    }
    int height = std::max(10, m_document.style.size + 9);
    for (int i = 0; i < lineLength; ++i)
    {
        height = std::max(height, styleAt(lineStart + i).size + 9);
        if (m_document.text[lineStart + i] == L'\xFFFC')
        {
            const EmbeddedImage* image = imageAtPosition(lineStart + i);
            if (image)
                height = std::max(height, image->height + 6);
        }
    }
    float spacing = 1.0f;
    for (const Paragraph& paragraph : m_document.paragraphs)
    {
        if (lineStart >= paragraph.start && lineStart < paragraph.start + paragraph.length)
        {
            spacing = paragraph.lineSpacing;
            break;
        }
    }
    return static_cast<int>(height * spacing);
}

int Writer::pageBodyHeight() const
{
    const int top = std::max(marginPixels(m_document.marginTop), headerAreaHeight());
    const int bottom = std::max(marginPixels(m_document.marginBottom), footerAreaHeight());
    return std::max(1, 1056 - top - bottom);
}

std::vector<int> Writer::calculateLinePages(const std::vector<std::wstring>& lines) const
{
    std::vector<int> pages(lines.size(), 0);
    int page = 0;
    int used = 0;
    int lineStart = 0;
    const int bodyHeight = pageBodyHeight();
    for (size_t i = 0; i < lines.size(); ++i)
    {
        const int height = bodyLineHeight(lineStart, static_cast<int>(lines[i].size()));
        if (used > 0 && used + height > bodyHeight)
        {
            ++page;
            used = 0;
        }
        pages[i] = page;
        used += height;
        lineStart += static_cast<int>(lines[i].size()) + 1;
    }
    return pages;
}

void Writer::drawDocument(
    const std::vector<LayoutLine>& lines,
    const std::vector<int>& linePages
)
{
    // Squiggles come from the lazily rebuilt misspelling lists.
    ensureSpellChecked();

    RECT client{};
    GetClientRect(window(), &client);
    const int width = client.right;
    const int height = client.bottom;

    m_graphics.fill({0, MENU_HEIGHT + TOOLBAR_HEIGHT, width,
                     std::max(0, height - MENU_HEIGHT - TOOLBAR_HEIGHT - STATUS_BAR_HEIGHT)}, BG);

    const int pageLeft = pageX();
    const int pageW = 816;
    const int pageH = 1056;
    const int pageGap = 25;
    const int pageTop = MENU_HEIGHT + TOOLBAR_HEIGHT + 25 - m_scrollY;
    const int textX = pageLeft + marginPixels(m_document.marginLeft);
    const int textWidth = std::max(1, pageW - marginPixels(m_document.marginLeft) - marginPixels(m_document.marginRight));
    const int bodyTop = std::max(marginPixels(m_document.marginTop), headerAreaHeight());

    const int pageCount = std::max(1, lines.empty() ? 1 : linePages.back() + 1);

    auto lineWidth = [&](const LayoutLine& line) {
        SIZE size{};
        for (int c = 0; c < line.length; ++c)
        {
            if (m_document.text[line.start + c] == L'\xFFFC')
            {
                size.cx += imageWidthAt(line.start + c);
                continue;
            }
            const TextStyle& style = styleAt(line.start + c);
            m_graphics.setFontFamily(style.font);
            size.cx += m_graphics.measureSpan(m_document.text.data() + line.start + c, 1, style.size, style.bold).cx;
        }
        return static_cast<int>(size.cx);
    };

    auto paragraphForPosition = [&](int position) -> const Paragraph* {
        for (const Paragraph& paragraph : m_document.paragraphs)
            if (position >= paragraph.start && position <= paragraph.start + paragraph.length)
                return &paragraph;
        return m_document.paragraphs.empty() ? nullptr : &m_document.paragraphs.back();
    };

    auto listNumberForParagraph = [&](int paragraphIndex) {
        int number = 0;
        for (int i = std::max(0, paragraphIndex); i >= 0; --i)
        {
            if (m_document.paragraphs[i].listType != 2) break;
            ++number;
        }
        return std::max(1, number);
    };

    auto drawFormattedHeaderFooter = [&](const std::wstring& source, bool header, int pageY)
    {
        const std::wstring text = source.empty() ? (header ? L"Header" : L"Footer") : source;
        const int area = header ? headerAreaHeight() : footerAreaHeight();
        const int startY = header ? pageY + 10 : pageY + pageH - area + 5;
        int y = startY;
        int lineStart = 0;
        for (int i = 0; i <= static_cast<int>(text.size()); ++i)
        {
            if (i != static_cast<int>(text.size()) && text[i] != L'\n')
                continue;

            const int lineEnd = i;
            int lineHeight = 18;
            int widthPx = 0;
            int align = header ? m_document.headerAlignment : m_document.footerAlignment;
            for (int p = lineStart; p < lineEnd; ++p)
            {
                const TextStyle style = header ? styleAtHeaderPosition(p) : styleAtFooterPosition(p);
                lineHeight = std::max(lineHeight, style.size + 9);
                m_graphics.setFontFamily(style.font);
                widthPx += m_graphics.measureSpan(text.data() + p, 1, style.size, style.bold).cx;
                if (p == lineStart) align = style.alignment;
            }

            int x = textX;
            if (align == 1) x += std::max(0, textWidth - widthPx) / 2;
            else if (align == 2) x += std::max(0, textWidth - widthPx);

            const bool selectingThis = (header && m_editTarget == EDIT_HEADER) ||
                                       (!header && m_editTarget == EDIT_FOOTER);
            const int selFirst = selectingThis ? std::min(m_selectionStart, m_selectionEnd) : -1;
            const int selLast = selectingThis ? std::max(m_selectionStart, m_selectionEnd) : -1;
            std::vector<int> charX;
            charX.reserve(lineEnd - lineStart + 1);
            for (int p = lineStart; p < lineEnd; ++p)
            {
                charX.push_back(x);
                const TextStyle style = header ? styleAtHeaderPosition(p) : styleAtFooterPosition(p);
                m_graphics.setFontFamily(style.font);
                const SIZE cs = m_graphics.measureSpan(text.data() + p, 1, style.size, style.bold);
                if (selFirst >= 0 && p >= selFirst && p < selLast)
                    m_graphics.fill({x, y, std::max(1, static_cast<int>(cs.cx)), lineHeight + 4},
                                    OW::Color{190, 215, 255});
                m_graphics.textSpan(text.data() + p, 1, {x, y, std::max(1, static_cast<int>(cs.cx)), lineHeight + 4},
                                style.color, style.size, style.bold, style.italic, style.underline,
                                DT_LEFT | DT_SINGLELINE);
                x += cs.cx;
            }
            charX.push_back(x);
            // Spellcheck squiggles, never in print preview.
            if (!m_previewMode && !text.empty())
            {
                const std::vector<std::pair<int, int>>& misses =
                    header ? m_headerMisspellings : m_footerMisspellings;
                for (const auto& miss : misses)
                {
                    const int ws = std::max(miss.first, lineStart);
                    const int we = std::min(miss.second, lineEnd);
                    if (ws >= we)
                        continue;
                    drawSquiggle(charX[ws - lineStart], y + lineHeight - 4,
                                 charX[we - lineStart] - charX[ws - lineStart]);
                }
            }

            y += lineHeight;
            lineStart = i + 1;
        }
    };

    auto drawHeaderFooter = [&](int pageY) {
        if (m_document.header)
        {
            drawFormattedHeaderFooter(m_document.headerText, true, pageY);
            m_graphics.line(textX, pageY + headerAreaHeight() - 8,
                            textX + textWidth, pageY + headerAreaHeight() - 8, BORDER);
        }
        if (m_document.footer)
        {
            const int area = footerAreaHeight();
            m_graphics.line(textX, pageY + pageH - area + 1,
                            textX + textWidth, pageY + pageH - area + 1, BORDER);
            drawFormattedHeaderFooter(m_document.footerText, false, pageY);
        }
    };

    for (int page = 0; page < pageCount; ++page)
    {
        const int pageY = pageTop + page * (pageH + pageGap);
        m_graphics.fill({pageLeft + 5, pageY + 5, pageW, pageH}, OW::Color{205, 203, 201});
        m_graphics.fill({pageLeft, pageY, pageW, pageH}, WHITE);
        m_graphics.outline({pageLeft, pageY, pageW, pageH}, OW::Color{200, 198, 196});
        drawHeaderFooter(pageY);

        int drawY = pageY + bodyTop;
        for (size_t i = 0; i < lines.size(); ++i)
        {
            if (linePages[i] != page)
                continue;

            const LayoutLine& line = lines[i];
            const int lineHeight = layoutLineHeight(line);
            const int align = line.length == 0 ? m_document.style.alignment : std::clamp(styleAt(line.start).alignment, 0, 3);
            const int widthPx = lineWidth(line);
            const Paragraph* lineParagraph = paragraphForPosition(line.start);
            const bool isListLine = lineParagraph && lineParagraph->listType != 0;
            int lineX = textX + (isListLine ? 28 : 0) + line.xOffset;
            const int lineAvailableWidth = std::max(1, textWidth - (isListLine ? 28 : 0) - line.xOffset);
            if (line.xOffset == 0 && align == 1)
                lineX += std::max(0, lineAvailableWidth - widthPx) / 2;
            else if (line.xOffset == 0 && align == 2)
                lineX += std::max(0, lineAvailableWidth - widthPx);

            if (isListLine && line.start == lineParagraph->start)
            {
                std::wstring marker = lineParagraph->listType == 1 ? L"\x2022" : std::to_wstring(listNumberForParagraph(paragraphIndexAt(lineParagraph->start))) + L".";
                m_graphics.text(marker, {textX + 2, drawY, 22, lineHeight + 5}, OW::Color{0, 0, 0}, 12, false, false, false, DT_LEFT | DT_SINGLELINE);
            }

            // The selection range is shared with the header/footer, so the
            // body only highlights while the body is being edited. Without
            // this, selecting header text also lit up body text at the
            // same character positions.
            const int selA = m_editTarget == EDIT_BODY
                ? std::clamp(std::min(m_selectionStart, m_selectionEnd), 0, static_cast<int>(m_document.text.size()))
                : 0;
            const int selB = m_editTarget == EDIT_BODY
                ? std::clamp(std::max(m_selectionStart, m_selectionEnd), 0, static_cast<int>(m_document.text.size()))
                : 0;
            if (selA < line.start + line.length && selB > line.start)
            {
                int highlightX = lineX;
                int highlightW = 0;
                for (int c = 0; c < line.length; ++c)
                {
                    const TextStyle& style = styleAt(line.start + c);
                    m_graphics.setFontFamily(style.font);
                    const int cw = m_document.text[line.start + c] == L'\xFFFC'
                        ? imageWidthAt(line.start + c)
                        : m_graphics.measureSpan(m_document.text.data() + line.start + c, 1, style.size, style.bold).cx;
                    if (line.start + c >= selA && line.start + c < selB)
                        highlightW += cw;
                    else if (line.start + c < selA)
                        highlightX += cw;
                }
                if (highlightW > 0)
                    m_graphics.fill({highlightX, drawY, highlightW, lineHeight + 5}, OW::Color{190,215,255});
            }

            int characterX = lineX;
            std::vector<int> charX;
            charX.reserve(line.length + 1);
            int justifySpaces = 0;
            int extraPerSpace = 0;
            if (align == 3 && line.xOffset == 0 && !line.paragraphEnd && line.length > 1)
            {
                for (int c = 0; c < line.length; ++c)
                    if (iswspace(m_document.text[line.start + c])) ++justifySpaces;
                if (justifySpaces > 0)
                    extraPerSpace = std::max(0, textWidth - widthPx) / justifySpaces;
            }

            for (int c = 0; c < line.length; ++c)
            {
                const int position = line.start + c;
                charX.push_back(characterX);
                if (m_document.text[position] == L'\xFFFC')
                {
                    const EmbeddedImage* image = imageAtPosition(position);
                    const int pictureWidth = imageWidthAt(position);
                    if (image && m_graphics.dc())
                    {
                        void* bitmap = bitmapForImage(*image);
                        if (bitmap)
                        {
                            Gdiplus::Graphics graphics(m_graphics.dc());
                            graphics.DrawImage(static_cast<Gdiplus::Bitmap*>(bitmap),
                                             characterX, drawY, pictureWidth, image->height);
                        }
                        else
                        {
                            m_graphics.fill({characterX, drawY, pictureWidth, image->height}, OW::Color{230, 230, 230});
                            m_graphics.outline({characterX, drawY, pictureWidth, image->height}, BORDER);
                            m_graphics.text(L"Picture", {characterX + 8, drawY + image->height / 2 - 10, pictureWidth - 16, 20}, MUTED, 12);
                        }
                        if (image->id == m_selectedImageId)
                        {
                            m_graphics.outline({characterX, drawY, pictureWidth, image->height}, BLUE);
                            const int corners[4][2] = {
                                {characterX, drawY},
                                {characterX + pictureWidth, drawY},
                                {characterX, drawY + image->height},
                                {characterX + pictureWidth, drawY + image->height},
                            };
                            for (const auto& corner : corners)
                            {
                                m_graphics.fill({corner[0] - 4, corner[1] - 4, 8, 8}, BLUE);
                                m_graphics.outline({corner[0] - 4, corner[1] - 4, 8, 8}, WHITE);
                            }
                        }
                    }
                    characterX += pictureWidth;
                    continue;
                }
                const TextStyle& style = styleAt(position);
                m_graphics.setFontFamily(style.font);
                const SIZE cs = m_graphics.measureSpan(m_document.text.data() + position, 1, style.size, style.bold);
                m_graphics.textSpan(m_document.text.data() + position, 1,
                                {characterX, drawY, std::max(static_cast<int>(cs.cx), 1), lineHeight + 5},
                                style.color, style.size, style.bold, style.italic, style.underline,
                                DT_LEFT | DT_SINGLELINE);
                characterX += cs.cx;
                if (extraPerSpace > 0 && iswspace(m_document.text[position]))
                    characterX += extraPerSpace;
            }
            charX.push_back(characterX);
            // Spellcheck squiggles, never in print preview.
            if (!m_previewMode)
            {
                for (const auto& miss : m_bodyMisspellings)
                {
                    const int ws = std::max(miss.first, line.start);
                    const int we = std::min(miss.second, line.start + line.length);
                    if (ws >= we)
                        continue;
                    drawSquiggle(charX[ws - line.start], drawY + lineHeight - 4,
                                 charX[we - line.start] - charX[ws - line.start]);
                }
            }
            drawY += lineHeight;
        }

        // Freehand ink for this page, drawn on top of the text.
        auto drawStroke = [&](const InkStroke& stroke)
        {
            if (stroke.points.size() < 2)
                return;
            for (size_t k = 1; k < stroke.points.size(); ++k)
            {
                m_graphics.line(pageLeft + stroke.points[k - 1].x, pageY + stroke.points[k - 1].y,
                                pageLeft + stroke.points[k].x, pageY + stroke.points[k].y,
                                stroke.color, stroke.width);
            }
        };
        for (const InkStroke& stroke : m_document.strokes)
            if (stroke.page == page)
                drawStroke(stroke);
        if (m_drawingInk && m_currentStroke.page == page)
            drawStroke(m_currentStroke);
    }

    if (m_editTarget == EDIT_HEADER || m_editTarget == EDIT_FOOTER)
    {
        const bool header = m_editTarget == EDIT_HEADER;
        const std::wstring& text = header ? m_document.headerText : m_document.footerText;
        const int area = header ? headerAreaHeight() : footerAreaHeight();
        const int baseY = header ? pageTop + 10 : pageTop + pageH - area + 5;
        const int cursor = std::clamp(m_cursor, 0, static_cast<int>(text.size()));

        int lineStart = 0;
        int lineY = baseY;
        int cursorLineStart = 0;
        int cursorLineEnd = static_cast<int>(text.size());
        for (int i = 0; i <= static_cast<int>(text.size()); ++i)
        {
            if (i != static_cast<int>(text.size()) && text[i] != L'\n')
                continue;
            if (cursor >= lineStart && cursor <= i)
            {
                cursorLineStart = lineStart;
                cursorLineEnd = i;
                break;
            }
            int h = 18;
            for (int p = lineStart; p < i; ++p)
                h = std::max(h, (header ? styleAtHeaderPosition(p) : styleAtFooterPosition(p)).size + 9);
            lineY += h;
            lineStart = i + 1;
        }

        int align = header ? m_document.headerAlignment : m_document.footerAlignment;
        if (cursorLineStart < cursorLineEnd)
            align = (header ? styleAtHeaderPosition(cursorLineStart) : styleAtFooterPosition(cursorLineStart)).alignment;

        int wholeWidth = 0;
        int beforeWidth = 0;
        for (int p = cursorLineStart; p < cursorLineEnd; ++p)
        {
            const TextStyle style = header ? styleAtHeaderPosition(p) : styleAtFooterPosition(p);
            m_graphics.setFontFamily(style.font);
            const int cw = m_graphics.measureSpan(text.data() + p, 1, style.size, style.bold).cx;
            wholeWidth += cw;
            if (p < cursor) beforeWidth += cw;
        }

        int caretX = textX + beforeWidth;
        if (align == 1) caretX += std::max(0, textWidth - wholeWidth) / 2;
        else if (align == 2) caretX += std::max(0, textWidth - wholeWidth);

        if (m_cursorVisible)
        {
            TextStyle caretStyle = header ? m_document.headerStyle : m_document.footerStyle;
            if (cursor > 0 && text[cursor - 1] != L'\n')
                caretStyle = header ? styleAtHeaderPosition(cursor - 1) : styleAtFooterPosition(cursor - 1);
            m_graphics.fill({caretX, lineY, 2, std::max(20, caretStyle.size + 5)}, BLUE);
        }
        return;
    }

    const int safeCursor = std::clamp(m_cursor, 0, static_cast<int>(m_document.text.size()));
    int cursorLineIndex = 0;
    for (int i = 0; i < static_cast<int>(lines.size()); ++i)
    {
        if (safeCursor >= lines[i].start && safeCursor <= lines[i].start + lines[i].length)
        {
            cursorLineIndex = i;
            break;
        }
        if (safeCursor > lines[i].start + lines[i].length)
            cursorLineIndex = i;
    }

    if (cursorLineIndex < static_cast<int>(lines.size()) && m_cursorVisible)
    {
        const LayoutLine& line = lines[cursorLineIndex];
        const int page = linePages.empty() ? 0 : linePages[cursorLineIndex];
        int cursorY = pageTop + page * (pageH + pageGap) + bodyTop;
        for (int i = 0; i < cursorLineIndex; ++i)
            if (linePages[i] == page)
                cursorY += layoutLineHeight(lines[i]);

        const int align = line.length == 0 ? m_document.style.alignment : std::clamp(styleAt(line.start).alignment, 0, 3);
        const int widthPx = lineWidth(line);
        const int cursorParagraphIndex = paragraphIndexAt(line.start);
        const bool cursorInList = cursorParagraphIndex >= 0 && cursorParagraphIndex < static_cast<int>(m_document.paragraphs.size()) && m_document.paragraphs[cursorParagraphIndex].listType != 0;
        int cursorX = textX + (cursorInList ? 28 : 0);
        const int cursorAvailableWidth = std::max(1, textWidth - (cursorInList ? 28 : 0));
        if (align == 1) cursorX += std::max(0, cursorAvailableWidth - widthPx) / 2;
        else if (align == 2) cursorX += std::max(0, cursorAvailableWidth - widthPx);

        const int local = std::clamp(safeCursor - line.start, 0, line.length);
        for (int c = 0; c < local; ++c)
        {
            const TextStyle& style = styleAt(line.start + c);
            m_graphics.setFontFamily(style.font);
            cursorX += m_graphics.measureSpan(m_document.text.data() + line.start + c, 1, style.size, style.bold).cx;
        }
        m_graphics.fill({cursorX, cursorY, 2, layoutLineHeight(line)}, BLUE);
    }
}

void Writer::drawStatusBar(
    const std::vector<LayoutLine>& layoutLines,
    const std::vector<int>& linePages
)
{
    m_graphics.setFontFamily(L"Segoe UI");
    RECT client{};

    GetClientRect(
        window(),
        &client
    );

    int y =
        client.bottom - STATUS_BAR_HEIGHT;

    m_graphics.fill(
        {
            0,
            y,
            client.right,
            STATUS_BAR_HEIGHT
        },
        OW::Color{
            243, 242, 241
        }
    );
    m_graphics.line(0, y, client.right, y, BORDER);

    int pages = std::max(1, linePages.empty() ? 1 : linePages.back() + 1);

    int cursorLine = 1;
    int cursorColumn = 1;

    const int safeCursor =
        std::clamp(
            m_cursor,
            0,
            static_cast<int>(
                m_document.text.size()
            )
        );

    for (int i = 0;
         i < safeCursor;
         ++i)
    {
        if (m_document.text[i] == L'\n')
        {
            ++cursorLine;
            cursorColumn = 1;
        }
        else
        {
            ++cursorColumn;
        }
    }

    int wordCount = 0;
    bool inWord = false;

    for (wchar_t character :
         m_document.text)
    {
        if (iswspace(character))
        {
            inWord = false;
        }
        else if (!inWord)
        {
            ++wordCount;
            inWord = true;
        }
    }
    m_graphics.setFontFamily(L"Segoe UI");

    int currentPage = 1;
    if (!layoutLines.empty() && !linePages.empty())
    {
        int cursorLayoutLine = 0;
        for (int i = 0; i < static_cast<int>(layoutLines.size()); ++i)
        {
            if (safeCursor >= layoutLines[i].start &&
                safeCursor <= layoutLines[i].start + layoutLines[i].length)
            {
                cursorLayoutLine = i;
                break;
            }
            if (safeCursor > layoutLines[i].start + layoutLines[i].length)
                cursorLayoutLine = i;
        }
        currentPage = linePages[std::clamp(cursorLayoutLine, 0, static_cast<int>(linePages.size()) - 1)] + 1;
    }
    m_graphics.text(
        L"Page " +
        std::to_wstring(currentPage) +
        L" of " +
        std::to_wstring(pages),
        {
            10,
            y,
            150,
            STATUS_BAR_HEIGHT
        },
        OW::Color{
            90,
            90,
            90
        },
        11
    );

    std::wstring chars =
        L"Characters: " +
        std::to_wstring(
            m_document.text.size()
        );

    m_graphics.text(
        chars,
        {
            170,
            y,
            180,
            STATUS_BAR_HEIGHT
        },
        OW::Color{
            90,
            90,
            90
        },
        11
    );

    m_graphics.text(
        L"Words: " +
        std::to_wstring(wordCount) +
        L"   Ln " +
        std::to_wstring(cursorLine) +
        L", Col " +
        std::to_wstring(cursorColumn),
        {
            370,
            y,
            300,
            STATUS_BAR_HEIGHT
        },
        OW::Color{
            90,
            90,
            90
        },
        11
    );

    m_graphics.text(
        L"100%",
        {
            client.right - 70,
            y,
            60,
            STATUS_BAR_HEIGHT
        },
        OW::Color{
            90,
            90,
            90
        },
        11,
        false,
        false,
        false,
        DT_RIGHT
    );
}

void Writer::paint(HDC dc)
{
    m_graphics.begin(dc);

    RECT client{};

    GetClientRect(
        window(),
        &client
    );

    m_graphics.clear(BG);

    // Layout is built once per paint. It used to be rebuilt separately
    // by the document and again by the status bar, on every keystroke
    // and on every caret blink, which is why long documents felt slow.
    const std::vector<LayoutLine> lines = buildLayoutLines();
    const std::vector<int> linePages = calculateLayoutPages(lines);

    // Keep the scroll limit fresh here, where the layout is already
    // built, so the mouse wheel never has to rebuild it.
    {
        const int pageCount =
            std::max(1, lines.empty() ? 1 : linePages.back() + 1);
        const int contentHeight =
            pageCount * 1056 + std::max(0, pageCount - 1) * 25 + 25;
        const int viewportHeight =
            std::max(1, static_cast<int>(client.bottom - MENU_HEIGHT - TOOLBAR_HEIGHT - STATUS_BAR_HEIGHT));
        m_scrollMaximum = std::max(0, contentHeight - viewportHeight);
        m_scrollY = std::clamp(m_scrollY, 0, m_scrollMaximum);
        m_scrollTargetY = std::clamp(m_scrollTargetY, 0, m_scrollMaximum);
    }

    if (m_previewMode)
    {
        m_graphics.text(
            L"Print Preview - press Esc to close",
            {
                20,
                10,
                400,
                25
            },
            TEXT,
            14,
            true
        );

        drawDocument(lines, linePages);

        m_graphics.end();
        return;
    }

    m_graphics.setClip(
        {
            0,
            MENU_HEIGHT + TOOLBAR_HEIGHT,
            client.right,
            std::max(
                static_cast<LONG>(MENU_HEIGHT + TOOLBAR_HEIGHT),
                client.bottom -
                    MENU_HEIGHT -
                    TOOLBAR_HEIGHT -
                    STATUS_BAR_HEIGHT
            )
        }
    );

    drawDocument(lines, linePages);

    m_graphics.resetClip();

    m_graphics.setFontFamily(
        L"Segoe UI"
    );

    drawStatusBar(lines, linePages);
    drawToolbar();
    drawMenu();

    m_graphics.end();
}

void Writer::printPreview()
{
    m_fileMenu = false;
    m_showFontMenu = false;
    m_showSizeMenu = false;
    m_showColorMenu = false;
    m_previewMode = true;

    m_graphics.invalidate();
}

void Writer::copySelectionToClipboard()
{
    if (m_selectionStart == m_selectionEnd)
        return;
    const std::wstring& text =
        m_editTarget == EDIT_HEADER ? m_document.headerText :
        m_editTarget == EDIT_FOOTER ? m_document.footerText : m_document.text;
    const int first = std::clamp(std::min(m_selectionStart, m_selectionEnd), 0, static_cast<int>(text.size()));
    const int last = std::clamp(std::max(m_selectionStart, m_selectionEnd), first, static_cast<int>(text.size()));
    std::wstring selected = text.substr(static_cast<size_t>(first), static_cast<size_t>(last - first));
    selected.erase(std::remove(selected.begin(), selected.end(), L'\xFFFC'), selected.end());
    if (selected.empty() || !OpenClipboard(window()))
        return;
    EmptyClipboard();
    const size_t bytes = (selected.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (memory)
    {
        wchar_t* locked = static_cast<wchar_t*>(GlobalLock(memory));
        if (locked)
        {
            memcpy(locked, selected.c_str(), bytes);
            GlobalUnlock(memory);
            SetClipboardData(CF_UNICODETEXT, memory);
        }
        else
        {
            GlobalFree(memory);
        }
    }
    CloseClipboard();
}

void Writer::insertText(const std::wstring& text)
{
    if (text.empty())
        return;
    if (m_selectionStart != m_selectionEnd)
        deleteSelection();
    if (m_editTarget != EDIT_BODY)
    {
        std::wstring* target = m_editTarget == EDIT_HEADER ? &m_document.headerText : &m_document.footerText;
        const int position = std::clamp(m_cursor, 0, static_cast<int>(target->size()));
        EditOperation operation;
        operation.type = EditOperation::InsertText;
        operation.target = m_editTarget;
        operation.position = position;
        operation.text = text;
        operation.newStyles.assign(text.size(), m_editTarget == EDIT_HEADER ? m_document.headerStyle : m_document.footerStyle);
        operation.oldCursor = m_cursor;
        operation.oldSelectionStart = m_selectionStart;
        operation.oldSelectionEnd = m_selectionEnd;
        target->insert(static_cast<size_t>(position), text);
        if (m_editTarget == EDIT_HEADER) insertHeaderStyleRange(position, operation.newStyles);
        else insertFooterStyleRange(position, operation.newStyles);
        m_cursor = position + static_cast<int>(text.size());
        m_selectionStart = m_cursor;
        m_selectionEnd = m_cursor;
        operation.newCursor = m_cursor;
        operation.newSelectionStart = m_selectionStart;
        operation.newSelectionEnd = m_selectionEnd;
        pushUndo(std::move(operation), false);
        m_document.modified = true;
        setTitle();
        m_graphics.invalidate();
        return;
    }
    const int position = std::clamp(m_cursor, 0, static_cast<int>(m_document.text.size()));
    EditOperation operation;
    operation.type = EditOperation::InsertText;
    operation.target = EDIT_BODY;
    operation.position = position;
    operation.text = text;
    operation.newStyles.assign(text.size(), m_document.style);
    operation.oldCursor = m_cursor;
    operation.oldSelectionStart = m_selectionStart;
    operation.oldSelectionEnd = m_selectionEnd;
    for (const Paragraph& p : m_document.paragraphs) operation.oldParagraphLists.push_back(p.listType);
    m_document.text.insert(static_cast<size_t>(position), text);
    insertStyleRange(position, operation.newStyles);
    shiftImages(position, static_cast<int>(text.size()));
    m_cursor = position + static_cast<int>(text.size());
    m_selectionStart = m_cursor;
    m_selectionEnd = m_cursor;
    rebuildParagraphs();
    operation.newCursor = m_cursor;
    operation.newSelectionStart = m_selectionStart;
    operation.newSelectionEnd = m_selectionEnd;
    for (const Paragraph& p : m_document.paragraphs) operation.newParagraphLists.push_back(p.listType);
    pushUndo(std::move(operation), false);
    m_document.modified = true;
    setTitle();
    m_graphics.invalidate();
}

void Writer::pasteFromClipboard()
{
    if (!OpenClipboard(window()))
        return;
    HANDLE handle = GetClipboardData(CF_UNICODETEXT);
    if (!handle)
    {
        CloseClipboard();
        return;
    }
    const wchar_t* data = static_cast<const wchar_t*>(GlobalLock(handle));
    if (!data)
    {
        CloseClipboard();
        return;
    }
    std::wstring pasted = data;
    GlobalUnlock(handle);
    CloseClipboard();
    // A picture placeholder copied from this document has no picture
    // attached in plain text, so drop it rather than pasting a blank box.
    pasted.erase(std::remove(pasted.begin(), pasted.end(), L'\xFFFC'), pasted.end());
    if (!pasted.empty())
        insertText(pasted);
}

void Writer::insertCharacter(
    wchar_t character
)
{
    resetCursorBlink();

    if (character == L'\r')
        character = L'\n';

    const bool replacingSelection = (m_selectionStart != m_selectionEnd);
    TextStyle selectionInsertionStyle = m_document.style;
    if (replacingSelection)
    {
        const int firstSelected = std::max(0, std::min(m_selectionStart, m_selectionEnd));
        if (m_editTarget == EDIT_HEADER)
            selectionInsertionStyle = styleAtHeaderPosition(std::min(firstSelected, static_cast<int>(m_document.headerText.size())));
        else if (m_editTarget == EDIT_FOOTER)
            selectionInsertionStyle = styleAtFooterPosition(std::min(firstSelected, static_cast<int>(m_document.footerText.size())));
        else
            selectionInsertionStyle = styleAtPosition(std::min(firstSelected, static_cast<int>(m_document.text.size())));
        deleteSelection();
    }

    if (m_editTarget != EDIT_BODY)
    {
        std::wstring* target = m_editTarget == EDIT_HEADER ? &m_document.headerText : &m_document.footerText;
        syncHeaderFooterInsertionStyle();
        const TextStyle activeStyle = replacingSelection
            ? selectionInsertionStyle
            : (m_editTarget == EDIT_HEADER ? m_document.headerStyle : m_document.footerStyle);
        if (character < 32 && character != L'\n' && character != L'\t')
            return;

        const int position = std::clamp(m_cursor, 0, static_cast<int>(target->size()));
        EditOperation operation;
        operation.type = EditOperation::InsertText;
        operation.target = m_editTarget;
        operation.position = position;
        operation.text.assign(1, character);
        operation.newStyles.push_back(activeStyle);
        operation.oldCursor = m_cursor;
        operation.oldSelectionStart = m_selectionStart;
        operation.oldSelectionEnd = m_selectionEnd;

        target->insert(static_cast<size_t>(position), 1, character);
        if (m_editTarget == EDIT_HEADER) insertHeaderStyleRange(position, operation.newStyles);
        else insertFooterStyleRange(position, operation.newStyles);
        ++m_cursor;
        m_selectionStart = m_cursor;
        m_selectionEnd = m_cursor;
        operation.newCursor = m_cursor;
        operation.newSelectionStart = m_selectionStart;
        operation.newSelectionEnd = m_selectionEnd;
        pushUndo(std::move(operation), true);
        if (replacingSelection)
            coalesceSelectionReplacement();
        m_document.modified = true;
        setTitle();
        m_graphics.invalidate();
        return;
    }

    if (character < 32 && character != L'\n' && character != L'\t')
        return;

    const int position = std::clamp(m_cursor, 0, static_cast<int>(m_document.text.size()));
    int emptyListParagraph = -1;
    if (character == L'\n')
    {
        rebuildParagraphs();
        const int pi = paragraphIndexAt(position);
        if (pi >= 0 && pi < static_cast<int>(m_document.paragraphs.size()))
        {
            const Paragraph& p = m_document.paragraphs[pi];
            if (p.listType != 0 && p.length == 0 && position == p.start)
                emptyListParagraph = pi;
        }
    }
    TextStyle activeStyle = replacingSelection ? selectionInsertionStyle : m_document.style;
    if (!replacingSelection && position < static_cast<int>(m_document.text.size()))
        activeStyle = styleAtPosition(position);

    EditOperation operation;
    operation.type = EditOperation::InsertText;
    operation.target = EDIT_BODY;
    operation.position = position;
    operation.text.assign(1, character);
    operation.newStyles.push_back(activeStyle);
    operation.oldCursor = m_cursor;
    operation.oldSelectionStart = m_selectionStart;
    operation.oldSelectionEnd = m_selectionEnd;
    for (const Paragraph& p : m_document.paragraphs) operation.oldParagraphLists.push_back(p.listType);

    m_document.text.insert(static_cast<size_t>(position), 1, character);
    insertStyleRange(position, operation.newStyles);
    shiftImages(position, 1);
    ++m_cursor;
    m_selectionStart = m_cursor;
    m_selectionEnd = m_cursor;
    rebuildParagraphs();
    if (emptyListParagraph >= 0)
    {
        // Enter on an empty list item exits the list instead of creating an endless list.
        if (emptyListParagraph < static_cast<int>(m_document.paragraphs.size()))
            m_document.paragraphs[emptyListParagraph].listType = 0;
        const int next = paragraphIndexAt(m_cursor);
        if (next >= 0 && next < static_cast<int>(m_document.paragraphs.size()))
            m_document.paragraphs[next].listType = 0;
    }
    operation.newCursor = m_cursor;
    operation.newSelectionStart = m_selectionStart;
    operation.newSelectionEnd = m_selectionEnd;
    for (const Paragraph& p : m_document.paragraphs) operation.newParagraphLists.push_back(p.listType);
    pushUndo(std::move(operation), true);
    if (replacingSelection)
        coalesceSelectionReplacement();

    m_document.modified = true;
    setTitle();
    m_graphics.invalidate();
}

void Writer::deleteSelection()
{
    if (m_selectionStart == m_selectionEnd)
        return;

    int a = std::min(m_selectionStart, m_selectionEnd);
    int b = std::max(m_selectionStart, m_selectionEnd);
    std::wstring* target = nullptr;

    if (m_editTarget == EDIT_HEADER)
        target = &m_document.headerText;
    else if (m_editTarget == EDIT_FOOTER)
        target = &m_document.footerText;
    else
        target = &m_document.text;

    a = std::clamp(a, 0, static_cast<int>(target->size()));
    b = std::clamp(b, a, static_cast<int>(target->size()));
    if (a >= b)
        return;

    EditOperation operation;
    operation.type = EditOperation::DeleteText;
    operation.target = m_editTarget;
    operation.position = a;
    operation.text = target->substr(static_cast<size_t>(a), static_cast<size_t>(b - a));
    operation.oldCursor = m_cursor;
    operation.oldSelectionStart = m_selectionStart;
    operation.oldSelectionEnd = m_selectionEnd;
    if (m_editTarget == EDIT_BODY)
    {
        for (const Paragraph& p : m_document.paragraphs) operation.oldParagraphLists.push_back(p.listType);
        operation.oldStyles = stylesForRange(a, b - a);
    }
    else if (m_editTarget == EDIT_HEADER)
        operation.oldStyles = stylesForHeaderRange(a, b - a);
    else
        operation.oldStyles = stylesForFooterRange(a, b - a);

    if (m_editTarget == EDIT_BODY)
    {
        for (const EmbeddedImage& image : m_document.images)
            if (image.position >= a && image.position < b)
                operation.deletedImages.push_back(image);
        removeImagesInRange(a, b);
        shiftImages(a, -(b - a));
        eraseStyleRange(a, b - a);
    }
    else if (m_editTarget == EDIT_HEADER)
        eraseHeaderStyleRange(a, b - a);
    else
        eraseFooterStyleRange(a, b - a);
    target->erase(static_cast<size_t>(a), static_cast<size_t>(b - a));

    m_cursor = a;
    m_selectionStart = m_cursor;
    m_selectionEnd = m_cursor;
    rebuildParagraphs();
    operation.newCursor = m_cursor;
    operation.newSelectionStart = m_selectionStart;
    operation.newSelectionEnd = m_selectionEnd;
    if (m_editTarget == EDIT_BODY)
        for (const Paragraph& p : m_document.paragraphs) operation.newParagraphLists.push_back(p.listType);
    pushUndo(std::move(operation), false);

    m_document.modified = true;
    setTitle();
    m_graphics.invalidate();
}

void Writer::deleteBack()
{
    if (m_selectionStart != m_selectionEnd)
    {
        deleteSelection();
        return;
    }

    if (m_cursor <= 0)
        return;

    const int position = m_cursor - 1;
    std::wstring* target = m_editTarget == EDIT_HEADER ? &m_document.headerText :
                           m_editTarget == EDIT_FOOTER ? &m_document.footerText : &m_document.text;
    if (position >= static_cast<int>(target->size()))
        return;

    EditOperation operation;
    operation.type = EditOperation::DeleteText;
    operation.target = m_editTarget;
    operation.position = position;
    operation.text = target->substr(static_cast<size_t>(position), 1);
    operation.oldCursor = m_cursor;
    operation.oldSelectionStart = m_selectionStart;
    operation.oldSelectionEnd = m_selectionEnd;
    if (m_editTarget == EDIT_BODY)
    {
        for (const Paragraph& p : m_document.paragraphs) operation.oldParagraphLists.push_back(p.listType);
        operation.oldStyles = stylesForRange(position, 1);
    }
    else if (m_editTarget == EDIT_HEADER)
        operation.oldStyles = stylesForHeaderRange(position, 1);
    else
        operation.oldStyles = stylesForFooterRange(position, 1);

    if (m_editTarget == EDIT_BODY)
    {
        for (const EmbeddedImage& image : m_document.images)
            if (image.position == position)
                operation.deletedImages.push_back(image);
        removeImagesInRange(position, position + 1);
        shiftImages(position, -1);
        eraseStyleRange(position, 1);
    }
    else if (m_editTarget == EDIT_HEADER)
        eraseHeaderStyleRange(position, 1);
    else
        eraseFooterStyleRange(position, 1);
    target->erase(static_cast<size_t>(position), 1);

    --m_cursor;
    m_selectionStart = m_cursor;
    m_selectionEnd = m_cursor;
    rebuildParagraphs();
    if (m_editTarget == EDIT_BODY)
        for (const Paragraph& p : m_document.paragraphs) operation.newParagraphLists.push_back(p.listType);
    operation.newCursor = m_cursor;
    operation.newSelectionStart = m_selectionStart;
    operation.newSelectionEnd = m_selectionEnd;
    pushUndo(std::move(operation), false);

    m_document.modified = true;
    setTitle();
    m_graphics.invalidate();
}

void Writer::deleteForward()
{
    if (m_selectionStart != m_selectionEnd)
    {
        deleteSelection();
        return;
    }

    std::wstring* target = m_editTarget == EDIT_HEADER ? &m_document.headerText :
                           m_editTarget == EDIT_FOOTER ? &m_document.footerText : &m_document.text;
    if (m_cursor < 0 || m_cursor >= static_cast<int>(target->size()))
        return;

    EditOperation operation;
    operation.type = EditOperation::DeleteText;
    operation.target = m_editTarget;
    operation.position = m_cursor;
    operation.text = target->substr(static_cast<size_t>(m_cursor), 1);
    operation.oldCursor = m_cursor;
    operation.oldSelectionStart = m_selectionStart;
    operation.oldSelectionEnd = m_selectionEnd;
    if (m_editTarget == EDIT_BODY)
    {
        for (const Paragraph& p : m_document.paragraphs) operation.oldParagraphLists.push_back(p.listType);
        operation.oldStyles = stylesForRange(m_cursor, 1);
    }
    else if (m_editTarget == EDIT_HEADER)
        operation.oldStyles = stylesForHeaderRange(m_cursor, 1);
    else
        operation.oldStyles = stylesForFooterRange(m_cursor, 1);

    if (m_editTarget == EDIT_BODY)
    {
        for (const EmbeddedImage& image : m_document.images)
            if (image.position == m_cursor)
                operation.deletedImages.push_back(image);
        removeImagesInRange(m_cursor, m_cursor + 1);
        shiftImages(m_cursor, -1);
        eraseStyleRange(m_cursor, 1);
    }
    else if (m_editTarget == EDIT_HEADER)
        eraseHeaderStyleRange(m_cursor, 1);
    else
        eraseFooterStyleRange(m_cursor, 1);
    target->erase(static_cast<size_t>(m_cursor), 1);

    m_selectionStart = m_cursor;
    m_selectionEnd = m_cursor;
    rebuildParagraphs();
    if (m_editTarget == EDIT_BODY)
        for (const Paragraph& p : m_document.paragraphs) operation.newParagraphLists.push_back(p.listType);
    operation.newCursor = m_cursor;
    operation.newSelectionStart = m_selectionStart;
    operation.newSelectionEnd = m_selectionEnd;
    pushUndo(std::move(operation), false);

    m_document.modified = true;
    setTitle();
    m_graphics.invalidate();
}

void Writer::moveCursorLeft()
{
    if (m_cursor > 0)
        --m_cursor;

    m_selectionStart =
        m_selectionEnd =
        m_cursor;

    syncHeaderFooterInsertionStyle();

    m_graphics.invalidate();
}

void Writer::moveCursorRight()
{
    const int length =
        m_editTarget == EDIT_HEADER
            ? static_cast<int>(
                m_document.headerText.size()
            )
            : m_editTarget == EDIT_FOOTER
                ? static_cast<int>(
                    m_document.footerText.size()
                )
                : static_cast<int>(
                    m_document.text.size()
                );

    if (m_cursor < length)
        ++m_cursor;

    m_selectionStart =
        m_selectionEnd =
        m_cursor;

    syncHeaderFooterInsertionStyle();

    m_graphics.invalidate();
}

void Writer::moveCursorUp()
{
    if (m_editTarget == EDIT_BODY)
    {
        // Body text wraps: move one visual line, not one paragraph.
        moveCursorVisualLine(-1);
        return;
    }
    const std::wstring* target =
        m_editTarget == EDIT_HEADER ? &m_document.headerText :
        m_editTarget == EDIT_FOOTER ? &m_document.footerText :
        &m_document.text;

    m_cursor = std::clamp(m_cursor, 0, static_cast<int>(target->size()));

    int lineStart = m_cursor;

    while (lineStart > 0 &&
           (*target)[
               lineStart - 1
           ] != L'\n')
    {
        --lineStart;
    }

    if (lineStart == 0)
    {
        syncHeaderFooterInsertionStyle();
        return;
    }

    int column =
        m_cursor - lineStart;

    int previousEnd =
        lineStart - 1;

    int previousStart =
        previousEnd;

    while (previousStart > 0 &&
           (*target)[
               previousStart - 1
           ] != L'\n')
    {
        --previousStart;
    }

    int previousLength =
        previousEnd - previousStart;

    m_cursor =
        previousStart +
        std::min(
            column,
            previousLength
        );

    m_selectionStart =
        m_selectionEnd =
        m_cursor;

    syncHeaderFooterInsertionStyle();

    m_graphics.invalidate();
}

void Writer::moveCursorDown()
{
    if (m_editTarget == EDIT_BODY)
    {
        // Body text wraps: move one visual line, not one paragraph.
        moveCursorVisualLine(1);
        return;
    }
    const std::wstring* target =
        m_editTarget == EDIT_HEADER ? &m_document.headerText :
        m_editTarget == EDIT_FOOTER ? &m_document.footerText :
        &m_document.text;

    m_cursor = std::clamp(m_cursor, 0, static_cast<int>(target->size()));

    int lineStart = m_cursor;

    while (lineStart > 0 &&
           (*target)[
               lineStart - 1
           ] != L'\n')
    {
        --lineStart;
    }

    int column =
        m_cursor - lineStart;

    int lineEnd = m_cursor;

    while (lineEnd <
           static_cast<int>(
               (*target).size()
           ) &&
           (*target)[
               lineEnd
           ] != L'\n')
    {
        ++lineEnd;
    }

    if (lineEnd >=
        static_cast<int>(
            (*target).size()
        ))
    {
        syncHeaderFooterInsertionStyle();
        return;
    }

    int nextStart =
        lineEnd + 1;

    int nextEnd =
        nextStart;

    while (nextEnd <
           static_cast<int>(
               (*target).size()
           ) &&
           (*target)[
               nextEnd
           ] != L'\n')
    {
        ++nextEnd;
    }

    m_cursor =
        nextStart +
        std::min(
            column,
            nextEnd - nextStart
        );

    m_selectionStart =
        m_selectionEnd =
        m_cursor;

    syncHeaderFooterInsertionStyle();

    m_graphics.invalidate();
}

void Writer::moveCursorVisualLine(int direction)
{
    const std::vector<LayoutLine> lines = buildLayoutLines();
    if (lines.empty())
        return;
    const int textLength = static_cast<int>(m_document.text.size());
    const int cursor = std::clamp(m_cursor, 0, textLength);

    // Navigable lines: everything except floating-picture anchors,
    // which take no vertical space on the page.
    std::vector<int> visible;
    for (int i = 0; i < static_cast<int>(lines.size()); ++i)
        if (!lines[i].floatAnchor)
            visible.push_back(i);
    if (visible.empty())
        return;

    // The visual line the cursor is on. A cursor at the end of a
    // paragraph line (or sitting on its '\n') belongs to that line;
    // a cursor at the end of a wrapped line belongs to the next one,
    // because the next line starts exactly there.
    int at = 0;
    for (int k = 0; k < static_cast<int>(visible.size()); ++k)
    {
        const LayoutLine& line = lines[visible[k]];
        const int start = line.start;
        const int end = start + line.length;
        if (cursor >= start && cursor < end)
        {
            at = k;
            break;
        }
        if (cursor == end && line.paragraphEnd)
        {
            at = k;
            break;
        }
        at = k;
    }
    const int target = at + direction;
    if (target < 0 || target >= static_cast<int>(visible.size()))
        return;
    const LayoutLine& from = lines[visible[at]];
    const LayoutLine& to = lines[visible[target]];
    const int column = cursor - from.start;
    m_cursor = to.start + std::min(column, to.length);
    m_selectionStart = m_selectionEnd = m_cursor;
    syncHeaderFooterInsertionStyle();
    m_graphics.invalidate();
}

void Writer::selectAll()
{
    if (m_editTarget == EDIT_HEADER)
    {
        m_selectionStart = 0;

        m_selectionEnd =
            static_cast<int>(
                m_document.headerText.size()
            );

        m_cursor =
            m_selectionEnd;
    }
    else if (m_editTarget == EDIT_FOOTER)
    {
        m_selectionStart = 0;

        m_selectionEnd =
            static_cast<int>(
                m_document.footerText.size()
            );

        m_cursor =
            m_selectionEnd;
    }
    else
    {
        m_selectionStart = 0;

        m_selectionEnd =
            static_cast<int>(
                m_document.text.size()
            );

        m_cursor =
            m_selectionEnd;
    }

    m_graphics.invalidate();
}

void Writer::onChar(
    wchar_t character
)
{
    resetCursorBlink();
    if (character == L'\b')
    {
        deleteBack();
        return;
    }

    if (character == L'\r')
        character = L'\n';

    if (character >= 32 || character == L'\n' || character == L'\t')
        insertCharacter(character);
}

void Writer::onKeyDown(
    WPARAM key
)
{
    resetCursorBlink();

    if (m_previewMode)
    {
        if (key == VK_ESCAPE)
        {
            m_previewMode = false;
            m_graphics.invalidate();
        }

        return;
    }

    bool ctrl =
        (GetKeyState(VK_CONTROL) &
         0x8000) != 0;

    bool shift =
        (GetKeyState(VK_SHIFT) &
         0x8000) != 0;

    if (ctrl && key == 'Z')
    {
        undo();
        return;
    }

    if (ctrl && key == 'Y')
    {
        redo();
        return;
    }
    if (ctrl && shift && key == 'L')
    {
        toggleList(1);
        return;
    }
    if (ctrl && shift && (key == '7' || key == VK_NUMPAD7))
    {
        toggleList(2);
        return;
    }

    if (m_editTarget != EDIT_BODY)
    {
        std::wstring* target =
            m_editTarget == EDIT_HEADER
                ? &m_document.headerText
                : &m_document.footerText;

        int anchor =
            m_selectionStart;

        if (m_selectionStart ==
            m_selectionEnd)
        {
            anchor = m_cursor;
        }

        if (ctrl)
        {
            if (key == 'A')
            {
                selectAll();
                return;
            }
            if (key == 'C')
            {
                copySelectionToClipboard();
                return;
            }
            if (key == 'X')
            {
                copySelectionToClipboard();
                deleteSelection();
                return;
            }
            if (key == 'V')
            {
                pasteFromClipboard();
                return;
            }
            // File commands: without these, Ctrl+S silently did
            // nothing while the cursor was in the header/footer,
            // and the header text was lost on close.
            if (key == 'S')
            {
                onCommand(CMD_SAVE);
                return;
            }
            if (key == 'O')
            {
                onCommand(CMD_OPEN);
                return;
            }
            if (key == 'N')
            {
                newDocument();
                return;
            }
            if (key == 'P')
            {
                onCommand(CMD_PRINT);
                return;
            }
        }

        if (key == VK_LEFT)
        {
            if (!shift &&
                m_selectionStart !=
                    m_selectionEnd)
            {
                m_cursor =
                    std::min(
                        m_selectionStart,
                        m_selectionEnd
                    );
            }
            else if (m_cursor > 0)
            {
                --m_cursor;
            }
        }
        else if (key == VK_RIGHT)
        {
            if (!shift &&
                m_selectionStart !=
                    m_selectionEnd)
            {
                m_cursor =
                    std::max(
                        m_selectionStart,
                        m_selectionEnd
                    );
            }
            else if (m_cursor <
                     static_cast<int>(
                         target->size()
                     ))
            {
                ++m_cursor;
            }
        }
        else if (key == VK_HOME)
        {
            m_cursor = 0;
        }
        else if (key == VK_END)
        {
            m_cursor =
                static_cast<int>(
                    target->size()
                );
        }
        else if (key == VK_BACK)
        {
            deleteBack();
            return;
        }
        else if (key == VK_DELETE)
        {
            deleteForward();
            return;
        }
        else
        {
            return;
        }

        if (shift &&
            key != VK_BACK &&
            key != VK_DELETE)
        {
            m_selectionStart = anchor;
            m_selectionEnd = m_cursor;
        }
        else
        {
            m_selectionStart = m_cursor;
            m_selectionEnd = m_cursor;
        }

        syncHeaderFooterInsertionStyle();
        setTitle();
        m_graphics.invalidate();

        return;
    }

    if (ctrl)
    {
        switch (key)
        {
        case 'N':
            newDocument();
            return;

        case 'O':
            onCommand(CMD_OPEN);
            return;

        case 'S':
            onCommand(CMD_SAVE);
            return;

        case 'P':
            onCommand(CMD_PRINT);
            return;

        case 'A':
            selectAll();
            return;

        case VK_RETURN:
            insertPageBreak();
            return;

        case 'C':
            copySelectionToClipboard();
            return;

        case 'X':
            copySelectionToClipboard();
            deleteSelection();
            return;

        case 'V':
            pasteFromClipboard();
            return;

        case 'B':
            onCommand(CMD_BOLD);
            return;

        case 'I':
            onCommand(CMD_ITALIC);
            return;

        case 'U':
            onCommand(CMD_UNDERLINE);
            return;

        default:
            break;
        }
    }

    const int anchor =
        m_selectionStart;

    switch (key)
    {
    case VK_LEFT:
        if (!shift &&
            m_selectionStart !=
                m_selectionEnd)
        {
            m_cursor =
                std::min(
                    m_selectionStart,
                    m_selectionEnd
                );
        }
        else
        {
            if (m_cursor > 0)
                --m_cursor;
        }
        break;

    case VK_RIGHT:
        if (!shift &&
            m_selectionStart !=
                m_selectionEnd)
        {
            m_cursor =
                std::max(
                    m_selectionStart,
                    m_selectionEnd
                );
        }
        else if (
            m_cursor <
            static_cast<int>(
                m_document.text.size()
            ))
        {
            ++m_cursor;
        }
        break;

    case VK_UP:
    {
        int oldCursor = m_cursor;

        moveCursorUp();

        if (oldCursor == m_cursor)
            break;

        break;
    }

    case VK_DOWN:
    {
        int oldCursor = m_cursor;

        moveCursorDown();

        if (oldCursor == m_cursor)
            break;

        break;
    }

    case VK_BACK:
        if (m_selectedImageId != 0)
        {
            deleteSelectedImage();
            return;
        }
        deleteBack();
        return;

    case VK_DELETE:
        if (m_selectedImageId != 0)
        {
            deleteSelectedImage();
            return;
        }
        deleteForward();
        return;

    case VK_HOME:
        while (m_cursor > 0 &&
               m_document.text[
                   m_cursor - 1
               ] != L'\n')
        {
            --m_cursor;
        }
        break;

    case VK_END:
        while (m_cursor <
               static_cast<int>(
                   m_document.text.size()
               ) &&
               m_document.text[
                   m_cursor
               ] != L'\n')
        {
            ++m_cursor;
        }
        break;

    case VK_ESCAPE:
        m_fileMenu = false;
        m_showFontMenu = false;
        m_showSizeMenu = false;
        m_showColorMenu = false;
        m_selectionStart =
            m_selectionEnd =
            m_cursor;
        m_graphics.invalidate();
        return;

    default:
        return;
    }

    if (shift)
    {
        m_selectionStart = anchor;
        m_selectionEnd = m_cursor;
    }
    else
    {
        m_selectionStart =
            m_selectionEnd =
            m_cursor;
    }

    m_graphics.invalidate();
}

int Writer::textPositionFromPoint(
    int x,
    int y
)
{
    const int pageLeft = pageX(), pageW = 816, pageH = 1056, pageGap = 25;
    const int pageTop = MENU_HEIGHT + TOOLBAR_HEIGHT + 25 - m_scrollY;
    const int textX = pageLeft + marginPixels(m_document.marginLeft);
    const int textWidth = std::max(1, pageW - marginPixels(m_document.marginLeft) - marginPixels(m_document.marginRight));
    const int bodyTop = std::max(marginPixels(m_document.marginTop), headerAreaHeight());

    const auto lines = buildLayoutLines();
    const auto pages = calculateLayoutPages(lines);
    if (lines.empty())
        return 0;

    int page = y < pageTop ? 0 : (y - pageTop) / (pageH + pageGap);
    page = std::clamp(page, 0, pages.empty() ? 0 : pages.back());
    const int pageY = pageTop + page * (pageH + pageGap);
    const int localY = std::max(0, y - pageY - bodyTop);

    int selectedLine = 0;
    int runningY = 0;
    for (int i = 0; i < static_cast<int>(lines.size()); ++i)
    {
        if (pages[i] != page)
            continue;
        const int h = layoutLineHeight(lines[i]);
        if (localY < runningY + h)
        {
            selectedLine = i;
            break;
        }
        runningY += h;
        selectedLine = i;
    }

    const LayoutLine& line = lines[selectedLine];
    const int alignment = line.length == 0 ? m_document.style.alignment : std::clamp(styleAt(line.start).alignment, 0, 3);
    int totalWidth = 0;
    for (int i = 0; i < line.length; ++i)
    {
        const TextStyle& style = styleAt(line.start + i);
        m_graphics.setFontFamily(style.font);
        totalWidth += m_document.text[line.start + i] == L'\xFFFC' ? imageWidthAt(line.start + i)
            : m_graphics.measureSpan(m_document.text.data() + line.start + i, 1, style.size, style.bold).cx;
    }

    const int lineParagraphIndex = paragraphIndexAt(line.start);
    const bool listLine = lineParagraphIndex >= 0 && lineParagraphIndex < static_cast<int>(m_document.paragraphs.size()) && m_document.paragraphs[lineParagraphIndex].listType != 0;
    int lineX = textX + (listLine ? 28 : 0) + line.xOffset;
    const int lineAvailableWidth = std::max(1, textWidth - (listLine ? 28 : 0) - line.xOffset);
    if (line.xOffset == 0 && alignment == 1) lineX += std::max(0, lineAvailableWidth - totalWidth) / 2;
    else if (line.xOffset == 0 && alignment == 2) lineX += std::max(0, lineAvailableWidth - totalWidth);

    x = std::clamp(x, textX, textX + textWidth);
    int column = 0;
    int bestDistance = std::numeric_limits<int>::max();
    int currentX = lineX;
    for (int i = 0; i <= line.length; ++i)
    {
        const int distance = std::abs(x - currentX);
        if (distance < bestDistance)
        {
            bestDistance = distance;
            column = i;
        }
        if (i < line.length)
        {
            const TextStyle& style = styleAt(line.start + i);
            m_graphics.setFontFamily(style.font);
            currentX += m_document.text[line.start + i] == L'\xFFFC' ? imageWidthAt(line.start + i)
                : m_graphics.measureSpan(m_document.text.data() + line.start + i, 1, style.size, style.bold).cx;
        }
    }

    return std::clamp(line.start + column, 0, static_cast<int>(m_document.text.size()));
}

OW::Rect Writer::caretRect()
{
    if (m_editTarget != EDIT_BODY)
        return {0, 0, 0, 0};
    const std::vector<LayoutLine> lines = buildLayoutLines();
    if (lines.empty())
        return {0, 0, 0, 0};
    const std::vector<int> linePages = calculateLayoutPages(lines);
    const int safeCursor = std::clamp(m_cursor, 0, static_cast<int>(m_document.text.size()));
    int cursorLineIndex = 0;
    for (int i = 0; i < static_cast<int>(lines.size()); ++i)
    {
        if (safeCursor >= lines[i].start && safeCursor <= lines[i].start + lines[i].length)
        {
            cursorLineIndex = i;
            break;
        }
        if (safeCursor > lines[i].start + lines[i].length)
            cursorLineIndex = i;
    }
    const LayoutLine& line = lines[cursorLineIndex];
    const int page = linePages.empty() ? 0 : linePages[cursorLineIndex];
    const int pageTop = MENU_HEIGHT + TOOLBAR_HEIGHT + 25 - m_scrollY;
    const int bodyTop = std::max(marginPixels(m_document.marginTop), headerAreaHeight());
    int cursorY = pageTop + page * (1056 + 25) + bodyTop;
    for (int i = 0; i < cursorLineIndex; ++i)
        if (linePages[i] == page)
            cursorY += layoutLineHeight(lines[i]);
    const int textLeft = pageX() + marginPixels(m_document.marginLeft);
    const int textWidth = std::max(1, 816 - marginPixels(m_document.marginLeft) - marginPixels(m_document.marginRight));
    const int align = line.length == 0 ? m_document.style.alignment : std::clamp(styleAt(line.start).alignment, 0, 3);
    int widthPx = 0;
    for (int c = 0; c < line.length; ++c)
    {
        const TextStyle& style = styleAt(line.start + c);
        widthPx += m_document.text[line.start + c] == L'\xFFFC' ? imageWidthAt(line.start + c)
            : static_cast<int>(m_graphics.measureSpan(m_document.text.data() + line.start + c, 1, style.size, style.bold).cx);
    }
    const int para = paragraphIndexAt(line.start);
    const bool inList = para >= 0 && para < static_cast<int>(m_document.paragraphs.size()) &&
                        m_document.paragraphs[para].listType != 0;
    int cursorX = textLeft + (inList ? 28 : 0) + line.xOffset;
    const int avail = std::max(1, textWidth - (inList ? 28 : 0) - line.xOffset);
    if (line.xOffset == 0 && align == 1) cursorX += std::max(0, avail - widthPx) / 2;
    else if (line.xOffset == 0 && align == 2) cursorX += std::max(0, avail - widthPx);
    const int local = std::clamp(safeCursor - line.start, 0, line.length);
    for (int c = 0; c < local; ++c)
    {
        const TextStyle& style = styleAt(line.start + c);
        cursorX += m_document.text[line.start + c] == L'\xFFFC' ? imageWidthAt(line.start + c)
            : static_cast<int>(m_graphics.measureSpan(m_document.text.data() + line.start + c, 1, style.size, style.bold).cx);
    }
    return {cursorX - 2, cursorY - 2, 6, layoutLineHeight(line) + 4};
}

void Writer::invalidateCaret()
{
    const OW::Rect rect = caretRect();
    if (rect.w > 0 && rect.h > 0)
        m_graphics.invalidateRect(rect);
    else
        m_graphics.invalidate();
}

int Writer::headerFooterPositionFromPoint(int x, int y, bool header)
{
    const std::wstring& text = header ? m_document.headerText : m_document.footerText;
    const int pageW = 816;
    const int pageH = 1056;
    const int pageGap = 25;
    const int pageTop = MENU_HEIGHT + TOOLBAR_HEIGHT + 25 - m_scrollY;
    const int clickedPage = y >= pageTop ? std::max(0, (y - pageTop) / (pageH + pageGap)) : 0;
    const int pageY = pageTop + clickedPage * (pageH + pageGap);
    const int area = header ? headerAreaHeight() : footerAreaHeight();
    const int baseY = header ? pageY + 10 : pageY + pageH - area + 5;
    const int clickLocalY = y - baseY;
    int lineStart = 0;
    int lineY = 0;
    int chosenStart = 0;
    int chosenEnd = static_cast<int>(text.size());
    for (int i = 0; i <= static_cast<int>(text.size()); ++i)
    {
        if (i != static_cast<int>(text.size()) && text[i] != L'\n')
            continue;
        int lineHeight = 18;
        for (int p = lineStart; p < i; ++p)
            lineHeight = std::max(lineHeight, (header ? styleAtHeaderPosition(p) : styleAtFooterPosition(p)).size + 9);
        if (clickLocalY < lineY + lineHeight)
        {
            chosenStart = lineStart;
            chosenEnd = i;
            break;
        }
        lineY += lineHeight;
        lineStart = i + 1;
    }

    int align = header ? m_document.headerAlignment : m_document.footerAlignment;
    if (chosenStart < chosenEnd)
        align = (header ? styleAtHeaderPosition(chosenStart) : styleAtFooterPosition(chosenStart)).alignment;

    int widthPx = 0;
    for (int p = chosenStart; p < chosenEnd; ++p)
    {
        const TextStyle style = header ? styleAtHeaderPosition(p) : styleAtFooterPosition(p);
        m_graphics.setFontFamily(style.font);
        widthPx += m_graphics.measureSpan(text.data() + p, 1, style.size, style.bold).cx;
    }
    const int pageLeft = pageX();
    int lineX = pageLeft + marginPixels(m_document.marginLeft);
    const int textWidthLocal = std::max(1, pageW - marginPixels(m_document.marginLeft) - marginPixels(m_document.marginRight));
    if (align == 1) lineX += std::max(0, textWidthLocal - widthPx) / 2;
    else if (align == 2) lineX += std::max(0, textWidthLocal - widthPx);

    int column = 0;
    int best = std::numeric_limits<int>::max();
    int currentX = lineX;
    for (int p = chosenStart; p <= chosenEnd; ++p)
    {
        int d = std::abs(x - currentX);
        if (d < best) { best = d; column = p - chosenStart; }
        if (p < chosenEnd)
        {
            const TextStyle style = header ? styleAtHeaderPosition(p) : styleAtFooterPosition(p);
            m_graphics.setFontFamily(style.font);
            currentX += m_graphics.measureSpan(text.data() + p, 1, style.size, style.bold).cx;
        }
    }
    return chosenStart + column;
}


void Writer::markSpellDirty()
{
    m_spellDirty = true;
}

void Writer::scanTextForMisspellings(
    const std::wstring& text,
    std::vector<std::pair<int, int>>& out
)
{
    out.clear();
    const int n = static_cast<int>(text.size());
    int i = 0;
    while (i < n)
    {
        if (!iswalpha(text[i]))
        {
            ++i;
            continue;
        }
        const int start = i;
        while (i < n && (iswalpha(text[i]) ||
                         (text[i] == L'\'' && i + 1 < n && iswalpha(text[i + 1]))))
            ++i;
        const int end = i;
        // One-letter words are never wrong.
        if (end - start <= 1)
            continue;
        // Acronyms (NASA, DNA, USA) are never wrong.
        bool allCaps = true;
        for (int k = start; k < end; ++k)
        {
            if (!iswupper(text[k]))
            {
                allCaps = false;
                break;
            }
        }
        if (allCaps)
            continue;
        // Words glued to a number, a dot, a slash or an @ are part of
        // a filename, a version, a URL or an email address: leave them.
        if (start > 0 && (iswdigit(text[start - 1]) || text[start - 1] == L'.' ||
                          text[start - 1] == L'/' || text[start - 1] == L'@'))
            continue;
        if (end < n && (iswdigit(text[end]) || text[end] == L'.' ||
                        text[end] == L'/' || text[end] == L'@'))
            continue;
        if (!isWordCorrect(text.substr(start, end - start)))
            out.push_back({start, end});
    }
}

void Writer::ensureSpellChecked()
{
    if (!m_spellDirty)
        return;
    scanTextForMisspellings(m_document.text, m_bodyMisspellings);
    scanTextForMisspellings(m_document.headerText, m_headerMisspellings);
    scanTextForMisspellings(m_document.footerText, m_footerMisspellings);
    m_spellDirty = false;
}

bool Writer::isWordCorrect(const std::wstring& word) const
{
    const std::string lower = lowerAscii(word);
    if (lower.empty())
        return false;
    if (m_ignoredWords.count(lower) || m_customWords.count(lower))
        return true;
    if (spellWordExists(lower))
        return true;
    // Contractions and possessives: check the part before the
    // apostrophe, with the usual n't stems.
    const size_t apos = lower.find('\'');
    if (apos != std::string::npos)
    {
        const std::string base = lower.substr(0, apos);
        const std::string suffix = lower.substr(apos + 1);
        if (suffix == "s" && spellWordExists(base))
            return true;
        if (suffix == "t" && !base.empty() && base.back() == 'n')
        {
            std::string stem = base.substr(0, base.size() - 1);
            if (stem == "ca")
                stem = "can";
            else if (stem == "wo")
                stem = "will";
            else if (stem == "sha")
                stem = "shall";
            if (spellWordExists(stem))
                return true;
        }
        if ((suffix == "ll" || suffix == "re" || suffix == "ve" ||
             suffix == "d" || suffix == "m") &&
            spellWordExists(base))
            return true;
    }
    return false;
}

std::vector<std::wstring> Writer::spellingSuggestions(
    const std::wstring& word
) const
{
    const std::string lower = lowerAscii(word);
    std::vector<std::wstring> result;
    // No suggestions for contractions or possessives.
    if (lower.empty() || lower.find('\'') != std::string::npos)
        return result;
    std::set<std::string> found;
    auto tryCandidate = [&](const std::string& candidate)
    {
        if (candidate.empty() || candidate == lower)
            return;
        if (found.count(candidate))
            return;
        if (spellWordExists(candidate))
            found.insert(candidate);
    };
    const int n = static_cast<int>(lower.size());
    for (int i = 0; i < n; ++i)
    {
        std::string candidate = lower;
        candidate.erase(i, 1);
        tryCandidate(candidate);
    }
    for (int i = 0; i + 1 < n; ++i)
    {
        std::string candidate = lower;
        std::swap(candidate[i], candidate[i + 1]);
        tryCandidate(candidate);
    }
    for (int i = 0; i < n; ++i)
    {
        for (char r = 'a'; r <= 'z'; ++r)
        {
            if (r == lower[i])
                continue;
            std::string candidate = lower;
            candidate[i] = r;
            tryCandidate(candidate);
        }
    }
    for (int i = 0; i <= n; ++i)
    {
        for (char r = 'a'; r <= 'z'; ++r)
        {
            std::string candidate = lower;
            candidate.insert(i, 1, r);
            tryCandidate(candidate);
        }
    }
    std::vector<std::string> ranked(found.begin(), found.end());
    std::sort(ranked.begin(), ranked.end(),
              [&](const std::string& a, const std::string& b)
              {
                  const bool aFirst = !a.empty() && a[0] == lower[0];
                  const bool bFirst = !b.empty() && b[0] == lower[0];
                  if (aFirst != bFirst)
                      return aFirst > bFirst;
                  const int aDiff =
                      std::abs(static_cast<int>(a.size()) - n);
                  const int bDiff =
                      std::abs(static_cast<int>(b.size()) - n);
                  if (aDiff != bDiff)
                      return aDiff < bDiff;
                  return a < b;
              });
    for (size_t i = 0; i < ranked.size() && result.size() < 5; ++i)
        result.push_back(
            std::wstring(ranked[i].begin(), ranked[i].end()));
    return result;
}

bool Writer::wordBoundariesAt(
    const std::wstring& text,
    int position,
    int& start,
    int& end
) const
{
    const int n = static_cast<int>(text.size());
    if (position < 0 || position > n || n == 0)
        return false;
    int p = std::min(position, n - 1);
    if (!iswalpha(text[p]))
    {
        if (position > 0 && iswalpha(text[position - 1]))
            p = position - 1;
        else
            return false;
    }
    start = p;
    end = p + 1;
    while (start > 0 &&
           (iswalpha(text[start - 1]) ||
            (text[start - 1] == L'\'' && start - 2 >= 0 &&
             iswalpha(text[start - 2]))))
        --start;
    while (end < n &&
           (iswalpha(text[end]) ||
            (text[end] == L'\'' && end + 1 < n && iswalpha(text[end + 1]))))
        ++end;
    while (start < end && text[start] == L'\'')
        ++start;
    while (end > start && text[end - 1] == L'\'')
        --end;
    return end > start;
}

bool Writer::positionFromPoint(int x, int y, int& target, int& position)
{
    const int pageLeft = pageX();
    const int pageW = 816;
    const int pageH = 1056;
    const int pageGap = 25;
    const int pageTop = MENU_HEIGHT + TOOLBAR_HEIGHT + 25 - m_scrollY;
    if (y < pageTop)
        return false;
    const int clickedPage = std::max(0, (y - pageTop) / (pageH + pageGap));
    const int pageY = pageTop + clickedPage * (pageH + pageGap);
    if (x < pageLeft || x > pageLeft + pageW)
        return false;
    if (m_document.header &&
        y >= pageY + 10 &&
        y < pageY + headerAreaHeight())
    {
        target = EDIT_HEADER;
        position = headerFooterPositionFromPoint(x, y, true);
        return true;
    }
    if (m_document.footer &&
        y >= pageY + pageH - footerAreaHeight() &&
        y <= pageY + pageH - 5)
    {
        target = EDIT_FOOTER;
        position = headerFooterPositionFromPoint(x, y, false);
        return true;
    }
    if (y >= pageY && y <= pageY + pageH)
    {
        target = EDIT_BODY;
        position = textPositionFromPoint(x, y);
        return true;
    }
    return false;
}

void Writer::selectWordAt(int target, int position)
{
    const std::wstring* text =
        target == EDIT_HEADER
            ? &m_document.headerText
            : target == EDIT_FOOTER
                ? &m_document.footerText
                : &m_document.text;
    int start = 0;
    int end = 0;
    if (!wordBoundariesAt(*text, position, start, end))
        return;
    m_editTarget = target;
    m_selectionStart = start;
    m_selectionEnd = end;
    m_cursor = end;
    if (target == EDIT_HEADER)
        m_document.headerStyle = styleAtHeaderPosition(start);
    else if (target == EDIT_FOOTER)
        m_document.footerStyle = styleAtFooterPosition(start);
    else
        m_document.style = styleAtPosition(start);
    m_selecting = false;
    m_graphics.invalidate();
}

void Writer::replaceWord(
    int target,
    int wordStart,
    int wordEnd,
    const std::wstring& replacement
)
{
    m_editTarget = target;
    m_selectionStart = wordStart;
    m_selectionEnd = wordEnd;
    m_cursor = wordEnd;
    if (target == EDIT_HEADER)
        m_document.headerStyle = styleAtHeaderPosition(wordStart);
    else if (target == EDIT_FOOTER)
        m_document.footerStyle = styleAtFooterPosition(wordStart);
    else
        m_document.style = styleAtPosition(wordStart);
    insertText(replacement);
    // One undo step for the whole fix, not a delete plus an insert.
    coalesceSelectionReplacement();
    markSpellDirty();
    m_graphics.invalidate();
}

void Writer::drawSquiggle(int x, int y, int width)
{
    // The red wavy underline Word uses for spelling.
    const OW::Color red{220, 38, 38};
    int px = x;
    bool up = true;
    const int end = x + width;
    while (px < end)
    {
        const int next = std::min(px + 3, end);
        if (up)
            m_graphics.line(px, y + 2, next, y, red, 1);
        else
            m_graphics.line(px, y, next, y + 2, red, 1);
        up = !up;
        px = next;
    }
}

void Writer::showContextMenu(
    int x,
    int y,
    int target,
    int wordStart,
    int wordEnd,
    const std::wstring& word,
    bool misspelled
)
{
    // One menu for right-clicks: if the word under the cursor is
    // misspelled it offers the spelling fixes first, then the usual
    // Cut/Copy/Paste/Select All underneath, so a highlighted bad
    // word never hides the spelling options (or the other way round).
    std::vector<std::wstring> suggestions;
    if (misspelled)
        suggestions = spellingSuggestions(word);
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return;
    const bool capitalized = misspelled && !word.empty() && iswupper(word[0]);
    for (size_t i = 0; i < suggestions.size(); ++i)
    {
        std::wstring label = suggestions[i];
        if (capitalized && !label.empty())
            label[0] = towupper(label[0]);
        AppendMenuW(menu, MF_STRING,
                    1000 + static_cast<UINT_PTR>(i), label.c_str());
        suggestions[i] = label;
    }
    if (misspelled)
    {
        if (suggestions.empty())
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 1000,
                        L"(no suggestions)");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, 1100, L"Ignore");
        AppendMenuW(menu, MF_STRING, 1101, L"Add to Dictionary");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    const bool hasSelection = m_selectionStart != m_selectionEnd;
    AppendMenuW(menu, MF_STRING | (hasSelection ? 0 : MF_GRAYED),
                1200, L"Cut");
    AppendMenuW(menu, MF_STRING | (hasSelection ? 0 : MF_GRAYED),
                1201, L"Copy");
    AppendMenuW(menu, MF_STRING, 1202, L"Paste");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 1203, L"Select All");
    POINT point{x, y};
    ClientToScreen(window(), &point);
    SetForegroundWindow(window());
    const int choice = static_cast<int>(TrackPopupMenu(
        menu, TPM_RIGHTBUTTON | TPM_RETURNCMD,
        point.x, point.y, 0, window(), nullptr));
    PostMessageW(window(), WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (choice >= 1000 &&
        choice < 1000 + static_cast<int>(suggestions.size()))
    {
        replaceWord(target, wordStart, wordEnd,
                    suggestions[choice - 1000]);
    }
    else if (choice == 1100)
    {
        // Ignore: this word, everywhere in this document, until the
        // document is closed. It is not saved anywhere.
        const std::string lower = lowerAscii(word);
        if (!lower.empty())
            m_ignoredWords.insert(lower);
        markSpellDirty();
        m_graphics.invalidate();
    }
    else if (choice == 1101)
    {
        addWordToDictionary(word);
    }
    else
    {
        switch (choice)
        {
        case 1200:
            copySelectionToClipboard();
            deleteSelection();
            break;
        case 1201:
            copySelectionToClipboard();
            break;
        case 1202:
            pasteFromClipboard();
            break;
        case 1203:
            selectAll();
            break;
        default:
            break;
        }
    }
    m_graphics.invalidate();
}

void Writer::onMouseRightDown(int x, int y)
{
    if (m_fileMenu)
    {
        m_fileMenu = false;
        m_graphics.invalidate();
        return;
    }
    if (y < MENU_HEIGHT + TOOLBAR_HEIGHT)
        return;
    ensureSpellChecked();
    int target = EDIT_BODY;
    int position = 0;
    if (!positionFromPoint(x, y, target, position))
        return;
    const std::wstring* text =
        target == EDIT_HEADER
            ? &m_document.headerText
            : target == EDIT_FOOTER
                ? &m_document.footerText
                : &m_document.text;
    // Find the word under the cursor and whether it is misspelled,
    // before deciding what the menu holds.
    int wordStart = 0;
    int wordEnd = 0;
    std::wstring word;
    bool misspelled = false;
    if (wordBoundariesAt(*text, position, wordStart, wordEnd))
    {
        const std::vector<std::pair<int, int>>* misses =
            target == EDIT_HEADER
                ? &m_headerMisspellings
                : target == EDIT_FOOTER
                    ? &m_footerMisspellings
                    : &m_bodyMisspellings;
        word = text->substr(wordStart, wordEnd - wordStart);
        misspelled = std::any_of(
            misses->begin(), misses->end(),
            [&](const std::pair<int, int>& miss)
            {
                return miss.first == wordStart && miss.second == wordEnd;
            });
    }
    // Right-clicking inside the current selection keeps it, so Cut
    // and Copy in the menu have something to work on. If that
    // selection is exactly one misspelled word, the menu shows the
    // spelling fixes as well as the edit commands.
    const int selA = std::min(m_selectionStart, m_selectionEnd);
    const int selB = std::max(m_selectionStart, m_selectionEnd);
    if (m_selectionStart != m_selectionEnd && target == m_editTarget &&
        position >= selA && position < selB)
    {
        if (misspelled && selA == wordStart && selB == wordEnd)
        {
            showContextMenu(x, y, target, wordStart, wordEnd, word, true);
        }
        else
        {
            showContextMenu(x, y, target, 0, 0, L"", false);
        }
        return;
    }
    if (misspelled)
    {
        selectWordAt(target, position);
        showContextMenu(x, y, target, wordStart, wordEnd, word, true);
        return;
    }
    // Anywhere else: put the cursor there and offer Cut/Copy/Paste.
    m_editTarget = target;
    m_cursor = position;
    m_selectionStart = position;
    m_selectionEnd = position;
    if (target == EDIT_HEADER || target == EDIT_FOOTER)
        syncHeaderFooterInsertionStyle();
    m_graphics.invalidate();
    showContextMenu(x, y, target, 0, 0, L"", false);
}

void Writer::onMouseDoubleClick(int x, int y)
{
    if (m_fileMenu)
    {
        m_fileMenu = false;
        m_graphics.invalidate();
        return;
    }
    if (y < MENU_HEIGHT + TOOLBAR_HEIGHT)
        return;
    int target = EDIT_BODY;
    int position = 0;
    if (!positionFromPoint(x, y, target, position))
        return;
    selectWordAt(target, position);
}

void Writer::loadCustomDictionary()
{
    wchar_t exePath[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) == 0)
        return;
    std::wstring path = exePath;
    const size_t slash = path.find_last_of(L"\\/");
    m_customDictPath =
        (slash == std::wstring::npos)
            ? L"custom.dic"
            : path.substr(0, slash + 1) + L"custom.dic";
    std::ifstream file{std::filesystem::path(m_customDictPath)};
    if (!file)
        return;
    std::string line;
    while (std::getline(file, line))
    {
        const size_t first = line.find_first_not_of(" \t\r");
        const size_t last = line.find_last_not_of(" \t\r");
        if (first == std::string::npos)
            continue;
        std::string word = line.substr(first, last - first + 1);
        bool ok = !word.empty();
        for (char& ch : word)
        {
            if (ch >= 'A' && ch <= 'Z')
                ch = static_cast<char>(ch - 'A' + 'a');
            else if (ch < 'a' || ch > 'z')
                ok = false;
        }
        if (ok)
            m_customWords.insert(word);
    }
}

void Writer::addWordToDictionary(const std::wstring& word)
{
    const std::string lower = lowerAscii(word);
    if (lower.empty())
        return;
    m_customWords.insert(lower);
    m_ignoredWords.insert(lower);
    if (!m_customDictPath.empty())
    {
        std::ofstream file(
            std::filesystem::path(m_customDictPath), std::ios::app);
        if (file)
            file << lower << "\n";
    }
    markSpellDirty();
    m_graphics.invalidate();
}

void Writer::onMouseDown(
    int x,
    int y
)
{
    resetCursorBlink();

    SetFocus(window());

    m_selecting = false;

    // Title bar.
    if (y < MENU_HEIGHT)
    {
        const int titleCommand = titleCommandAt(x, y);
        if (titleCommand == CMD_PRINT_PREVIEW + 100)
        {
            m_fileMenu = !m_fileMenu;
            m_graphics.invalidate();
            return;
        }
        if (titleCommand == CMD_SAVE)
        {
            onCommand(CMD_SAVE);
            return;
        }
        if (titleCommand == CMD_UNDO)
        {
            if (canUndo()) onCommand(CMD_UNDO);
            return;
        }
        if (titleCommand == CMD_REDO)
        {
            if (canRedo()) onCommand(CMD_REDO);
            return;
        }
        if (titleCommand <= -10 && titleCommand >= -13)
        {
            m_activeTab = titleCommand == -10 ? TAB_HOME :
                          titleCommand == -11 ? TAB_INSERT :
                          titleCommand == -12 ? TAB_DRAW : TAB_LAYOUT;
            m_fileMenu = false;
            m_graphics.invalidate();
            return;
        }
        // The centred title does nothing on click.
        if (m_fileMenu)
        {
            m_fileMenu = false;
            m_graphics.invalidate();
        }
        return;
    }

    // File menu.
    if (m_fileMenu)
    {
        const int item = fileMenuItemAt(x, y);
        m_fileMenu = false;
        switch (item)
        {
        case 0: onCommand(CMD_NEW); break;
        case 1: onCommand(CMD_OPEN); break;
        case 2: onCommand(CMD_SAVE); break;
        case 3: onCommand(CMD_SAVE_AS); break;
        case 4: onCommand(CMD_EXPORT_DOCX); break;
        case 5: onCommand(CMD_PRINT); break;
        case 6: onCommand(CMD_PRINT_PREVIEW); break;
        case 7: onCommand(CMD_EXIT); break;
        default: m_graphics.invalidate(); break;
        }
        return;
    }

    m_showFontMenu = false;
    m_showSizeMenu = false;
    m_showColorMenu = false;

    // Ribbon: drawing and hit-testing share ribbonLayout(), so a button
    // can never look clickable where it is not (or vice versa).
    const int ribbonCommand = ribbonCommandAt(x, y);
    if (ribbonCommand != 0)
    {
        onCommand(ribbonCommand);
        return;
    }
    if (y >= MENU_HEIGHT && y < MENU_HEIGHT + TOOLBAR_HEIGHT)
        return; // Clicked ribbon chrome / a group label: nothing to do.

    const int pageLeft = pageX();
    const int pageW = 816;
    const int pageH = 1056;
    const int pageGap = 25;
    const int pageTop = MENU_HEIGHT + TOOLBAR_HEIGHT + 25 - m_scrollY;
    const int clickedPage = y >= pageTop ? std::max(0, (y - pageTop) / (pageH + pageGap)) : 0;
    const int pageY = pageTop + clickedPage * (pageH + pageGap);

    // Draw tab ink: pen/highlighter starts a stroke, eraser removes one.
    if (m_inkTool != 0 && y >= pageY && y <= pageY + pageH &&
        x >= pageLeft && x <= pageLeft + pageW)
    {
        if (m_inkTool == 3)
            eraseStrokeAt(x, y);
        else
            beginInkStroke(x, y);
        m_graphics.invalidate();
        return;
    }

    // Picture selection and resize handles (body area only, ink off).
    if (m_inkTool == 0 && y >= pageY && y <= pageY + pageH &&
        x >= pageLeft && x <= pageLeft + pageW)
    {
        if (m_selectedImageId != 0)
        {
            for (const EmbeddedImage& image : m_document.images)
            {
                if (image.id != m_selectedImageId)
                    continue;
                OW::Rect rect{};
                if (!pictureScreenRect(image, rect))
                    break;
                const int corners[4][2] = {
                    {rect.x, rect.y},
                    {rect.x + rect.w, rect.y},
                    {rect.x, rect.y + rect.h},
                    {rect.x + rect.w, rect.y + rect.h},
                };
                for (int c = 0; c < 4; ++c)
                {
                    if (std::abs(x - corners[c][0]) <= 7 && std::abs(y - corners[c][1]) <= 7)
                    {
                        m_resizingImage = true;
                        m_resizeImageId = image.id;
                        m_resizeCorner = c;
                        m_resizeStartX = x;
                        m_resizeStartY = y;
                        m_resizeStartWidth = image.width;
                        m_resizeStartHeight = image.height;
                        m_graphics.invalidate();
                        return;
                    }
                }
            }
        }
        selectImageAt(x, y);
        if (m_selectedImageId != 0)
        {
            m_graphics.invalidate();
            return;
        }
    }
    else if (m_selectedImageId != 0)
    {
        m_selectedImageId = 0;
        m_graphics.invalidate();
    }

    if (m_document.header &&
        y >= pageY + 10 &&
        y < pageY + headerAreaHeight() &&
        x >= pageLeft &&
        x <= pageLeft + pageW)
    {
        m_editTarget = EDIT_HEADER;

        m_cursor = headerFooterPositionFromPoint(x, y, true);
        syncHeaderFooterInsertionStyle();

        m_selectionStart =
            m_cursor;

        m_selectionEnd =
            m_cursor;

        m_selecting = true;

        m_graphics.invalidate();
        return;
    }

    if (m_document.footer &&
        y >= pageY + pageH - footerAreaHeight() &&
        y <= pageY + pageH - 5 &&
        x >= pageLeft &&
        x <= pageLeft + pageW)
    {
        m_editTarget = EDIT_FOOTER;

        m_cursor = headerFooterPositionFromPoint(x, y, false);
        syncHeaderFooterInsertionStyle();

        m_selectionStart =
            m_cursor;

        m_selectionEnd =
            m_cursor;

        m_selecting = true;

        m_graphics.invalidate();
        return;
    }

    if (x >= pageLeft &&
        x <= pageLeft + pageW &&
        y >= pageY &&
        y <= pageY + pageH)
    {
        m_cursor =
            textPositionFromPoint(
                x,
                y
            );

        m_editTarget = EDIT_BODY;
        if (m_cursor > 0 && m_cursor <= static_cast<int>(m_document.characterStyles.size()))
            m_document.style = m_document.characterStyles[m_cursor - 1];

        m_selectionStart =
            m_cursor;

        m_selectionEnd =
            m_cursor;

        m_selecting = true;

        m_graphics.invalidate();
    }
}

void Writer::onMouseMove(
    int x,
    int y
)
{
    if (m_drawingInk)
    {
        addInkPoint(x, y);
        return;
    }

    if (m_resizingImage)
    {
        for (EmbeddedImage& image : m_document.images)
        {
            if (image.id != m_resizeImageId)
                continue;
            int newWidth = m_resizeStartWidth;
            if (m_resizeCorner == 1 || m_resizeCorner == 3)
                newWidth += x - m_resizeStartX;
            else
                newWidth -= x - m_resizeStartX;
            const int maxWidth = std::max(40, 816 - marginPixels(m_document.marginLeft) - marginPixels(m_document.marginRight));
            newWidth = std::clamp(newWidth, 40, maxWidth);
            image.width = newWidth;
            image.height = std::max(10, m_resizeStartWidth > 0
                ? newWidth * m_resizeStartHeight / m_resizeStartWidth : m_resizeStartHeight);
            m_graphics.invalidate();
            return;
        }
        m_resizingImage = false;
        return;
    }

    if (m_selecting)
    {
        if (m_editTarget == EDIT_HEADER || m_editTarget == EDIT_FOOTER)
            m_cursor = headerFooterPositionFromPoint(x, y, m_editTarget == EDIT_HEADER);
        else
            m_cursor = textPositionFromPoint(x, y);

        m_selectionEnd =
            m_cursor;

        m_graphics.invalidate();
        return;
    }

    // Hover highlight for the title bar, ribbon and File menu.
    // Only repaint when the hovered control actually changes.
    int newHoverCommand = 0;
    int newHoverTitle = 0;
    int newHoverFileItem = -1;
    if (m_fileMenu)
        newHoverFileItem = fileMenuItemAt(x, y);
    if (y < MENU_HEIGHT)
        newHoverTitle = titleCommandAt(x, y);
    else if (y >= MENU_HEIGHT && y < MENU_HEIGHT + TOOLBAR_HEIGHT)
        newHoverCommand = ribbonCommandAt(x, y);
    if (newHoverCommand != m_hoverCommand ||
        newHoverTitle != m_hoverTitleCommand ||
        newHoverFileItem != m_hoverFileItem)
    {
        m_hoverCommand = newHoverCommand;
        m_hoverTitleCommand = newHoverTitle;
        m_hoverFileItem = newHoverFileItem;
        m_graphics.invalidate();
    }
}

void Writer::onTimer(UINT_PTR timerId)
{
    if (timerId == SCROLL_TIMER)
    {
        // Glide the view towards the wheel target on a fixed
        // clock, so the scroll always takes the same time no
        // matter how fast the timer ticks. 160 ms with an
        // ease-out (fast at first, slowing into the target)
        // feels like Word. Spinning the wheel again restarts
        // the glide from wherever the view is now.
        const DWORD kScrollDurationMs = 160;
        const DWORD elapsed = GetTickCount() - m_scrollAnimStart;
        if (elapsed >= kScrollDurationMs)
        {
            m_scrollY = m_scrollTargetY;
            KillTimer(window(), SCROLL_TIMER);
            m_graphics.invalidate();
            return;
        }
        const double t =
            static_cast<double>(elapsed) /
            static_cast<double>(kScrollDurationMs);
        const double eased = 1.0 - (1.0 - t) * (1.0 - t);
        m_scrollY = m_scrollAnimFrom +
            static_cast<int>(
                (m_scrollTargetY - m_scrollAnimFrom) * eased
            );
        m_graphics.invalidate();
        return;
    }
    if (timerId != CARET_TIMER)
        return;

    m_cursorVisible =
        !m_cursorVisible;

    // The old code invalidated the entire window every 500 ms, so the
    // whole document was re-laid-out and redrawn even when idle.
    invalidateCaret();
}

void Writer::onMouseUp(
    int,
    int
)
{
    if (m_drawingInk)
        endInkStroke();
    if (m_resizingImage)
    {
        m_resizingImage = false;
        for (const EmbeddedImage& image : m_document.images)
        {
            if (image.id != m_resizeImageId)
                continue;
            if (image.width != m_resizeStartWidth || image.height != m_resizeStartHeight)
            {
                EditOperation operation;
                operation.type = EditOperation::SetImageSize;
                operation.target = EDIT_BODY;
                operation.imageId = image.id;
                operation.oldImageWidth = m_resizeStartWidth;
                operation.oldImageHeight = m_resizeStartHeight;
                operation.newImageWidth = image.width;
                operation.newImageHeight = image.height;
                operation.oldCursor = m_cursor;
                operation.oldSelectionStart = m_selectionStart;
                operation.oldSelectionEnd = m_selectionEnd;
                operation.newCursor = m_cursor;
                operation.newSelectionStart = m_selectionStart;
                operation.newSelectionEnd = m_selectionEnd;
                pushUndo(std::move(operation), false);
                m_document.modified = true;
                setTitle();
            }
        }
    }
    m_selecting = false;
}

void Writer::onMouseWheel(int delta)
{
    // Accumulate the raw wheel delta (usually 120 per notch, but some
    // wheels send smaller steps) and scroll about three lines per
    // notch. The old code scrolled by delta/3 and rebuilt the whole
    // layout on every notch, which made long documents feel slow and
    // jumpy; the scroll limit is kept fresh by paint(), where the
    // layout is already built.
    m_wheelRemainder += delta;
    const int notches = m_wheelRemainder / WHEEL_DELTA;
    if (notches == 0)
        return;
    m_wheelRemainder -= notches * WHEEL_DELTA;
    if (m_scrollMaximum < 0)
    {
        // No paint has run yet: work the limit out once, the old way.
        RECT client{};
        GetClientRect(window(), &client);
        auto lines = buildLayoutLines();
        auto pages = calculateLayoutPages(lines);
        const int pageCount = std::max(1, lines.empty() ? 1 : pages.back() + 1);
        const int contentHeight = pageCount * 1056 + std::max(0, pageCount - 1) * 25 + 25;
        const int viewportHeight = std::max(1, static_cast<int>(client.bottom - MENU_HEIGHT - TOOLBAR_HEIGHT - STATUS_BAR_HEIGHT));
        m_scrollMaximum = std::max(0, contentHeight - viewportHeight);
    }
    // Move the glide target, not the view itself: the timer glides
    // m_scrollY towards it, so the page glides instead of jumping.
    // Spinning the wheel again mid-glide restarts the glide from
    // wherever the view is now, towards the new target.
    m_scrollAnimFrom = m_scrollY;
    m_scrollAnimStart = GetTickCount();
    m_scrollTargetY -= notches * 60;
    m_scrollTargetY = std::clamp(m_scrollTargetY, 0, m_scrollMaximum);
    // 16 ms is about 60 frames a second. If the timer is already
    // running, SetTimer just restarts it.
    SetTimer(window(), SCROLL_TIMER, 16, nullptr);
}

void Writer::resetCursorBlink()
{
    m_cursorVisible = true;
}

const Writer::TextStyle& Writer::styleAt(
    int position
) const
{
    if (position >= 0 && position < static_cast<int>(m_document.characterStyles.size()))
        return m_document.characterStyles[position];

    // Keep the reference-returning API used by the renderer.
    static thread_local TextStyle fallback;
    fallback = styleAtPosition(position);
    return fallback;
}

void Writer::applyStyleToSelection(
    void (Writer::*change)(TextStyle&)
)
{
    int textLength = 0;
    if (m_editTarget == EDIT_HEADER)
        textLength = static_cast<int>(m_document.headerText.size());
    else if (m_editTarget == EDIT_FOOTER)
        textLength = static_cast<int>(m_document.footerText.size());
    else
        textLength = static_cast<int>(m_document.text.size());

    int first = std::clamp(std::min(m_selectionStart, m_selectionEnd), 0, textLength);
    int last = std::clamp(std::max(m_selectionStart, m_selectionEnd), first, textLength);

    EditOperation operation;
    operation.type = EditOperation::ApplyStyle;
    operation.target = m_editTarget;
    operation.position = first;
    operation.oldCursor = m_cursor;
    operation.oldSelectionStart = m_selectionStart;
    operation.oldSelectionEnd = m_selectionEnd;

    if (m_editTarget == EDIT_HEADER || m_editTarget == EDIT_FOOTER)
    {
        const bool header = m_editTarget == EDIT_HEADER;
        if (first == last)
        {
            operation.oldStyle = header ? m_document.headerStyle : m_document.footerStyle;
            TextStyle working = m_document.style;
            (this->*change)(working);
            operation.newStyle = working;
            if (header) m_document.headerStyle = working;
            else m_document.footerStyle = working;
            m_document.style = working;
        }
        else
        {
            operation.oldStyles = header ? stylesForHeaderRange(first, last - first)
                                         : stylesForFooterRange(first, last - first);
            operation.newStyles = operation.oldStyles;
            for (TextStyle& style : operation.newStyles)
                (this->*change)(style);
            if (header) replaceHeaderStyleRange(first, last - first, operation.newStyles);
            else replaceFooterStyleRange(first, last - first, operation.newStyles);
            m_document.style = operation.newStyles.back();
            if (header)
            {
                m_document.headerStyle = operation.newStyles.back();
                m_document.headerAlignment = operation.newStyles.back().alignment;
            }
            else
            {
                m_document.footerStyle = operation.newStyles.back();
                m_document.footerAlignment = operation.newStyles.back().alignment;
            }
        }
        if (header) m_document.headerAlignment = m_document.headerStyle.alignment;
        else m_document.footerAlignment = m_document.footerStyle.alignment;
        operation.newCursor = m_cursor;
        operation.newSelectionStart = m_selectionStart;
        operation.newSelectionEnd = m_selectionEnd;
        pushUndo(std::move(operation), false);
        return;
    }

    if (first == last)
    {
        operation.oldStyle = m_document.style;
        TextStyle working = m_document.style;
        (this->*change)(working);
        m_document.style = working;
        operation.newStyle = working;
        operation.newCursor = m_cursor;
        operation.newSelectionStart = m_selectionStart;
        operation.newSelectionEnd = m_selectionEnd;
        pushUndo(std::move(operation), false);
        return;
    }

    const int length = last - first;
    operation.oldStyles = stylesForRange(first, length);
    operation.newStyles = operation.oldStyles;
    for (TextStyle& style : operation.newStyles)
        (this->*change)(style);

    replaceStyleRange(first, length, operation.newStyles);
    m_document.style = operation.newStyles.back();
    operation.newCursor = m_cursor;
    operation.newSelectionStart = m_selectionStart;
    operation.newSelectionEnd = m_selectionEnd;
    pushUndo(std::move(operation), false);
}

void Writer::toggleBold(
    TextStyle& style
)
{
    style.bold =
        !style.bold;
}

void Writer::toggleItalic(
    TextStyle& style
)
{
    style.italic =
        !style.italic;
}

void Writer::toggleUnderline(
    TextStyle& style
)
{
    style.underline =
        !style.underline;
}

void Writer::setFont(
    TextStyle& style
)
{
    style.font =
        m_document.style.font;
}

void Writer::setFontSize(
    TextStyle& style
)
{
    style.size =
        m_document.style.size;
}

void Writer::setFontAndSize(
    TextStyle& style
)
{
    style.font =
        m_document.style.font;

    style.size =
        m_document.style.size;
}

void Writer::chooseFontAndSize()
{
    TextStyle initialStyle = m_editTarget == EDIT_HEADER ? m_document.headerStyle :
                             m_editTarget == EDIT_FOOTER ? m_document.footerStyle :
                             m_document.style;
    if (m_editTarget == EDIT_BODY)
    {
        const int selectionStart = std::min(m_selectionStart, m_selectionEnd);
        if (selectionStart < static_cast<int>(m_document.text.size()))
            initialStyle = styleAtPosition(selectionStart);
    }

    LOGFONTW font{};
    lstrcpynW(font.lfFaceName, initialStyle.font.c_str(), LF_FACESIZE);
    HDC dc = GetDC(window());
    const int dpiY = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 96;
    if (dc) ReleaseDC(window(), dc);
    font.lfHeight = -MulDiv(initialStyle.size, dpiY, 72);

    CHOOSEFONTW chooser{};
    chooser.lStructSize = sizeof(chooser);
    chooser.hwndOwner = window();
    chooser.lpLogFont = &font;
    chooser.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT | CF_EFFECTS;
    chooser.iPointSize = initialStyle.size * 10;
    if (!ChooseFontW(&chooser))
        return;

    TextStyle chosen = initialStyle;
    chosen.font = font.lfFaceName;
    chosen.size = std::clamp(chooser.iPointSize / 10, 8, 200);
    chosen.bold = font.lfWeight >= FW_BOLD;
    chosen.italic = font.lfItalic != FALSE;
    chosen.underline = font.lfUnderline != FALSE;

    if (m_editTarget == EDIT_HEADER || m_editTarget == EDIT_FOOTER)
    {
        const bool header = m_editTarget == EDIT_HEADER;
        const int textLength = header ? static_cast<int>(m_document.headerText.size()) : static_cast<int>(m_document.footerText.size());
        const int first = std::clamp(std::min(m_selectionStart, m_selectionEnd), 0, textLength);
        const int last = std::clamp(std::max(m_selectionStart, m_selectionEnd), first, textLength);
        EditOperation operation;
        operation.type = EditOperation::ApplyStyle;
        operation.target = m_editTarget;
        operation.position = first;
        operation.oldCursor = operation.newCursor = m_cursor;
        operation.oldSelectionStart = operation.newSelectionStart = m_selectionStart;
        operation.oldSelectionEnd = operation.newSelectionEnd = m_selectionEnd;
        if (first == last)
        {
            operation.oldStyle = header ? m_document.headerStyle : m_document.footerStyle;
            operation.newStyle = chosen;
            if (header) m_document.headerStyle = chosen;
            else m_document.footerStyle = chosen;
        }
        else
        {
            operation.oldStyles = header ? stylesForHeaderRange(first, last - first) : stylesForFooterRange(first, last - first);
            operation.newStyles.assign(static_cast<size_t>(last - first), chosen);
            if (header) replaceHeaderStyleRange(first, last - first, operation.newStyles);
            else replaceFooterStyleRange(first, last - first, operation.newStyles);
            if (header) m_document.headerStyle = chosen;
            else m_document.footerStyle = chosen;
        }
        m_document.style = chosen;
        pushUndo(std::move(operation), false);
    }
    else
    {
        const int first = std::clamp(std::min(m_selectionStart, m_selectionEnd), 0, static_cast<int>(m_document.text.size()));
        const int last = std::clamp(std::max(m_selectionStart, m_selectionEnd), first, static_cast<int>(m_document.text.size()));
        if (first == last)
        {
            EditOperation operation;
            operation.type = EditOperation::ApplyStyle;
            operation.target = EDIT_BODY;
            operation.position = first;
            operation.oldStyle = m_document.style;
            operation.newStyle = chosen;
            operation.oldCursor = operation.newCursor = m_cursor;
            operation.oldSelectionStart = operation.newSelectionStart = m_selectionStart;
            operation.oldSelectionEnd = operation.newSelectionEnd = m_selectionEnd;
            m_document.style = chosen;
            pushUndo(std::move(operation), false);
        }
        else
        {
            EditOperation operation;
            operation.type = EditOperation::ApplyStyle;
            operation.target = EDIT_BODY;
            operation.position = first;
            operation.oldStyles = stylesForRange(first, last - first);
            operation.newStyles.assign(static_cast<size_t>(last - first), chosen);
            operation.oldCursor = operation.newCursor = m_cursor;
            operation.oldSelectionStart = operation.newSelectionStart = m_selectionStart;
            operation.oldSelectionEnd = operation.newSelectionEnd = m_selectionEnd;
            replaceStyleRange(first, last - first, operation.newStyles);
            m_document.style = chosen;
            pushUndo(std::move(operation), false);
        }
    }

    m_document.modified = true;
    setTitle();
    m_graphics.invalidate();
}

void Writer::setColor(
    TextStyle& style
)
{
    style.color =
        m_document.style.color;
}

void Writer::chooseColor()
{
    COLORREF customColors[16]{};
    const TextStyle active = m_editTarget == EDIT_HEADER ? m_document.headerStyle :
                             m_editTarget == EDIT_FOOTER ? m_document.footerStyle :
                             m_document.style;
    CHOOSECOLORW chooser{};
    chooser.lStructSize = sizeof(chooser);
    chooser.hwndOwner = window();
    chooser.rgbResult = active.color.rgb();
    chooser.lpCustColors = customColors;
    chooser.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!ChooseColorW(&chooser))
        return;

    TextStyle chosen = active;
    chosen.color = OW::Color{GetRValue(chooser.rgbResult), GetGValue(chooser.rgbResult), GetBValue(chooser.rgbResult)};

    if (m_editTarget == EDIT_HEADER || m_editTarget == EDIT_FOOTER)
    {
        const bool header = m_editTarget == EDIT_HEADER;
        const int textLength = header ? static_cast<int>(m_document.headerText.size()) : static_cast<int>(m_document.footerText.size());
        const int first = std::clamp(std::min(m_selectionStart, m_selectionEnd), 0, textLength);
        const int last = std::clamp(std::max(m_selectionStart, m_selectionEnd), first, textLength);
        EditOperation operation;
        operation.type = EditOperation::ApplyStyle;
        operation.target = m_editTarget;
        operation.position = first;
        operation.oldCursor = operation.newCursor = m_cursor;
        operation.oldSelectionStart = operation.newSelectionStart = m_selectionStart;
        operation.oldSelectionEnd = operation.newSelectionEnd = m_selectionEnd;
        if (first == last)
        {
            operation.oldStyle = active;
            operation.newStyle = chosen;
            if (header) m_document.headerStyle = chosen;
            else m_document.footerStyle = chosen;
        }
        else
        {
            operation.oldStyles = header ? stylesForHeaderRange(first, last - first) : stylesForFooterRange(first, last - first);
            operation.newStyles.assign(static_cast<size_t>(last - first), chosen);
            if (header) replaceHeaderStyleRange(first, last - first, operation.newStyles);
            else replaceFooterStyleRange(first, last - first, operation.newStyles);
            if (header) m_document.headerStyle = chosen;
            else m_document.footerStyle = chosen;
        }
        m_document.style = chosen;
        pushUndo(std::move(operation), false);
    }
    else
    {
        const int first = std::clamp(std::min(m_selectionStart, m_selectionEnd), 0, static_cast<int>(m_document.text.size()));
        const int last = std::clamp(std::max(m_selectionStart, m_selectionEnd), first, static_cast<int>(m_document.text.size()));
        EditOperation operation;
        operation.type = EditOperation::ApplyStyle;
        operation.target = EDIT_BODY;
        operation.position = first;
        operation.oldCursor = operation.newCursor = m_cursor;
        operation.oldSelectionStart = operation.newSelectionStart = m_selectionStart;
        operation.oldSelectionEnd = operation.newSelectionEnd = m_selectionEnd;
        if (first == last)
        {
            operation.oldStyle = m_document.style;
            operation.newStyle = chosen;
            m_document.style = chosen;
        }
        else
        {
            operation.oldStyles = stylesForRange(first, last - first);
            operation.newStyles.assign(static_cast<size_t>(last - first), chosen);
            replaceStyleRange(first, last - first, operation.newStyles);
            m_document.style = chosen;
        }
        pushUndo(std::move(operation), false);
    }

    m_document.modified = true;
    setTitle();
    m_graphics.invalidate();
}

void Writer::alignSelection(
    int alignment
)
{
    alignment = std::clamp(alignment, 0, 3);

    EditOperation operation;
    operation.type = EditOperation::SetAlignment;
    operation.target = m_editTarget;
    operation.oldCursor = m_cursor;
    operation.oldSelectionStart = m_selectionStart;
    operation.oldSelectionEnd = m_selectionEnd;
    operation.newAlignment = alignment;

    if (m_editTarget == EDIT_HEADER || m_editTarget == EDIT_FOOTER)
    {
        const bool header = m_editTarget == EDIT_HEADER;
        const int textLength = header ? static_cast<int>(m_document.headerText.size()) : static_cast<int>(m_document.footerText.size());
        int first = std::clamp(std::min(m_selectionStart, m_selectionEnd), 0, textLength);
        int last = std::clamp(std::max(m_selectionStart, m_selectionEnd), first, textLength);

        if (first == last)
        {
            operation.oldAlignment = header ? m_document.headerAlignment : m_document.footerAlignment;
            operation.newAlignment = alignment;
            if (header)
            {
                m_document.headerAlignment = alignment;
                m_document.headerStyle.alignment = alignment;
                m_document.style = m_document.headerStyle;
            }
            else
            {
                m_document.footerAlignment = alignment;
                m_document.footerStyle.alignment = alignment;
                m_document.style = m_document.footerStyle;
            }
        }
        else
        {
            operation.position = first;
            operation.oldStyles = header ? stylesForHeaderRange(first, last - first) : stylesForFooterRange(first, last - first);
            operation.newStyles = operation.oldStyles;
            for (TextStyle& style : operation.newStyles) style.alignment = alignment;
            if (header) replaceHeaderStyleRange(first, last - first, operation.newStyles);
            else replaceFooterStyleRange(first, last - first, operation.newStyles);
            m_document.style = operation.newStyles.back();
            if (header)
            {
                m_document.headerStyle = operation.newStyles.back();
                m_document.headerAlignment = alignment;
            }
            else
            {
                m_document.footerStyle = operation.newStyles.back();
                m_document.footerAlignment = alignment;
            }
        }
        operation.newCursor = m_cursor;
        operation.newSelectionStart = m_selectionStart;
        operation.newSelectionEnd = m_selectionEnd;
        pushUndo(std::move(operation), false);
        m_document.modified = true;
        m_graphics.invalidate();
        return;
    }

    int first = std::clamp(std::min(m_selectionStart, m_selectionEnd), 0, static_cast<int>(m_document.text.size()));
    int last = std::clamp(std::max(m_selectionStart, m_selectionEnd), first, static_cast<int>(m_document.text.size()));

    int lineStart = first;
    while (lineStart > 0 && m_document.text[lineStart - 1] != L'\n')
        --lineStart;

    int lineEnd = last;
    if (first == last)
        lineEnd = lineStart;
    while (lineEnd < static_cast<int>(m_document.text.size()) && m_document.text[lineEnd] != L'\n')
        ++lineEnd;

    operation.position = lineStart;
    operation.oldStyles = stylesForRange(lineStart, lineEnd - lineStart);
    operation.newStyles = operation.oldStyles;
    for (TextStyle& style : operation.newStyles)
        style.alignment = alignment;

    if (!operation.newStyles.empty())
    {
        replaceStyleRange(lineStart, lineEnd - lineStart, operation.newStyles);
        m_document.style.alignment = alignment;
    }
    else
    {
        operation.oldStyle = m_document.style;
        operation.newStyle = m_document.style;
        operation.newStyle.alignment = alignment;
        m_document.style.alignment = alignment;
    }

    operation.newCursor = m_cursor;
    operation.newSelectionStart = m_selectionStart;
    operation.newSelectionEnd = m_selectionEnd;
    pushUndo(std::move(operation), false);
    rebuildParagraphs();
    m_document.modified = true;
}

void Writer::editMargins()
{
    PAGESETUPDLGW setup{};
    setup.lStructSize = sizeof(setup);
    setup.hwndOwner = window();
    setup.Flags = PSD_MARGINS | PSD_MINMARGINS;
    setup.rtMargin.left = m_document.marginLeft * 1000 / 72;
    setup.rtMargin.right = m_document.marginRight * 1000 / 72;
    setup.rtMargin.top = m_document.marginTop * 1000 / 72;
    setup.rtMargin.bottom = m_document.marginBottom * 1000 / 72;

    if (!PageSetupDlgW(&setup))
        return;

    auto toPoints = [](LONG value) {
        return std::clamp(static_cast<int>(value * 72 / 1000), 8, 500);
    };

    EditOperation operation;
    operation.type = EditOperation::SetMargins;
    operation.oldMarginLeft = m_document.marginLeft;
    operation.oldMarginRight = m_document.marginRight;
    operation.oldMarginTop = m_document.marginTop;
    operation.oldMarginBottom = m_document.marginBottom;
    operation.oldCursor = m_cursor;
    operation.oldSelectionStart = m_selectionStart;
    operation.oldSelectionEnd = m_selectionEnd;

    m_document.marginLeft = toPoints(setup.rtMargin.left);
    m_document.marginRight = toPoints(setup.rtMargin.right);
    m_document.marginTop = toPoints(setup.rtMargin.top);
    m_document.marginBottom = toPoints(setup.rtMargin.bottom);

    operation.newMarginLeft = m_document.marginLeft;
    operation.newMarginRight = m_document.marginRight;
    operation.newMarginTop = m_document.marginTop;
    operation.newMarginBottom = m_document.marginBottom;
    operation.newCursor = m_cursor;
    operation.newSelectionStart = m_selectionStart;
    operation.newSelectionEnd = m_selectionEnd;
    pushUndo(std::move(operation), false);

    reflowBodyText();
    m_document.modified = true;
    setTitle();
    m_graphics.invalidate();
}

void Writer::reflowBodyText()
{
    // Layout is now calculated without inserting synthetic newline characters.
    // This keeps document positions stable and lets undo/redo operate on real text.
    rebuildRunsFromStyleCache();
    normalizeStyleRuns();
    rebuildStyleCache();
    rebuildParagraphs();
    m_cursor = std::clamp(m_cursor, 0, static_cast<int>(m_document.text.size()));
    m_selectionStart = std::clamp(m_selectionStart, 0, static_cast<int>(m_document.text.size()));
    m_selectionEnd = std::clamp(m_selectionEnd, 0, static_cast<int>(m_document.text.size()));
}

std::wstring Writer::getFileNameOnly(
    const std::wstring& path
) const
{
    size_t slash =
        path.find_last_of(
            L"\\/"
        );

    if (slash == std::wstring::npos)
        return path;

    return path.substr(
        slash + 1
    );
}

std::wstring Writer::getFileExtension(
    const std::wstring& path
) const
{
    size_t slash =
        path.find_last_of(
            L"\\/"
        );

    size_t dot =
        path.find_last_of(
            L'.'
        );

    if (dot == std::wstring::npos ||
        (slash != std::wstring::npos &&
         dot < slash))
    {
        return {};
    }

    return path.substr(
        dot
    );
}

bool Writer::saveOWDOC(
    const std::wstring& filename
)
{
    if (filename.empty())
        return false;

    // Write beside the destination first. A failed write must never truncate
    // the user's last good document.
    const std::wstring temporaryName = filename + L".owtmp";
    const std::filesystem::path temporaryPath(temporaryName);
    std::error_code cleanupError;
    std::filesystem::remove(temporaryPath, cleanupError);
    struct TemporaryFileCleanup
    {
        const std::filesystem::path& path;
        bool committed = false;
        ~TemporaryFileCleanup()
        {
            if (!committed)
            {
                std::error_code ignored;
                std::filesystem::remove(path, ignored);
            }
        }
    } temporaryCleanup{temporaryPath};

    std::ofstream file(
        temporaryPath,
        std::ios::binary | std::ios::trunc
    );

    if (!file)
        return false;

    file.write(
        "OWDOC",
        5
    );

    // Format version 9: paragraph records carry line spacing (v8 records
    // held listType only, and Jean already ran a v8 build, so the version
    // has to change or his v8 files would misread).
    writeU32(file, 9);

    const std::string text =
        wideToUTF8(
            m_document.text
        );

    if (!m_document.text.empty() &&
        text.empty())
    {
        return false;
    }

    writeString(
        file,
        text
    );

    writeTextStyle(file, m_document.style);

    rebuildRunsFromStyleCache();
    normalizeStyleRuns();

    if (m_document.runs.size() > static_cast<size_t>(std::numeric_limits<unsigned int>::max()))
        return false;

    writeU32(file, static_cast<unsigned int>(m_document.runs.size()));
    for (const TextRun& run : m_document.runs)
    {
        writeU32(file, static_cast<unsigned int>(std::max(0, run.start)));
        writeU32(file, static_cast<unsigned int>(std::max(0, run.length)));
        writeTextStyle(file, run.style);
        if (!file)
            return false;
    }
    writeU32(
        file,
        static_cast<unsigned int>(
            std::clamp(
                m_document.marginLeft,
                8,
                500
            )
        )
    );

    writeU32(
        file,
        static_cast<unsigned int>(
            std::clamp(
                m_document.marginRight,
                8,
                500
            )
        )
    );

    writeU32(
        file,
        static_cast<unsigned int>(
            std::clamp(
                m_document.marginTop,
                8,
                500
            )
        )
    );

    writeU32(
        file,
        static_cast<unsigned int>(
            std::clamp(
                m_document.marginBottom,
                8,
                500
            )
        )
    );

    writeU32(
        file,
        m_document.header
            ? 1u
            : 0u
    );

    writeU32(
        file,
        m_document.footer
            ? 1u
            : 0u
    );

    writeU32(
        file,
        static_cast<unsigned int>(
            std::clamp(
                m_document.headerAlignment,
                0,
                3
            )
        )
    );

    writeU32(
        file,
        static_cast<unsigned int>(
            std::clamp(
                m_document.footerAlignment,
                0,
                3
            )
        )
    );

    const std::string headerText =
        wideToUTF8(
            m_document.headerText
        );

    if (!m_document.headerText.empty() &&
        headerText.empty())
    {
        return false;
    }

    writeString(
        file,
        headerText
    );

    const std::string footerText =
        wideToUTF8(
            m_document.footerText
        );

    if (!m_document.footerText.empty() &&
        footerText.empty())
    {
        return false;
    }

    writeString(
        file,
        footerText
    );

    writeTextStyle(file, m_document.headerStyle);
    writeTextStyle(file, m_document.footerStyle);

    rebuildHeaderFooterStyleRuns();
    if (m_document.headerRuns.size() > static_cast<size_t>(std::numeric_limits<unsigned int>::max()) ||
        m_document.footerRuns.size() > static_cast<size_t>(std::numeric_limits<unsigned int>::max()))
        return false;

    writeU32(file, static_cast<unsigned int>(m_document.headerRuns.size()));
    for (const TextRun& run : m_document.headerRuns)
    {
        writeU32(file, static_cast<unsigned int>(std::max(0, run.start)));
        writeU32(file, static_cast<unsigned int>(std::max(0, run.length)));
        writeTextStyle(file, run.style);
    }

    writeU32(file, static_cast<unsigned int>(m_document.footerRuns.size()));
    for (const TextRun& run : m_document.footerRuns)
    {
        writeU32(file, static_cast<unsigned int>(std::max(0, run.start)));
        writeU32(file, static_cast<unsigned int>(std::max(0, run.length)));
        writeTextStyle(file, run.style);
    }

    rebuildParagraphs();
    if (m_document.paragraphs.size() > static_cast<size_t>(std::numeric_limits<unsigned int>::max()))
        return false;
    writeU32(file, static_cast<unsigned int>(m_document.paragraphs.size()));
    for (const Paragraph& paragraph : m_document.paragraphs)
    {
        writeU32(file, static_cast<unsigned int>(std::clamp(paragraph.listType, 0, 2)));
        // Line spacing as a percent (100 = single, 115, 150, 200).
        // Format version 9: this second value is new; v8 files don't have it.
        writeU32(file, static_cast<unsigned int>(
            std::clamp(static_cast<int>(paragraph.lineSpacing * 100.0f + 0.5f), 100, 200)));
    }

    // Pictures (format version 7): position, display size, then the
    // original file bytes. Older .owdoc files simply have no section.
    if (m_document.images.size() > 50)
        return false;
    writeU32(file, static_cast<unsigned int>(m_document.images.size()));
    for (const EmbeddedImage& image : m_document.images)
    {
        if (image.data.size() > 20u * 1024u * 1024u)
            return false;
        writeU32(file, static_cast<unsigned int>(std::max(0, image.position)));
        writeU32(file, static_cast<unsigned int>(std::clamp(image.width, 1, 2000)));
        writeU32(file, static_cast<unsigned int>(std::clamp(image.height, 1, 2000)));
        writeU32(file, static_cast<unsigned int>(std::clamp(image.wrap, 0, 2)));
        writeU32(file, static_cast<unsigned int>(image.data.size()));
        if (!image.data.empty())
            file.write(reinterpret_cast<const char*>(image.data.data()),
                       static_cast<std::streamsize>(image.data.size()));
        if (!file)
            return false;
    }

    // Ink strokes (format version 8).
    if (m_document.strokes.size() > 1000)
        return false;
    writeU32(file, static_cast<unsigned int>(m_document.strokes.size()));
    for (const InkStroke& stroke : m_document.strokes)
    {
        if (stroke.points.size() > 10000)
            return false;
        writeU32(file, static_cast<unsigned int>(std::max(0, stroke.id)));
        writeU32(file, static_cast<unsigned int>(std::max(0, stroke.page)));
        writeU32(file, static_cast<unsigned int>(std::clamp(static_cast<int>(stroke.color.r), 0, 255)));
        writeU32(file, static_cast<unsigned int>(std::clamp(static_cast<int>(stroke.color.g), 0, 255)));
        writeU32(file, static_cast<unsigned int>(std::clamp(static_cast<int>(stroke.color.b), 0, 255)));
        writeU32(file, static_cast<unsigned int>(std::clamp(stroke.width, 1, 50)));
        writeU32(file, static_cast<unsigned int>(stroke.points.size()));
        for (const POINT& point : stroke.points)
        {
            writeU32(file, static_cast<unsigned int>(std::clamp(static_cast<int>(point.x), 0, 5000)));
            writeU32(file, static_cast<unsigned int>(std::clamp(static_cast<int>(point.y), 0, 5000)));
        }
        if (!file)
            return false;
    }

    file.flush();

    if (!file)
        return false;

    file.close();

    if (file.fail())
    {
        std::filesystem::remove(temporaryPath, cleanupError);
        return false;
    }

    // MOVEFILE_REPLACE_EXISTING keeps replacement atomic on the same volume.
    if (!MoveFileExW(
            temporaryName.c_str(),
            filename.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH
        ))
    {
        return false;
    }

    temporaryCleanup.committed = true;
    return true;
}

bool Writer::loadOWDOC(
    const std::wstring& filename
)
{
    if (filename.empty())
        return false;

    std::ifstream file(
        std::filesystem::path(filename),
        std::ios::binary
    );

    if (!file)
        return false;

    auto showCorrupt =
        [this]()
        {
            MessageBoxW(
                window(),
                L"The OfficeWare Writer document is incomplete or corrupted.",
                L"OfficeWare Writer",
                MB_OK | MB_ICONERROR
            );

            return false;
        };

    char magic[5]{};

    if (!file.read(
            magic,
            sizeof(magic)
        ))
    {
        return showCorrupt();
    }

    if (std::string(
            magic,
            sizeof(magic)
        ) != "OWDOC")
    {
        MessageBoxW(
            window(),
            L"This is not a valid OfficeWare Writer document.",
            L"OfficeWare Writer",
            MB_OK | MB_ICONERROR
        );

        return false;
    }

    unsigned int version = 0;

    if (!readU32(
            file,
            version
        ))
    {
        return showCorrupt();
    }

    if (version != 2 && version != 3 && version != 4 && version != 5 && version != 6 && version != 7 && version != 8 && version != 9)
    {
        MessageBoxW(
            window(),
            L"This .owdoc version is not supported.",
            L"OfficeWare Writer",
            MB_OK | MB_ICONERROR
        );

        return false;
    }

    Document loaded;

    std::string value;

    if (!readString(
            file,
            value
        ))
    {
        return showCorrupt();
    }

    if (!value.empty())
    {
        loaded.text =
            utf8ToWide(value);

        if (loaded.text.empty())
            return showCorrupt();
    }

    if (!readTextStyle(
            file,
            loaded.style
        ))
    {
        return showCorrupt();
    }

    unsigned int styleCount = 0;

    if (!readU32(file, styleCount))
        return showCorrupt();

    constexpr unsigned int MAX_STYLE_COUNT = 10000000;
    if (styleCount > MAX_STYLE_COUNT)
        return showCorrupt();

    loaded.runs.clear();

    if (version >= 4)
    {
        for (unsigned int i = 0; i < styleCount; ++i)
        {
            unsigned int start = 0;
            unsigned int length = 0;
            if (!readU32(file, start) || !readU32(file, length))
                return showCorrupt();
            if (start > loaded.text.size() || length > loaded.text.size() - start)
                return showCorrupt();

            TextRun run;
            run.start = static_cast<int>(start);
            run.length = static_cast<int>(length);
            if (!readTextStyle(file, run.style))
                return showCorrupt();
            loaded.runs.push_back(std::move(run));
        }
    }
    else
    {
        if (styleCount != loaded.text.size())
            return showCorrupt();

        loaded.characterStyles.clear();
        loaded.characterStyles.reserve(styleCount);
        for (unsigned int i = 0; i < styleCount; ++i)
        {
            TextStyle style;
            if (!readTextStyle(file, style))
                return showCorrupt();
            loaded.characterStyles.push_back(std::move(style));
        }
    }

    loaded.characterStyles.clear();
    if (!loaded.text.empty())
    {
        if (version >= 4)
        {
            loaded.characterStyles.assign(loaded.text.size(), loaded.style);
            for (const TextRun& run : loaded.runs)
            {
                const int first = std::clamp(run.start, 0, static_cast<int>(loaded.text.size()));
                const int last = std::clamp(run.start + run.length, first, static_cast<int>(loaded.text.size()));
                for (int i = first; i < last; ++i)
                    loaded.characterStyles[i] = run.style;
            }
        }
    }
    unsigned int margin = 0;

    if (!readU32(
            file,
            margin
        ))
    {
        return showCorrupt();
    }

    loaded.marginLeft =
        std::clamp(
            static_cast<int>(
                std::min(
                    margin,
                    500u
                )
            ),
            8,
            500
        );

    if (!readU32(
            file,
            margin
        ))
    {
        return showCorrupt();
    }

    loaded.marginRight =
        std::clamp(
            static_cast<int>(
                std::min(
                    margin,
                    500u
                )
            ),
            8,
            500
        );

    if (!readU32(
            file,
            margin
        ))
    {
        return showCorrupt();
    }

    loaded.marginTop =
        std::clamp(
            static_cast<int>(
                std::min(
                    margin,
                    500u
                )
            ),
            8,
            500
        );

    if (!readU32(
            file,
            margin
        ))
    {
        return showCorrupt();
    }

    loaded.marginBottom =
        std::clamp(
            static_cast<int>(
                std::min(
                    margin,
                    500u
                )
            ),
            8,
            500
        );

    unsigned int value32 = 0;

    if (!readU32(
            file,
            value32
        ))
    {
        return showCorrupt();
    }

    loaded.header =
        value32 != 0;

    if (!readU32(
            file,
            value32
        ))
    {
        return showCorrupt();
    }

    loaded.footer =
        value32 != 0;

    if (!readU32(
            file,
            value32
        ))
    {
        return showCorrupt();
    }

    if (value32 > 3)
        return showCorrupt();

    loaded.headerAlignment =
        static_cast<int>(
            value32
        );

    if (!readU32(
            file,
            value32
        ))
    {
        return showCorrupt();
    }

    if (value32 > 3)
        return showCorrupt();

    loaded.footerAlignment =
        static_cast<int>(
            value32
        );

    if (!readString(
            file,
            value
        ))
    {
        return showCorrupt();
    }

    if (!value.empty())
    {
        loaded.headerText =
            utf8ToWide(value);

        if (loaded.headerText.empty())
            return showCorrupt();
    }

    if (!readString(
            file,
            value
        ))
    {
        return showCorrupt();
    }

    if (!value.empty())
    {
        loaded.footerText =
            utf8ToWide(value);

        if (loaded.footerText.empty())
            return showCorrupt();
    }

    if (version >= 3)
    {
        if (!readTextStyle(file, loaded.headerStyle)) return showCorrupt();
        if (!readTextStyle(file, loaded.footerStyle)) return showCorrupt();
    }
    else
    {
        loaded.headerStyle = loaded.style;
        loaded.footerStyle = loaded.style;
        loaded.headerStyle.alignment = loaded.headerAlignment;
        loaded.footerStyle.alignment = loaded.footerAlignment;
    }

    loaded.headerCharacterStyles.clear();
    loaded.footerCharacterStyles.clear();
    if (version >= 5)
    {
        unsigned int headerRunCount = 0;
        unsigned int footerRunCount = 0;
        if (!readU32(file, headerRunCount) || headerRunCount > MAX_STYLE_COUNT)
            return showCorrupt();
        loaded.headerRuns.clear();
        for (unsigned int i = 0; i < headerRunCount; ++i)
        {
            unsigned int start = 0, length = 0;
            if (!readU32(file, start) || !readU32(file, length) ||
                start > loaded.headerText.size() || length > loaded.headerText.size() - start)
                return showCorrupt();
            TextRun run;
            run.start = static_cast<int>(start);
            run.length = static_cast<int>(length);
            if (!readTextStyle(file, run.style)) return showCorrupt();
            loaded.headerRuns.push_back(std::move(run));
        }

        if (!readU32(file, footerRunCount) || footerRunCount > MAX_STYLE_COUNT)
            return showCorrupt();
        loaded.footerRuns.clear();
        for (unsigned int i = 0; i < footerRunCount; ++i)
        {
            unsigned int start = 0, length = 0;
            if (!readU32(file, start) || !readU32(file, length) ||
                start > loaded.footerText.size() || length > loaded.footerText.size() - start)
                return showCorrupt();
            TextRun run;
            run.start = static_cast<int>(start);
            run.length = static_cast<int>(length);
            if (!readTextStyle(file, run.style)) return showCorrupt();
            loaded.footerRuns.push_back(std::move(run));
        }

        loaded.headerCharacterStyles.assign(loaded.headerText.size(), loaded.headerStyle);
        for (const TextRun& run : loaded.headerRuns)
            for (int i = std::max(0, run.start); i < std::min(static_cast<int>(loaded.headerText.size()), run.start + run.length); ++i)
                loaded.headerCharacterStyles[i] = run.style;

        loaded.footerCharacterStyles.assign(loaded.footerText.size(), loaded.footerStyle);
        for (const TextRun& run : loaded.footerRuns)
            for (int i = std::max(0, run.start); i < std::min(static_cast<int>(loaded.footerText.size()), run.start + run.length); ++i)
                loaded.footerCharacterStyles[i] = run.style;
    }
    else
    {
        loaded.headerCharacterStyles.assign(loaded.headerText.size(), loaded.headerStyle);
        loaded.footerCharacterStyles.assign(loaded.footerText.size(), loaded.footerStyle);
        loaded.headerRuns.clear();
        loaded.footerRuns.clear();
    }

    if (version >= 6)
    {
        unsigned int paragraphCount = 0;
        if (!readU32(file, paragraphCount) || paragraphCount > MAX_STYLE_COUNT)
            return showCorrupt();
        loaded.paragraphs.clear();
        for (unsigned int i = 0; i < paragraphCount; ++i)
        {
            unsigned int listType = 0;
            if (!readU32(file, listType) || listType > 2)
                return showCorrupt();
            Paragraph paragraph;
            paragraph.listType = static_cast<int>(listType);
            // Spacing percent exists only in version 9+ paragraph records.
            // Version 8 records hold listType only, so those files keep
            // the default single spacing instead of misreading.
            if (version >= 9)
            {
                unsigned int spacingPercent = 100;
                if (!readU32(file, spacingPercent))
                    return showCorrupt();
                spacingPercent = std::clamp(spacingPercent, 100u, 200u);
                paragraph.lineSpacing = static_cast<float>(spacingPercent) / 100.0f;
            }
            loaded.paragraphs.push_back(paragraph);
        }
    }

    if (version >= 7)
    {
        unsigned int imageCount = 0;
        if (!readU32(file, imageCount) || imageCount > 50)
            return showCorrupt();
        loaded.images.clear();
        for (unsigned int i = 0; i < imageCount; ++i)
        {
            unsigned int position = 0, width = 0, height = 0, dataSize = 0, wrap = 0;
            if (!readU32(file, position) || !readU32(file, width) ||
                !readU32(file, height))
                return showCorrupt();
            if (version >= 8 && !readU32(file, wrap))
                return showCorrupt();
            if (!readU32(file, dataSize))
                return showCorrupt();
            if (position > loaded.text.size() || width < 1 || width > 2000 ||
                height < 1 || height > 2000 || dataSize > 20u * 1024u * 1024u)
                return showCorrupt();
            EmbeddedImage image;
            image.id = static_cast<int>(i) + 1;
            image.position = static_cast<int>(position);
            image.width = static_cast<int>(width);
            image.height = static_cast<int>(height);
            image.wrap = std::clamp(static_cast<int>(wrap), 0, 2);
            image.data.assign(dataSize, 0);
            if (dataSize > 0 && !file.read(reinterpret_cast<char*>(image.data.data()),
                                           static_cast<std::streamsize>(dataSize)))
                return showCorrupt();
            // A picture whose bytes do not decode is dropped, not a reason
            // to lose the whole document.
            if (m_gdiplusToken != 0 && !image.data.empty())
            {
                HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, image.data.size());
                if (memory)
                {
                    void* locked = GlobalLock(memory);
                    if (locked)
                    {
                        memcpy(locked, image.data.data(), image.data.size());
                        GlobalUnlock(memory);
                        IStream* stream = nullptr;
                        if (CreateStreamOnHGlobal(memory, TRUE, &stream) == S_OK)
                        {
                            Gdiplus::Bitmap* bitmap = Gdiplus::Bitmap::FromStream(stream);
                            const bool ok = bitmap && bitmap->GetLastStatus() == Gdiplus::Ok &&
                                            bitmap->GetWidth() > 0 && bitmap->GetHeight() > 0;
                            delete bitmap;
                            stream->Release();
                            if (!ok)
                                continue;
                        }
                        else
                        {
                            GlobalFree(memory);
                            continue;
                        }
                    }
                    else
                    {
                        GlobalFree(memory);
                        continue;
                    }
                }
            }
            loaded.images.push_back(std::move(image));
        }
    }

    if (version >= 8)
    {
        unsigned int strokeCount = 0;
        if (!readU32(file, strokeCount) || strokeCount > 1000)
            return showCorrupt();
        loaded.strokes.clear();
        for (unsigned int i = 0; i < strokeCount; ++i)
        {
            unsigned int id = 0, page = 0, r = 0, g = 0, b = 0, width = 0, pointCount = 0;
            if (!readU32(file, id) || !readU32(file, page) || !readU32(file, r) ||
                !readU32(file, g) || !readU32(file, b) || !readU32(file, width) ||
                !readU32(file, pointCount) || pointCount > 10000)
                return showCorrupt();
            InkStroke stroke;
            stroke.id = static_cast<int>(id);
            stroke.page = static_cast<int>(page);
            stroke.color = OW::Color{static_cast<BYTE>(std::min(r, 255u)),
                                     static_cast<BYTE>(std::min(g, 255u)),
                                     static_cast<BYTE>(std::min(b, 255u))};
            stroke.width = std::clamp(static_cast<int>(width), 1, 50);
            for (unsigned int k = 0; k < pointCount; ++k)
            {
                unsigned int px = 0, py = 0;
                if (!readU32(file, px) || !readU32(file, py))
                    return showCorrupt();
                stroke.points.push_back(POINT{static_cast<LONG>(std::min(px, 5000u)),
                                              static_cast<LONG>(std::min(py, 5000u))});
            }
            loaded.strokes.push_back(std::move(stroke));
        }
    }

    if (file.bad())
        return showCorrupt();

    clearImageBitmaps();
    m_nextImageId = 1;
    for (const EmbeddedImage& image : loaded.images)
        m_nextImageId = std::max(m_nextImageId, image.id + 1);
    m_nextStrokeId = 1;
    for (const InkStroke& stroke : loaded.strokes)
        m_nextStrokeId = std::max(m_nextStrokeId, stroke.id + 1);

    loaded.filename =
        filename;

    loaded.modified =
        false;

    m_document =
        std::move(loaded);

    if (m_document.runs.empty() && !m_document.text.empty())
        rebuildRunsFromStyleCache();
    else
    {
        normalizeStyleRuns();
        rebuildStyleCache();
        rebuildRunsFromStyleCache();
    }
    if (m_document.headerCharacterStyles.size() != m_document.headerText.size())
        m_document.headerCharacterStyles.assign(m_document.headerText.size(), m_document.headerStyle);
    if (m_document.footerCharacterStyles.size() != m_document.footerText.size())
        m_document.footerCharacterStyles.assign(m_document.footerText.size(), m_document.footerStyle);
    rebuildHeaderFooterStyleRuns();
    const std::vector<Paragraph> loadedParagraphs = m_document.paragraphs;
    rebuildParagraphs();
    if (version >= 6)
        for (size_t i = 0; i < std::min(loadedParagraphs.size(), m_document.paragraphs.size()); ++i)
        {
            m_document.paragraphs[i].listType = std::clamp(loadedParagraphs[i].listType, 0, 2);
            m_document.paragraphs[i].lineSpacing = std::clamp(loadedParagraphs[i].lineSpacing, 1.0f, 2.0f);
        }
    clearHistory();

    m_cursor = 0;

    m_selectionStart = 0;
    m_selectionEnd = 0;

    m_editTarget =
        EDIT_BODY;

    m_scrollY = 0;
    m_scrollTargetY = 0;
    m_scrollAnimFrom = 0;

    m_fileMenu = false;
    m_previewMode = false;
    m_selecting = false;

    resetCursorBlink();
    markSpellDirty();

    setTitle();
    m_graphics.invalidate();

    return true;
}

bool Writer::saveDocument()
{
    if (m_document.filename.empty())
        return saveDocumentAs();

    if (!saveOWDOC(
            m_document.filename
        ))
    {
        MessageBoxW(
            window(),
            L"OfficeWare Writer could not save the document.",
            L"Save Error",
            MB_OK | MB_ICONERROR
        );

        return false;
    }

    m_document.modified = false;
    m_savedHistoryState = m_currentHistoryState;

    setTitle();

    return true;
}

bool Writer::saveDocumentAs()
{
    wchar_t filename[MAX_PATH]{};

    OPENFILENAMEW dialog{};

    dialog.lStructSize =
        sizeof(dialog);

    dialog.hwndOwner =
        window();

    dialog.lpstrFilter =
        L"OfficeWare Writer Document (*.owdoc)\0*.owdoc\0All Files (*.*)\0*.*\0";

    dialog.lpstrFile =
        filename;

    dialog.nMaxFile =
        MAX_PATH;

    dialog.lpstrDefExt =
        L"owdoc";

    dialog.Flags =
        OFN_OVERWRITEPROMPT |
        OFN_PATHMUSTEXIST;

    if (!GetSaveFileNameW(
            &dialog
        ))
    {
        return false;
    }

    std::wstring path =
        filename;

    std::wstring extension =
        getFileExtension(path);

    if (extension.empty())
    {
        path += L".owdoc";
    }
    else
    {
        std::wstring lowerExtension =
            extension;

        std::transform(
            lowerExtension.begin(),
            lowerExtension.end(),
            lowerExtension.begin(),
            [](wchar_t c)
            {
                return static_cast<wchar_t>(
                    std::towlower(c)
                );
            }
        );

        if (lowerExtension != L".owdoc")
        {
            path += L".owdoc";
        }
    }

    if (!saveOWDOC(path))
    {
        MessageBoxW(
            window(),
            L"Could not save the document.",
            L"Save Error",
            MB_OK | MB_ICONERROR
        );

        return false;
    }

    m_document.filename =
        path;

    m_document.modified =
        false;
    m_savedHistoryState = m_currentHistoryState;

    setTitle();

    return true;
}

bool Writer::openDocument(
    const std::wstring& filename
)
{
    return loadOWDOC(
        filename
    );
}

// ---- .docx export (file-local helpers) ----

// UTF-16 (std::wstring) to UTF-8, for the XML parts of a .docx.
std::string docxUtf8(
    const std::wstring& input
)
{
    std::string out;
    for (size_t i = 0; i < input.size(); ++i)
    {
        unsigned int cp = static_cast<unsigned int>(input[i]);
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < input.size() &&
            input[i + 1] >= 0xDC00 && input[i + 1] <= 0xDFFF)
        {
            cp = 0x10000u + ((cp - 0xD800u) << 10) +
                (static_cast<unsigned int>(input[i + 1]) - 0xDC00u);
            ++i;
        }
        else if (cp >= 0xD800 && cp <= 0xDFFF)
        {
            cp = 0xFFFDu;
        }
        if (cp < 0x80u)
        {
            out += static_cast<char>(cp);
        }
        else if (cp < 0x800u)
        {
            out += static_cast<char>(0xC0u | (cp >> 6));
            out += static_cast<char>(0x80u | (cp & 0x3Fu));
        }
        else if (cp < 0x10000u)
        {
            out += static_cast<char>(0xE0u | (cp >> 12));
            out += static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            out += static_cast<char>(0x80u | (cp & 0x3Fu));
        }
        else
        {
            out += static_cast<char>(0xF0u | (cp >> 18));
            out += static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
            out += static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            out += static_cast<char>(0x80u | (cp & 0x3Fu));
        }
    }
    return out;
}

// Text for inside an XML element: escape &, <, > and convert to UTF-8.
std::string docxEscapeText(
    const std::wstring& input
)
{
    std::wstring escaped;
    for (wchar_t c : input)
    {
        if (c == L'&')
            escaped += L"&amp;";
        else if (c == L'<')
            escaped += L"&lt;";
        else if (c == L'>')
            escaped += L"&gt;";
        else
            escaped += c;
    }
    return docxUtf8(escaped);
}

// Text for inside an XML attribute value: also escape the quote.
std::string docxEscapeAttr(
    const std::wstring& input
)
{
    std::wstring escaped;
    for (wchar_t c : input)
    {
        if (c == L'&')
            escaped += L"&amp;";
        else if (c == L'<')
            escaped += L"&lt;";
        else if (c == L'>')
            escaped += L"&gt;";
        else if (c == L'"')
            escaped += L"&quot;";
        else
            escaped += c;
    }
    return docxUtf8(escaped);
}

unsigned int docxCrc32(
    const unsigned char* data,
    size_t size
)
{
    static unsigned int table[256];
    static bool ready = false;
    if (!ready)
    {
        for (unsigned int i = 0; i < 256; ++i)
        {
            unsigned int c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        ready = true;
    }
    unsigned int crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i)
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

// A .docx is a zip. Word is happy with entries stored uncompressed,
// which keeps this dependency-free: no zip library, just the format.
bool docxWriteStoredZip(
    const std::wstring& path,
    const std::vector<std::pair<std::string, std::string>>& entries
)
{
    std::ofstream out(
        std::filesystem::path(path),
        std::ios::binary | std::ios::trunc
    );
    if (!out)
        return false;

    struct Central
    {
        std::string name;
        unsigned int crc = 0;
        unsigned int size = 0;
        unsigned int offset = 0;
    };
    std::vector<Central> central;

    auto put16 = [&out](unsigned int v)
    {
        out.put(static_cast<char>(v & 0xFFu));
        out.put(static_cast<char>((v >> 8) & 0xFFu));
    };
    auto put32 = [&out](unsigned int v)
    {
        out.put(static_cast<char>(v & 0xFFu));
        out.put(static_cast<char>((v >> 8) & 0xFFu));
        out.put(static_cast<char>((v >> 16) & 0xFFu));
        out.put(static_cast<char>((v >> 24) & 0xFFu));
    };

    for (const auto& entry : entries)
    {
        const unsigned int offset =
            static_cast<unsigned int>(
                static_cast<std::streamoff>(out.tellp()));
        const unsigned int crc = docxCrc32(
            reinterpret_cast<const unsigned char*>(entry.second.data()),
            entry.second.size());
        const unsigned int size =
            static_cast<unsigned int>(entry.second.size());
        put32(0x04034b50u);
        put16(20);
        put16(0);
        put16(0);
        put16(0);
        put16(0x0021);
        put32(crc);
        put32(size);
        put32(size);
        put16(static_cast<unsigned int>(entry.first.size()));
        put16(0);
        out.write(entry.first.data(), static_cast<std::streamsize>(entry.first.size()));
        out.write(entry.second.data(), static_cast<std::streamsize>(entry.second.size()));
        if (!out)
            return false;
        central.push_back({entry.first, crc, size, offset});
    }

    const unsigned int cdOffset =
        static_cast<unsigned int>(
            static_cast<std::streamoff>(out.tellp()));
    for (const auto& item : central)
    {
        put32(0x02014b50u);
        put16(20);
        put16(20);
        put16(0);
        put16(0);
        put16(0);
        put16(0x0021);
        put32(item.crc);
        put32(item.size);
        put32(item.size);
        put16(static_cast<unsigned int>(item.name.size()));
        put16(0);
        put16(0);
        put16(0);
        put16(0);
        put32(0);
        put32(item.offset);
        out.write(item.name.data(), static_cast<std::streamsize>(item.name.size()));
    }
    const unsigned int cdSize =
        static_cast<unsigned int>(
            static_cast<std::streamoff>(out.tellp())) - cdOffset;
    put32(0x06054b50u);
    put16(0);
    put16(0);
    put16(static_cast<unsigned int>(central.size()));
    put16(static_cast<unsigned int>(central.size()));
    put32(cdSize);
    put32(cdOffset);
    put16(0);
    out.flush();
    return static_cast<bool>(out);
}

// What picture format are these bytes? Sniffed from the magic number,
// because .owdoc stores the original file bytes without a format tag.
std::string docxImageFormat(
    const std::vector<unsigned char>& data
)
{
    if (data.size() >= 8 && data[0] == 0x89 && data[1] == 'P' &&
        data[2] == 'N' && data[3] == 'G')
        return "png";
    if (data.size() >= 3 && data[0] == 0xFF && data[1] == 0xD8 &&
        data[2] == 0xFF)
        return "jpg";
    if (data.size() >= 6 && data[0] == 'G' && data[1] == 'I' &&
        data[2] == 'F' && data[3] == '8')
        return "gif";
    if (data.size() >= 2 && data[0] == 'B' && data[1] == 'M')
        return "bmp";
    return "";
}

std::string docxImageContentType(
    const std::string& format
)
{
    if (format == "png")
        return "image/png";
    if (format == "jpg")
        return "image/jpeg";
    if (format == "gif")
        return "image/gif";
    if (format == "bmp")
        return "image/bmp";
    return "";
}

bool Writer::exportToDocx()
{
    wchar_t filename[MAX_PATH]{};

    // Suggest the current document's name with a .docx ending.
    std::wstring suggested = L"Untitled.docx";
    if (!m_document.filename.empty())
    {
        suggested = m_document.filename;
        const size_t dot = suggested.find_last_of(L'.');
        const size_t slash = suggested.find_last_of(L"\\/");
        if (dot != std::wstring::npos &&
            (slash == std::wstring::npos || dot > slash))
        {
            suggested = suggested.substr(0, dot);
        }
        suggested += L".docx";
    }
    wcsncpy(filename, suggested.c_str(), MAX_PATH - 1);
    filename[MAX_PATH - 1] = L'\0';

    OPENFILENAMEW dialog{};

    dialog.lStructSize =
        sizeof(dialog);

    dialog.hwndOwner =
        window();

    dialog.lpstrFilter =
        L"Word Document (*.docx)\0*.docx\0All Files (*.*)\0*.*\0";

    dialog.lpstrFile =
        filename;

    dialog.nMaxFile =
        MAX_PATH;

    dialog.lpstrDefExt =
        L"docx";

    dialog.Flags =
        OFN_OVERWRITEPROMPT |
        OFN_PATHMUSTEXIST;

    if (!GetSaveFileNameW(
            &dialog
        ))
    {
        return false;
    }

    std::wstring path =
        filename;

    std::wstring extension =
        getFileExtension(path);

    if (extension.empty())
    {
        path += L".docx";
    }
    else
    {
        std::wstring lowerExtension =
            extension;

        std::transform(
            lowerExtension.begin(),
            lowerExtension.end(),
            lowerExtension.begin(),
            [](wchar_t c)
            {
                return static_cast<wchar_t>(
                    std::towlower(c)
                );
            }
        );

        if (lowerExtension != L".docx")
        {
            path += L".docx";
        }
    }

    if (!writeDocxFile(path))
    {
        MessageBoxW(
            window(),
            L"OfficeWare Writer could not export the document.",
            L"Export Error",
            MB_OK | MB_ICONERROR
        );

        return false;
    }

    std::wstring done =
        L"Exported to " + path + L".";

    MessageBoxW(
        window(),
        done.c_str(),
        L"Export to Word",
        MB_OK | MB_ICONINFORMATION
    );

    return true;
}

bool Writer::writeDocxFile(
    const std::wstring& path
)
{
    // Relationship ids, handed out in order: header, footer, then
    // pictures in the order they appear in the text.
    int nextRid = 1;
    int headerRid = 0;
    int footerRid = 0;
    const bool hasHeader =
        m_document.header && !m_document.headerText.empty();
    const bool hasFooter =
        m_document.footer && !m_document.footerText.empty();
    if (hasHeader)
        headerRid = nextRid++;
    if (hasFooter)
        footerRid = nextRid++;

    // Pictures actually used in the text, in text order. A picture
    // whose placeholder was deleted is not exported.
    struct PictureExport
    {
        int position = 0;
        int rid = 0;
        std::string format;
        std::string mediaName;
        int width = 0;
        int height = 0;
        const EmbeddedImage* image = nullptr;
    };
    std::vector<PictureExport> pictures;
    {
        int mediaNumber = 1;
        for (int i = 0; i < static_cast<int>(m_document.text.size()); ++i)
        {
            if (m_document.text[i] != L'\xFFFC')
                continue;
            const EmbeddedImage* image = imageAtPosition(i);
            if (!image)
                continue;
            const std::string format = docxImageFormat(image->data);
            if (format.empty())
                continue;
            PictureExport item;
            item.position = i;
            item.rid = nextRid++;
            item.format = format;
            item.mediaName =
                "image" + std::to_string(mediaNumber++) + "." + format;
            item.width = image->width;
            item.height = image->height;
            item.image = image;
            pictures.push_back(item);
        }
    }

    auto sameStyle = [](const TextStyle& a, const TextStyle& b) -> bool
    {
        return a.font == b.font && a.size == b.size &&
            a.bold == b.bold && a.italic == b.italic &&
            a.underline == b.underline &&
            a.color.r == b.color.r && a.color.g == b.color.g &&
            a.color.b == b.color.b;
    };

    auto runProperties = [](const TextStyle& style) -> std::string
    {
        std::string xml = "<w:rPr>";
        xml += "<w:rFonts w:ascii=\"" + docxEscapeAttr(style.font) +
            "\" w:hAnsi=\"" + docxEscapeAttr(style.font) + "\"/>";
        const int halfPoints = std::max(1, style.size * 2);
        xml += "<w:sz w:val=\"" + std::to_string(halfPoints) + "\"/>";
        xml += "<w:szCs w:val=\"" + std::to_string(halfPoints) + "\"/>";
        if (style.bold)
            xml += "<w:b/>";
        if (style.italic)
            xml += "<w:i/>";
        if (style.underline)
            xml += "<w:u w:val=\"single\"/>";
        const int r = static_cast<int>(style.color.r);
        const int g = static_cast<int>(style.color.g);
        const int b = static_cast<int>(style.color.b);
        if (r != 0 || g != 0 || b != 0)
        {
            const char digits[] = "0123456789ABCDEF";
            std::string hex;
            hex += digits[(r >> 4) & 0xF];
            hex += digits[r & 0xF];
            hex += digits[(g >> 4) & 0xF];
            hex += digits[g & 0xF];
            hex += digits[(b >> 4) & 0xF];
            hex += digits[b & 0xF];
            xml += "<w:color w:val=\"" + hex + "\"/>";
        }
        xml += "</w:rPr>";
        return xml;
    };

    auto textRun = [&](const TextStyle& style, const std::wstring& text) -> std::string
    {
        // Control characters are not valid in XML text (except tab);
        // drop them rather than writing a file Word refuses to open.
        std::wstring clean;
        for (wchar_t c : text)
        {
            if (c == L'\t' || c >= 0x20)
                clean += c;
        }
        if (clean.empty())
            return "";
        return "<w:r>" + runProperties(style) + "<w:t xml:space=\"preserve\">" +
            docxEscapeText(clean) + "</w:t></w:r>";
    };

    auto pictureRun = [&](const PictureExport& item) -> std::string
    {
        // Word measures pictures in EMUs: 1 screen pixel is 9525.
        const long long cx =
            static_cast<long long>(std::max(1, item.width)) * 9525LL;
        const long long cy =
            static_cast<long long>(std::max(1, item.height)) * 9525LL;
        const std::string id = std::to_string(item.rid);
        std::string xml = "<w:r><w:drawing><wp:inline distT=\"0\" distB=\"0\" distL=\"0\" distR=\"0\">";
        xml += "<wp:extent cx=\"" + std::to_string(cx) + "\" cy=\"" + std::to_string(cy) + "\"/>";
        xml += "<wp:effectExtent l=\"0\" t=\"0\" r=\"0\" b=\"0\"/>";
        xml += "<wp:docPr id=\"" + id + "\" name=\"Picture " + id + "\"/>";
        xml += "<wp:cNvGraphicFramePr/>";
        xml += "<a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/picture\">";
        xml += "<pic:pic><pic:nvPicPr><pic:cNvPr id=\"" + id + "\" name=\"" + item.mediaName + "\"/><pic:cNvPicPr/></pic:nvPicPr>";
        xml += "<pic:blipFill><a:blip r:embed=\"rId" + std::to_string(item.rid) + "\"/><a:stretch><a:fillRect/></a:stretch></pic:blipFill>";
        xml += "<pic:spPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"" + std::to_string(cx) + "\" cy=\"" + std::to_string(cy) + "\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></pic:spPr>";
        xml += "</pic:pic></a:graphicData></a:graphic>";
        xml += "</wp:inline></w:drawing></w:r>";
        return xml;
    };

    // One body paragraph, with its list marker, runs, tabs, page
    // breaks and pictures.
    int numberedCounter = 0;
    auto bodyParagraph = [&](const Paragraph& para) -> std::string
    {
        const int textLength = static_cast<int>(m_document.text.size());
        const int start = std::clamp(para.start, 0, textLength);
        const int end = std::clamp(para.start + para.length, start, textLength);

        std::string xml = "<w:p><w:pPr>";
        const int alignment = std::clamp(para.alignment, 0, 3);
        if (alignment == 1)
            xml += "<w:jc w:val=\"center\"/>";
        else if (alignment == 2)
            xml += "<w:jc w:val=\"right\"/>";
        else if (alignment == 3)
            xml += "<w:jc w:val=\"both\"/>";
        if (para.lineSpacing > 1.01f || para.lineSpacing < 0.99f)
        {
            const int line =
                static_cast<int>(para.lineSpacing * 240.0f + 0.5f);
            xml += "<w:spacing w:line=\"" + std::to_string(std::max(1, line)) +
                "\" w:lineRule=\"auto\"/>";
        }
        if (para.listType == 1 || para.listType == 2)
            xml += "<w:ind w:left=\"720\" w:hanging=\"360\"/>";
        xml += "</w:pPr>";

        // List marker: a real Word list needs numbering.xml; for this
        // first export the marker is literal text, which looks the
        // same on the page.
        if (para.listType == 1)
        {
            numberedCounter = 0;
            const TextStyle markerStyle =
                start < end ? styleAtPosition(start) : m_document.style;
            xml += textRun(markerStyle, L"\u2022 ");
        }
        else if (para.listType == 2)
        {
            ++numberedCounter;
            const TextStyle markerStyle =
                start < end ? styleAtPosition(start) : m_document.style;
            xml += textRun(markerStyle, std::to_wstring(numberedCounter) + L". ");
        }
        else
        {
            numberedCounter = 0;
        }

        int pos = start;
        while (pos < end)
        {
            const wchar_t c = m_document.text[pos];
            if (c == L'\t')
            {
                const TextStyle style = styleAtPosition(pos);
                xml += "<w:r>" + runProperties(style) + "<w:tab/></w:r>";
                ++pos;
                continue;
            }
            if (c == L'\f')
            {
                xml += "<w:r><w:br w:type=\"page\"/></w:r>";
                ++pos;
                continue;
            }
            if (c == L'\xFFFC')
            {
                const PictureExport* found = nullptr;
                for (const auto& item : pictures)
                {
                    if (item.position == pos)
                    {
                        found = &item;
                        break;
                    }
                }
                if (found)
                    xml += pictureRun(*found);
                ++pos;
                continue;
            }
            if (c < 0x20)
            {
                ++pos;
                continue;
            }
            const TextStyle style = styleAtPosition(pos);
            int runEnd = pos + 1;
            while (runEnd < end)
            {
                const wchar_t next = m_document.text[runEnd];
                if (next == L'\t' || next == L'\f' || next == L'\xFFFC' ||
                    next < 0x20)
                    break;
                if (!sameStyle(styleAtPosition(runEnd), style))
                    break;
                ++runEnd;
            }
            xml += textRun(style, m_document.text.substr(pos, runEnd - pos));
            pos = runEnd;
        }
        xml += "</w:p>";
        return xml;
    };

    // One header/footer paragraph, from its own style runs.
    auto styledParagraph = [&](const std::wstring& text, const std::vector<TextRun>& runs, const TextStyle& fallback, int alignment) -> std::string
    {
        std::string xml = "<w:p><w:pPr>";
        const int align = std::clamp(alignment, 0, 3);
        if (align == 1)
            xml += "<w:jc w:val=\"center\"/>";
        else if (align == 2)
            xml += "<w:jc w:val=\"right\"/>";
        else if (align == 3)
            xml += "<w:jc w:val=\"both\"/>";
        xml += "</w:pPr>";
        if (runs.empty())
        {
            xml += textRun(fallback, text);
        }
        else
        {
            for (const TextRun& run : runs)
            {
                const int rs = std::clamp(run.start, 0, static_cast<int>(text.size()));
                const int re = std::clamp(run.start + run.length, rs, static_cast<int>(text.size()));
                if (re > rs)
                    xml += textRun(run.style, text.substr(rs, re - rs));
            }
        }
        xml += "</w:p>";
        return xml;
    };

    std::string documentXml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" "
        "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" "
        "xmlns:wp=\"http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing\" "
        "xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" "
        "xmlns:pic=\"http://schemas.openxmlformats.org/drawingml/2006/picture\">"
        "<w:body>";
    if (m_document.paragraphs.empty())
    {
        if (m_document.text.empty())
        {
            documentXml += "<w:p/>";
        }
        else
        {
            Paragraph whole;
            whole.start = 0;
            whole.length = static_cast<int>(m_document.text.size());
            documentXml += bodyParagraph(whole);
        }
    }
    else
    {
        for (const Paragraph& para : m_document.paragraphs)
            documentXml += bodyParagraph(para);
    }
    documentXml += "<w:sectPr>";
    if (hasHeader)
        documentXml += "<w:headerReference w:type=\"default\" r:id=\"rId" + std::to_string(headerRid) + "\"/>";
    if (hasFooter)
        documentXml += "<w:footerReference w:type=\"default\" r:id=\"rId" + std::to_string(footerRid) + "\"/>";
    documentXml += "<w:pgSz w:w=\"12240\" w:h=\"15840\"/>";
    const int leftTwips = std::clamp(m_document.marginLeft, 0, 2000) * 20;
    const int rightTwips = std::clamp(m_document.marginRight, 0, 2000) * 20;
    const int topTwips = std::clamp(m_document.marginTop, 0, 2000) * 20;
    const int bottomTwips = std::clamp(m_document.marginBottom, 0, 2000) * 20;
    documentXml += "<w:pgMar w:top=\"" + std::to_string(topTwips) +
        "\" w:right=\"" + std::to_string(rightTwips) +
        "\" w:bottom=\"" + std::to_string(bottomTwips) +
        "\" w:left=\"" + std::to_string(leftTwips) +
        "\" w:header=\"720\" w:footer=\"720\" w:gutter=\"0\"/>";
    documentXml += "</w:sectPr></w:body></w:document>";

    std::string headerXml;
    if (hasHeader)
    {
        headerXml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
            "<w:hdr xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
            + styledParagraph(m_document.headerText, m_document.headerRuns, m_document.headerStyle, m_document.headerAlignment)
            + "</w:hdr>";
    }
    std::string footerXml;
    if (hasFooter)
    {
        footerXml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
            "<w:ftr xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
            + styledParagraph(m_document.footerText, m_document.footerRuns, m_document.footerStyle, m_document.footerAlignment)
            + "</w:ftr>";
    }

    std::string documentRels;
    if (hasHeader || hasFooter || !pictures.empty())
    {
        documentRels =
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
            "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">";
        if (hasHeader)
            documentRels += "<Relationship Id=\"rId" + std::to_string(headerRid) + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/header\" Target=\"header1.xml\"/>";
        if (hasFooter)
            documentRels += "<Relationship Id=\"rId" + std::to_string(footerRid) + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/footer\" Target=\"footer1.xml\"/>";
        for (const auto& item : pictures)
            documentRels += "<Relationship Id=\"rId" + std::to_string(item.rid) + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/image\" Target=\"media/" + item.mediaName + "\"/>";
        documentRels += "</Relationships>";
    }

    std::string contentTypes =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/>";
    if (hasHeader)
        contentTypes += "<Override PartName=\"/word/header1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.header+xml\"/>";
    if (hasFooter)
        contentTypes += "<Override PartName=\"/word/footer1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.footer+xml\"/>";
    bool seenPng = false;
    bool seenJpg = false;
    bool seenGif = false;
    bool seenBmp = false;
    for (const auto& item : pictures)
    {
        if (item.format == "png")
            seenPng = true;
        else if (item.format == "jpg")
            seenJpg = true;
        else if (item.format == "gif")
            seenGif = true;
        else if (item.format == "bmp")
            seenBmp = true;
    }
    if (seenPng)
        contentTypes += "<Default Extension=\"png\" ContentType=\"image/png\"/>";
    if (seenJpg)
        contentTypes += "<Default Extension=\"jpg\" ContentType=\"image/jpeg\"/>";
    if (seenGif)
        contentTypes += "<Default Extension=\"gif\" ContentType=\"image/gif\"/>";
    if (seenBmp)
        contentTypes += "<Default Extension=\"bmp\" ContentType=\"image/bmp\"/>";
    contentTypes += "</Types>";

    const std::string packageRels =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/>"
        "</Relationships>";

    std::vector<std::pair<std::string, std::string>> entries;
    entries.push_back({"[Content_Types].xml", contentTypes});
    entries.push_back({"_rels/.rels", packageRels});
    entries.push_back({"word/document.xml", documentXml});
    if (!documentRels.empty())
        entries.push_back({"word/_rels/document.xml.rels", documentRels});
    if (hasHeader)
        entries.push_back({"word/header1.xml", headerXml});
    if (hasFooter)
        entries.push_back({"word/footer1.xml", footerXml});
    for (const auto& item : pictures)
    {
        std::string bytes(item.image->data.begin(), item.image->data.end());
        entries.push_back({"word/media/" + item.mediaName, bytes});
    }
    return docxWriteStoredZip(path, entries);
}

bool Writer::confirmClose()
{
    if (!m_document.modified)
        return true;

    const int choice = MessageBoxW(
        window(),
        L"Save changes before closing OfficeWare Writer?",
        L"OfficeWare Writer",
        MB_YESNOCANCEL | MB_ICONWARNING | MB_DEFBUTTON1
    );

    if (choice == IDCANCEL)
        return false;

    if (choice == IDYES)
        return saveDocument();

    return choice == IDNO;
}

void Writer::onCommand(
    int command
)
{
    switch (command)
    {
    case CMD_NEW:
        newDocument();
        break;

    case CMD_OPEN:
    {
        if (m_document.modified)
        {
            const int choice = MessageBoxW(
                window(),
                L"Save changes to the current document before opening another file?",
                L"OfficeWare Writer",
                MB_YESNOCANCEL | MB_ICONWARNING | MB_DEFBUTTON1
            );
            if (choice == IDCANCEL)
                break;
            if (choice == IDYES && !saveDocument())
                break;
        }

        wchar_t filename[MAX_PATH]{};

        OPENFILENAMEW dialog{};

        dialog.lStructSize =
            sizeof(dialog);

        dialog.hwndOwner =
            window();

        dialog.lpstrFilter =
            L"OfficeWare Writer Document (*.owdoc)\0*.owdoc\0All Files (*.*)\0*.*\0";

        dialog.lpstrFile =
            filename;

        dialog.nMaxFile =
            MAX_PATH;

        dialog.Flags =
            OFN_FILEMUSTEXIST |
            OFN_PATHMUSTEXIST;

        if (GetOpenFileNameW(
                &dialog
            ))
        {
            openDocument(
                filename
            );
        }

        break;
    }

    case CMD_SAVE:
        saveDocument();
        break;

    case CMD_SAVE_AS:
        saveDocumentAs();
        break;

    case CMD_EXPORT_DOCX:
        exportToDocx();
        break;

    case CMD_PRINT:
        printDocument();
        break;

    case CMD_EXIT:
        // Let WM_CLOSE share the same close-confirmation path as the title-bar X.
        PostMessageW(
            window(),
            WM_CLOSE,
            0,
            0
        );
        break;

    case CMD_UNDO:
        undo();
        break;

    case CMD_REDO:
        redo();
        break;

    case CMD_INSERT_IMAGE:
        insertImage();
        break;

    case CMD_PAGE_BREAK:
        insertPageBreak();
        break;

    case CMD_LINE_SPACING:
        {
            const int activeParagraph = paragraphIndexAt(m_cursor);
            const float current = activeParagraph >= 0 && activeParagraph < static_cast<int>(m_document.paragraphs.size())
                ? m_document.paragraphs[activeParagraph].lineSpacing : 1.0f;
            const float next = current < 1.1f ? 1.15f : current < 1.3f ? 1.5f : current < 1.75f ? 2.0f : 1.0f;
            setLineSpacing(next);
        }
        break;

    case CMD_WRAP_TEXT:
        cycleWrapText();
        break;

    case CMD_INK_PEN_BLACK:
        // Clicking the active pen again turns ink off, so there is a
        // way back to typing/selecting. Before this, once a pen was
        // picked there was no UI path back to m_inkTool == 0.
        if (m_inkTool == 1 && m_inkColor.r == 0 && m_inkColor.g == 0 && m_inkColor.b == 0)
            m_inkTool = 0;
        else
        {
            m_inkTool = 1;
            m_inkColor = OW::Color{0, 0, 0};
        }
        m_graphics.invalidate();
        break;

    case CMD_INK_PEN_BLUE:
        if (m_inkTool == 1 && m_inkColor.r == 15 && m_inkColor.g == 108 && m_inkColor.b == 189)
            m_inkTool = 0;
        else
        {
            m_inkTool = 1;
            m_inkColor = OW::Color{15, 108, 189};
        }
        m_graphics.invalidate();
        break;

    case CMD_INK_PEN_RED:
        if (m_inkTool == 1 && m_inkColor.r == 220 && m_inkColor.g == 38 && m_inkColor.b == 38)
            m_inkTool = 0;
        else
        {
            m_inkTool = 1;
            m_inkColor = OW::Color{220, 38, 38};
        }
        m_graphics.invalidate();
        break;

    case CMD_INK_HIGHLIGHTER:
        if (m_inkTool == 2)
            m_inkTool = 0;
        else
        {
            m_inkTool = 2;
            m_inkColor = OW::Color{255, 235, 59};
        }
        m_graphics.invalidate();
        break;

    case CMD_INK_ERASER:
        if (m_inkTool == 3)
            m_inkTool = 0;
        else
            m_inkTool = 3;
        m_graphics.invalidate();
        break;

    case CMD_INK_CLEAR:
        clearInkStrokes();
        break;

    case CMD_BULLET_LIST:
        toggleList(1);
        break;

    case CMD_NUMBERED_LIST:
        toggleList(2);
        break;

    case CMD_BOLD:
        applyStyleToSelection(&Writer::toggleBold);
        if (m_editTarget == EDIT_BODY) reflowBodyText();
        m_document.modified = true;
        break;

    case CMD_ITALIC:
        applyStyleToSelection(&Writer::toggleItalic);
        if (m_editTarget == EDIT_BODY) reflowBodyText();
        m_document.modified = true;
        break;

    case CMD_UNDERLINE:
        applyStyleToSelection(&Writer::toggleUnderline);
        if (m_editTarget == EDIT_BODY) reflowBodyText();
        m_document.modified = true;
        break;

    case CMD_ALIGN_LEFT:
        alignSelection(0);
        break;

    case CMD_ALIGN_CENTER:
        alignSelection(1);
        break;

    case CMD_ALIGN_RIGHT:
        alignSelection(2);
        break;

    case CMD_ALIGN_JUSTIFY:
        alignSelection(3);
        break;

    case CMD_FONT:
        chooseFontAndSize();
        break;

    case CMD_FONT_SIZE:
        chooseFontAndSize();
        break;

    case CMD_FONT_COLOR:
        chooseColor();
        break;

    case CMD_MARGIN:
        editMargins();
        break;

    case CMD_PRINT_PREVIEW:
        printPreview();
        break;

    case CMD_HEADER:
    {
        EditOperation operation;
        operation.type = EditOperation::SetHeader;
        operation.target = EDIT_HEADER;
        operation.oldEnabled = m_document.header;
        operation.oldCursor = m_cursor;
        operation.oldSelectionStart = m_selectionStart;
        operation.oldSelectionEnd = m_selectionEnd;
        operation.oldEditTarget = m_editTarget;
        m_document.header = !m_document.header;
        operation.newEnabled = m_document.header;

        if (!m_document.header &&
            m_editTarget == EDIT_HEADER)
        {
            m_editTarget =
                EDIT_BODY;

            m_cursor =
                std::clamp(
                    m_cursor,
                    0,
                    static_cast<int>(
                        m_document.text.size()
                    )
                );

            m_selectionStart =
                m_cursor;

            m_selectionEnd =
                m_cursor;
        }

        operation.newCursor = m_cursor;
        operation.newSelectionStart = m_selectionStart;
        operation.newSelectionEnd = m_selectionEnd;
        operation.oldEditTarget = operation.newEditTarget = m_editTarget;
        pushUndo(std::move(operation), false);
        m_document.modified = true;
        break;
    }

    case CMD_FOOTER:
    {
        EditOperation operation;
        operation.type = EditOperation::SetFooter;
        operation.target = EDIT_FOOTER;
        operation.oldEnabled = m_document.footer;
        operation.oldCursor = m_cursor;
        operation.oldSelectionStart = m_selectionStart;
        operation.oldSelectionEnd = m_selectionEnd;
        operation.oldEditTarget = m_editTarget;
        m_document.footer = !m_document.footer;

        if (!m_document.footer &&
            m_editTarget == EDIT_FOOTER)
        {
            m_editTarget =
                EDIT_BODY;

            m_cursor =
                std::clamp(
                    m_cursor,
                    0,
                    static_cast<int>(
                        m_document.text.size()
                    )
                );

            m_selectionStart =
                m_cursor;

            m_selectionEnd =
                m_cursor;
        }

        operation.newCursor = m_cursor;
        operation.newSelectionStart = m_selectionStart;
        operation.newSelectionEnd = m_selectionEnd;
        operation.newEditTarget = m_editTarget;
        pushUndo(std::move(operation), false);
        m_document.modified = true;
        break;
    }

    default:
        break;
    }

    setTitle();
    m_graphics.invalidate();
}

bool Writer::printDocument()
{
    PRINTDLGW pd{};
    pd.lStructSize = sizeof(pd);
    pd.hwndOwner = window();
    pd.Flags = PD_RETURNDC;

    if (!PrintDlgW(&pd))
        return false;

    HDC dc = pd.hDC;

    if (!dc)
        return false;

    DOCINFOW docInfo{};
    docInfo.cbSize = sizeof(docInfo);
    docInfo.lpszDocName = L"OfficeWare Writer Document";

    if (StartDocW(dc, &docInfo) <= 0)
    {
        DeleteDC(dc);
        return false;
    }

    SetBkMode(
        dc,
        TRANSPARENT
    );

    const int dpiX =
        std::max(
            1,
            GetDeviceCaps(
                dc,
                LOGPIXELSX
            )
        );

    const int dpiY =
        std::max(
            1,
            GetDeviceCaps(
                dc,
                LOGPIXELSY
            )
        );

    const int printableW =
        std::max(
            1,
            GetDeviceCaps(
                dc,
                HORZRES
            )
        );

    const int printableH =
        std::max(
            1,
            GetDeviceCaps(
                dc,
                VERTRES
            )
        );

    const int left =
        MulDiv(
            m_document.marginLeft,
            dpiX,
            72
        );

    const int right =
        MulDiv(
            m_document.marginRight,
            dpiX,
            72
        );

    const int top =
        MulDiv(
            m_document.marginTop,
            dpiY,
            72
        );

    const int bottom =
        MulDiv(
            m_document.marginBottom,
            dpiY,
            72
        );

    const int textLeft =
        std::clamp(
            left,
            0,
            printableW - 1
        );

    const int textRight =
        std::max(
            textLeft + 1,
            printableW -
                std::clamp(
                    right,
                    0,
                    printableW - 1
                )
        );

    const int headerH =
        m_document.header
            ? MulDiv(headerAreaHeight(), dpiY, 96)
            : 0;

    const int footerH =
        m_document.footer
            ? MulDiv(footerAreaHeight(), dpiY, 96)
            : 0;

    const int bodyTop =
        std::max(
            top,
            headerH
        );

    const int bodyBottom =
        std::max(
            bottom,
            footerH
        );

    const int bodyH =
        std::max(
            1,
            printableH -
                bodyTop -
                bodyBottom
        );
    auto lines =
        buildLayoutLines();

    // The screen layout is wrapped for an 8.5in page at 96 dpi. A printer
    // with a narrower printable area (A4, large unprintable margins) would
    // otherwise print text past the right margin. Re-wrap any line that
    // is too wide for this printer, at spaces, before paginating.
    {
        std::map<std::tuple<std::wstring, int, bool, bool, bool>, HFONT> printFonts;
        auto printFont = [&](const TextStyle& style) -> HFONT
        {
            auto key = std::make_tuple(style.font, style.size, style.bold, style.italic, style.underline);
            auto it = printFonts.find(key);
            if (it != printFonts.end())
                return it->second;
            HFONT font = CreateFontW(
                -MulDiv(std::max(1, style.size), dpiY, 72), 0, 0, 0,
                style.bold ? FW_BOLD : FW_NORMAL, style.italic, style.underline,
                FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY, DEFAULT_PITCH, style.font.c_str());
            if (font)
                printFonts.emplace(key, font);
            return font;
        };
        auto charWidth = [&](const TextStyle& style, wchar_t ch) -> int
        {
            HFONT font = printFont(style);
            if (!font)
                return 0;
            HGDIOBJ oldFont = SelectObject(dc, font);
            SIZE size{};
            GetTextExtentPoint32W(dc, &ch, 1, &size);
            SelectObject(dc, oldFont);
            return static_cast<int>(size.cx);
        };
        const int printWidth = std::max(1, textRight - textLeft);
        std::vector<LayoutLine> rewrapped;
        for (const LayoutLine& line : lines)
        {
            int lineWidthPx = 0;
            for (int c = 0; c < line.length; ++c)
                lineWidthPx += charWidth(styleAt(line.start + c), m_document.text[line.start + c]);
            if (lineWidthPx <= printWidth || line.length <= 1)
            {
                rewrapped.push_back(line);
                continue;
            }
            int start = line.start;
            int remaining = line.length;
            while (remaining > 0)
            {
                int take = 0;
                int widthPx = 0;
                int lastBreak = -1;
                for (int i = 0; i < remaining; ++i)
                {
                    const int cw = charWidth(styleAt(start + i), m_document.text[start + i]);
                    if (widthPx > 0 && widthPx + cw > printWidth)
                        break;
                    widthPx += cw;
                    take = i + 1;
                    if (iswspace(m_document.text[start + i]))
                        lastBreak = i;
                }
                if (take >= remaining)
                {
                    rewrapped.push_back({start, remaining, line.paragraphEnd});
                    break;
                }
                if (lastBreak >= 0)
                {
                    rewrapped.push_back({start, lastBreak + 1, false});
                    start += lastBreak + 1;
                    remaining -= lastBreak + 1;
                }
                else
                {
                    rewrapped.push_back({start, std::max(1, take), false});
                    start += std::max(1, take);
                    remaining -= std::max(1, take);
                }
            }
        }
        lines = std::move(rewrapped);
        for (auto& entry : printFonts)
            if (entry.second)
                DeleteObject(entry.second);
    }

    std::vector<int> printerLineHeights;

    printerLineHeights.reserve(
        lines.size()
    );

    for (const LayoutLine& line : lines)
    {
        int lineHeight = 0;

        if (line.length == 0)
        {
            HFONT font =
                CreateFontW(
                    -MulDiv(
                        std::max(
                            1,
                            m_document.style.size
                        ),
                        dpiY,
                        72
                    ),
                    0,
                    0,
                    0,
                    m_document.style.bold
                        ? FW_BOLD
                        : FW_NORMAL,
                    m_document.style.italic,
                    m_document.style.underline,
                    FALSE,
                    DEFAULT_CHARSET,
                    OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS,
                    CLEARTYPE_QUALITY,
                    DEFAULT_PITCH,
                    m_document.style.font.c_str()
                );

            if (font)
            {
                HGDIOBJ old =
                    SelectObject(
                        dc,
                        font
                    );

                TEXTMETRICW tm{};

                if (GetTextMetricsW(
                        dc,
                        &tm
                    ))
                {
                    lineHeight =
                        std::max(
                            lineHeight,
                            static_cast<int>(
                                tm.tmHeight
                            )
                        );
                }

                SelectObject(
                    dc,
                    old
                );

                DeleteObject(font);
            }
        }
        else
        {
            for (int c = 0;
                 c < line.length;
                 ++c)
            {
                if (m_document.text[line.start + c] == L'\xFFFC')
                {
                    const EmbeddedImage* image = imageAtPosition(line.start + c);
                    if (image && image->wrap == 1)
                        continue; // Floating picture: its anchor line is 0 high.
                }
                const TextStyle& style =
                    styleAt(
                        line.start + c
                    );

                HFONT font =
                    CreateFontW(
                        -MulDiv(
                            std::max(
                                1,
                                style.size
                            ),
                            dpiY,
                            72
                        ),
                        0,
                        0,
                        0,
                        style.bold
                            ? FW_BOLD
                            : FW_NORMAL,
                        style.italic,
                        style.underline,
                        FALSE,
                        DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY,
                        DEFAULT_PITCH,
                        style.font.c_str()
                    );

                if (!font)
                    continue;

                HGDIOBJ old =
                    SelectObject(
                        dc,
                        font
                    );

                TEXTMETRICW tm{};

                if (GetTextMetricsW(
                        dc,
                        &tm
                    ))
                {
                    lineHeight =
                        std::max(
                            lineHeight,
                            static_cast<int>(
                                tm.tmHeight
                            )
                        );
                }

                SelectObject(
                    dc,
                    old
                );

                DeleteObject(font);
            }
        }

        for (int c = 0; c < line.length; ++c)
        {
            if (m_document.text[line.start + c] == L'\xFFFC')
            {
                const EmbeddedImage* image = imageAtPosition(line.start + c);
                if (image && image->wrap != 1)
                    lineHeight = std::max(lineHeight, MulDiv(image->height, dpiY, 96) + 2);
            }
        }

        lineHeight =
            std::max(
                lineHeight + 2,
                MulDiv(
                    std::max(
                        1,
                        m_document.style.size
                    ),
                    dpiY,
                    72
                ) + 2
            );

        printerLineHeights.push_back(
            lineHeight
        );
    }

    std::vector<int> pages(
        lines.size(),
        0
    );

    int currentPage = 0;
    int usedHeight = 0;

    for (size_t i = 0;
         i < lines.size();
         ++i)
    {
        const int lineHeight =
            printerLineHeights[i];

        if (usedHeight > 0 &&
            usedHeight + lineHeight > bodyH)
        {
            ++currentPage;
            usedHeight = 0;
        }

        pages[i] = currentPage;

        usedHeight += lineHeight;
    }

    const int pageCount =
        std::max(
            1,
            lines.empty()
                ? 1
                : pages.back() + 1
        );

    for (int page = 0;
         page < pageCount;
         ++page)
    {
        if (StartPage(dc) <= 0)
        {
            AbortDoc(dc);
            DeleteDC(dc);
            return false;
        }

        if (m_document.header)
        {
            const std::wstring text = m_document.headerText.empty() ? L"Header" : m_document.headerText;
            int y = std::max(0, bodyTop - headerH);
            int lineStart = 0;
            for (int i = 0; i <= static_cast<int>(text.size()); ++i)
            {
                if (i != static_cast<int>(text.size()) && text[i] != L'\n')
                    continue;
                const int lineEnd = i;
                int lineHeight = MulDiv(18, dpiY, 72);
                int widthPx = 0;
                int align = m_document.headerAlignment;
                for (int p = lineStart; p < lineEnd; ++p)
                {
                    const TextStyle style = styleAtHeaderPosition(p);
                    HFONT font = CreateFontW(
                        -MulDiv(std::max(1, style.size), dpiY, 72), 0, 0, 0,
                        style.bold ? FW_BOLD : FW_NORMAL, style.italic, style.underline,
                        FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY, DEFAULT_PITCH, style.font.c_str());
                    if (!font) continue;
                    HGDIOBJ old = SelectObject(dc, font);
                    SIZE ts{};
                    GetTextExtentPoint32W(dc, text.substr(p, 1).c_str(), 1, &ts);
                    widthPx += ts.cx;
                    TEXTMETRICW tm{};
                    if (GetTextMetricsW(dc, &tm)) lineHeight = std::max(lineHeight, static_cast<int>(tm.tmHeight) + 2);
                    SelectObject(dc, old);
                    DeleteObject(font);
                    if (p == lineStart) align = style.alignment;
                }
                int x = textLeft;
                if (align == 1) x += std::max(0, (textRight - textLeft) - widthPx) / 2;
                else if (align == 2) x += std::max(0, (textRight - textLeft) - widthPx);
                for (int p = lineStart; p < lineEnd; ++p)
                {
                    const TextStyle style = styleAtHeaderPosition(p);
                    HFONT font = CreateFontW(
                        -MulDiv(std::max(1, style.size), dpiY, 72), 0, 0, 0,
                        style.bold ? FW_BOLD : FW_NORMAL, style.italic, style.underline,
                        FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY, DEFAULT_PITCH, style.font.c_str());
                    if (!font) continue;
                    HGDIOBJ old = SelectObject(dc, font);
                    SetTextColor(dc, style.color.rgb());
                    const std::wstring ch = text.substr(p, 1);
                    SIZE cs{};
                    GetTextExtentPoint32W(dc, ch.c_str(), 1, &cs);
                    TextOutW(dc, x, y, ch.c_str(), 1);
                    x += cs.cx;
                    SelectObject(dc, old);
                    DeleteObject(font);
                }
                y += lineHeight;
                lineStart = i + 1;
            }
        }

        int firstLine = 0;

        while (
            firstLine <
                static_cast<int>(
                    lines.size()
                ) &&
            pages[firstLine] < page
        )
        {
            ++firstLine;
        }

        int lastLine = firstLine;

        while (
            lastLine <
                static_cast<int>(
                    lines.size()
                ) &&
            pages[lastLine] == page
        )
        {
            ++lastLine;
        }

        int y = bodyTop;
        int floatTopPx = -1;
        int floatBottomPx = -1;
        int floatWidthPx = 0;

        for (int i = firstLine;
             i < lastLine;
             ++i)
        {
            const LayoutLine& line =
                lines[i];

            const int lineStart =
                line.start;

            const int len =
                line.length;

            const int h =
                printerLineHeights[i];

            int x =
                textLeft;

            const int paragraphIndex = paragraphIndexAt(lineStart);
            const Paragraph* paragraph = (paragraphIndex >= 0 && paragraphIndex < static_cast<int>(m_document.paragraphs.size())) ? &m_document.paragraphs[paragraphIndex] : nullptr;
            const bool listLine = paragraph && paragraph->listType != 0;
            const int availableWidth =
                std::max(
                    1,
                    textRight - textLeft - (listLine ? MulDiv(28, dpiX, 96) : 0)
                );
            if (listLine) x += MulDiv(28, dpiX, 96);
            int lineXOffset = 0;
            if (line.floatAnchor)
            {
                const EmbeddedImage* image = imageAtPosition(lineStart);
                if (image)
                {
                    floatTopPx = y;
                    floatBottomPx = y + MulDiv(image->height, dpiY, 96);
                    floatWidthPx = MulDiv(image->width, dpiX, 96);
                }
            }
            else if (floatTopPx >= 0 && y >= floatTopPx && y < floatBottomPx)
            {
                lineXOffset = floatWidthPx + MulDiv(12, dpiX, 96);
            }
            x += lineXOffset;
            if (listLine && lineStart == paragraph->start)
            {
                std::wstring marker = L"\x2022";
                if (paragraph->listType == 2)
                {
                    int number = 1;
                    for (int pidx = paragraphIndex - 1; pidx >= 0 && m_document.paragraphs[pidx].listType == 2; --pidx) ++number;
                    marker = std::to_wstring(number) + L".";
                }
                const TextStyle markerStyle = styleAt(lineStart);
                HFONT markerFont = CreateFontW(
                    -MulDiv(std::max(1, markerStyle.size), dpiY, 72), 0, 0, 0,
                    markerStyle.bold ? FW_BOLD : FW_NORMAL, markerStyle.italic, markerStyle.underline,
                    FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                    CLEARTYPE_QUALITY, DEFAULT_PITCH, markerStyle.font.c_str());
                const int mx = textLeft + MulDiv(2, dpiX, 96);
                if (markerFont)
                {
                    HGDIOBJ oldFont = SelectObject(dc, markerFont);
                    SetTextColor(dc, RGB(0, 0, 0));
                    TextOutW(dc, mx, y, marker.c_str(), static_cast<int>(marker.size()));
                    SelectObject(dc, oldFont);
                    DeleteObject(markerFont);
                }
                else
                {
                    TextOutW(dc, mx, y, marker.c_str(), static_cast<int>(marker.size()));
                }
            }

            int align =
                len == 0
                    ? m_document.style.alignment
                    : styleAt(
                        lineStart
                    ).alignment;
            if (lineXOffset > 0)
                align = 0;

            SIZE total{};
            for (int c = 0;
                 c < len;
                 ++c)
            {
                const TextStyle& style =
                    styleAt(
                        lineStart + c
                    );

                HFONT font =
                    CreateFontW(
                        -MulDiv(
                            std::max(
                                1,
                                style.size
                            ),
                            dpiY,
                            72
                        ),
                        0,
                        0,
                        0,
                        style.bold
                            ? FW_BOLD
                            : FW_NORMAL,
                        style.italic,
                        style.underline,
                        FALSE,
                        DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY,
                        DEFAULT_PITCH,
                        style.font.c_str()
                    );

                if (!font)
                    continue;

                HGDIOBJ old =
                    SelectObject(
                        dc,
                        font
                    );

                SIZE ts{};

                if (m_document.text[lineStart + c] == L'\xFFFC')
                {
                    total.cx += MulDiv(imageWidthAt(lineStart + c), dpiX, 96);
                    SelectObject(
                        dc,
                        old
                    );
                    DeleteObject(
                        font
                    );
                    continue;
                }

                const std::wstring ch =
                    m_document.text.substr(
                        lineStart + c,
                        1
                    );

                GetTextExtentPoint32W(
                    dc,
                    ch.c_str(),
                    1,
                    &ts
                );

                total.cx += ts.cx;

                SelectObject(
                    dc,
                    old
                );

                DeleteObject(
                    font
                );
            }

            if (align == 1)
            {
                x +=
                    std::max(
                        0L,
                        availableWidth -
                            total.cx
                    ) / 2;
            }
            else if (align == 2)
            {
                x +=
                    std::max(
                        0L,
                        availableWidth -
                            total.cx
                    );
            }
            int justifySpaces = 0;
            int justifyExtraPerSpace = 0;
            if (align == 3 && !line.paragraphEnd && len > 1)
            {
                for (int c = 0; c < len; ++c)
                    if (iswspace(m_document.text[lineStart + c]))
                        ++justifySpaces;
                if (justifySpaces > 0)
                    justifyExtraPerSpace = std::max(0, availableWidth - static_cast<int>(total.cx)) / justifySpaces;
            }
            for (int c = 0;
                 c < len;
                 ++c)
            {
                if (m_document.text[lineStart + c] == L'\xFFFC')
                {
                    const EmbeddedImage* image = imageAtPosition(lineStart + c);
                    if (image)
                    {
                        void* bitmap = bitmapForImage(*image);
                        if (bitmap)
                        {
                            Gdiplus::Graphics graphics(dc);
                            graphics.DrawImage(static_cast<Gdiplus::Bitmap*>(bitmap), x, y,
                                               MulDiv(image->width, dpiX, 96),
                                               MulDiv(image->height, dpiY, 96));
                        }
                        x += MulDiv(imageWidthAt(lineStart + c), dpiX, 96);
                    }
                    continue;
                }

                const TextStyle& style =
                    styleAt(
                        lineStart + c
                    );

                HFONT font =
                    CreateFontW(
                        -MulDiv(
                            std::max(
                                1,
                                style.size
                            ),
                            dpiY,
                            72
                        ),
                        0,
                        0,
                        0,
                        style.bold
                            ? FW_BOLD
                            : FW_NORMAL,
                        style.italic,
                        style.underline,
                        FALSE,
                        DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY,
                        DEFAULT_PITCH,
                        style.font.c_str()
                    );

                if (!font)
                    continue;

                HGDIOBJ old =
                    SelectObject(
                        dc,
                        font
                    );

                SetTextColor(
                    dc,
                    style.color.rgb()
                );

                const std::wstring ch =
                    m_document.text.substr(
                        lineStart + c,
                        1
                    );

                SIZE cs{};

                GetTextExtentPoint32W(
                    dc,
                    ch.c_str(),
                    1,
                    &cs
                );

                TextOutW(
                    dc,
                    x,
                    y,
                    ch.c_str(),
                    1
                );

                x += cs.cx;
                if (justifyExtraPerSpace > 0 && iswspace(m_document.text[lineStart + c]))
                    x += justifyExtraPerSpace;

                SelectObject(
                    dc,
                    old
                );

                DeleteObject(
                    font
                );
            }

            y += h;
        }
        // Freehand ink for this page (printer coordinates: page-relative
        // screen pixels at 96 dpi, scaled to the printer).
        for (const InkStroke& stroke : m_document.strokes)
        {
            if (stroke.page != page || stroke.points.size() < 2)
                continue;
            Gdiplus::Graphics graphics(dc);
            Gdiplus::Pen pen(Gdiplus::Color(255, static_cast<BYTE>(stroke.color.r),
                                            static_cast<BYTE>(stroke.color.g),
                                            static_cast<BYTE>(stroke.color.b)),
                             static_cast<Gdiplus::REAL>(std::max(1, MulDiv(stroke.width, dpiX, 96))));
            pen.SetStartCap(Gdiplus::LineCapRound);
            pen.SetEndCap(Gdiplus::LineCapRound);
            std::vector<Gdiplus::Point> points;
            for (const POINT& point : stroke.points)
                points.push_back(Gdiplus::Point(MulDiv(point.x, dpiX, 96), MulDiv(point.y, dpiY, 96)));
            graphics.DrawLines(&pen, points.data(), static_cast<INT>(points.size()));
        }
        if (m_document.footer)
        {
            const std::wstring text = m_document.footerText.empty() ? L"Footer" : m_document.footerText;
            std::vector<std::tuple<int,int,int>> footerLines;
            int totalHeight = 0;
            int lineStart = 0;
            for (int i = 0; i <= static_cast<int>(text.size()); ++i)
            {
                if (i != static_cast<int>(text.size()) && text[i] != L'\n')
                    continue;
                int lineHeight = MulDiv(18, dpiY, 72);
                for (int p = lineStart; p < i; ++p)
                {
                    const TextStyle style = styleAtFooterPosition(p);
                    lineHeight = std::max(lineHeight, MulDiv(style.size + 9, dpiY, 72));
                }
                footerLines.emplace_back(lineStart, i, lineHeight);
                totalHeight += lineHeight;
                lineStart = i + 1;
            }
            int y = printableH - bodyBottom;
            (void)totalHeight;
            for (const auto& line : footerLines)
            {
                const int first = std::get<0>(line);
                const int last = std::get<1>(line);
                const int lineHeight = std::get<2>(line);
                int widthPx = 0;
                int align = m_document.footerAlignment;
                for (int p = first; p < last; ++p)
                {
                    const TextStyle style = styleAtFooterPosition(p);
                    HFONT font = CreateFontW(
                        -MulDiv(std::max(1, style.size), dpiY, 72), 0, 0, 0,
                        style.bold ? FW_BOLD : FW_NORMAL, style.italic, style.underline,
                        FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY, DEFAULT_PITCH, style.font.c_str());
                    if (!font) continue;
                    HGDIOBJ old = SelectObject(dc, font);
                    SIZE ts{};
                    GetTextExtentPoint32W(dc, text.substr(p, 1).c_str(), 1, &ts);
                    widthPx += ts.cx;
                    SelectObject(dc, old);
                    DeleteObject(font);
                    if (p == first) align = style.alignment;
                }
                int x = textLeft;
                if (align == 1) x += std::max(0, (textRight - textLeft) - widthPx) / 2;
                else if (align == 2) x += std::max(0, (textRight - textLeft) - widthPx);
                for (int p = first; p < last; ++p)
                {
                    const TextStyle style = styleAtFooterPosition(p);
                    HFONT font = CreateFontW(
                        -MulDiv(std::max(1, style.size), dpiY, 72), 0, 0, 0,
                        style.bold ? FW_BOLD : FW_NORMAL, style.italic, style.underline,
                        FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY, DEFAULT_PITCH, style.font.c_str());
                    if (!font) continue;
                    HGDIOBJ old = SelectObject(dc, font);
                    SetTextColor(dc, style.color.rgb());
                    const std::wstring ch = text.substr(p, 1);
                    SIZE cs{};
                    GetTextExtentPoint32W(dc, ch.c_str(), 1, &cs);
                    TextOutW(dc, x, y, ch.c_str(), 1);
                    x += cs.cx;
                    SelectObject(dc, old);
                    DeleteObject(font);
                }
                y += lineHeight;
            }
        }
        if (EndPage(dc) <= 0)
        {
            AbortDoc(dc);
            DeleteDC(dc);
            return false;
        }
    }
    const int endDoc =
        EndDoc(dc);
    DeleteDC(dc);
    return endDoc > 0;
}

void Writer::registerFileAssociation()
{
    wchar_t exe[MAX_PATH]{};

    DWORD exeLength =
        GetModuleFileNameW(
            nullptr,
            exe,
            MAX_PATH
        );

    if (exeLength == 0 ||
        exeLength >= MAX_PATH)
    {
        return;
    }

    HKEY key{};

    if (RegCreateKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Classes\\.owdoc",
            0,
            nullptr,
            0,
            KEY_WRITE,
            nullptr,
            &key,
            nullptr
        ) == ERROR_SUCCESS)
    {
        const wchar_t* value =
            L"OfficeWareWriter.Document";

        RegSetValueExW(
            key,
            nullptr,
            0,
            REG_SZ,
            reinterpret_cast<
                const BYTE*
            >(value),
            static_cast<DWORD>(
                (wcslen(value) + 1) *
                sizeof(wchar_t)
            )
        );

        RegCloseKey(key);
    }

    if (RegCreateKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Classes\\OfficeWareWriter.Document",
            0,
            nullptr,
            0,
            KEY_WRITE,
            nullptr,
            &key,
            nullptr
        ) == ERROR_SUCCESS)
    {
        const wchar_t* value =
            L"OfficeWare Writer Document";

        RegSetValueExW(
            key,
            nullptr,
            0,
            REG_SZ,
            reinterpret_cast<
                const BYTE*
            >(value),
            static_cast<DWORD>(
                (wcslen(value) + 1) *
                sizeof(wchar_t)
            )
        );

        RegCloseKey(key);
    }

    if (RegCreateKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Classes\\OfficeWareWriter.Document\\DefaultIcon",
            0,
            nullptr,
            0,
            KEY_WRITE,
            nullptr,
            &key,
            nullptr
        ) == ERROR_SUCCESS)
    {
        std::wstring icon =
            L"\"" +
            std::wstring(exe) +
            L"\",1";

        RegSetValueExW(
            key,
            nullptr,
            0,
            REG_SZ,
            reinterpret_cast<
                const BYTE*
            >(icon.c_str()),
            static_cast<DWORD>(
                (icon.size() + 1) *
                sizeof(wchar_t)
            )
        );

        RegCloseKey(key);
    }

    if (RegCreateKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Classes\\OfficeWareWriter.Document\\shell\\open\\command",
            0,
            nullptr,
            0,
            KEY_WRITE,
            nullptr,
            &key,
            nullptr
        ) == ERROR_SUCCESS)
    {
        std::wstring command =
            L"\"" +
            std::wstring(exe) +
            L"\" \"%1\"";

        RegSetValueExW(
            key,
            nullptr,
            0,
            REG_SZ,
            reinterpret_cast<
                const BYTE*
            >(command.c_str()),
            static_cast<DWORD>(
                (command.size() + 1) *
                sizeof(wchar_t)
            )
        );

        RegCloseKey(key);
    }

    SHChangeNotify(
        SHCNE_ASSOCCHANGED,
        SHCNF_IDLIST,
        nullptr,
        nullptr
    );
}
