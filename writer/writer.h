#pragma once

#include "ow_graphics.h"

#include <string>
#include <vector>
#include <fstream>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>

class Writer
{
public:
    Writer(HINSTANCE instance);
    ~Writer();

    bool start(
        int argc,
        wchar_t** argv
    );

    int run();

    void paint(HDC dc);

    void onChar(wchar_t character);
    void onKeyDown(WPARAM key);
    void onMouseDown(int x, int y);
    void onMouseMove(int x, int y);
    void onMouseUp(int x, int y);
    void onMouseRightDown(int x, int y);
    void onMouseDoubleClick(int x, int y);
    void onMouseWheel(int delta);
    void onTimer(UINT_PTR timerId);

    void onCommand(int command);
    bool confirmClose();

    HWND window() const;
    int scrollOffset() const { return m_scrollY; }

private:
    // A picture in the document. It is anchored to one placeholder
    // character (U+FFFC, the object-replacement character) in the text,
    // so it flows, wraps, saves and prints with the document. The file
    // bytes are stored verbatim in the .owdoc (PNG/JPG/BMP/GIF as-is),
    // so a saved document never depends on the original picture file.
    struct EmbeddedImage
    {
        int id = 0;
        int position = 0; // index of the U+FFFC placeholder in the text
        int width = 0;    // display width in screen pixels (96 dpi)
        int height = 0;   // display height in screen pixels (96 dpi)
        // 0 = Inline (picture on its own line), 1 = Square (text flows
        // around it), 2 = Top and Bottom (own line, like Inline).
        int wrap = 0;
        std::vector<unsigned char> data;
    };

    // One freehand pen/highlighter stroke from the Draw tab, in
    // page-relative screen pixels (96 dpi). Saved in the .owdoc.
    struct InkStroke
    {
        int id = 0;
        int page = 0;
        OW::Color color{0, 0, 0};
        int width = 2;
        std::vector<POINT> points;
    };

    struct TextStyle
    {
        std::wstring font = L"Segoe UI";
        int size = 12;

        bool bold = false;
        bool italic = false;
        bool underline = false;

        OW::Color color{
            0, 0, 0
        };

        int alignment = 0;
    };

    struct TextRun
    {
        int start = 0;
        int length = 0;
        TextStyle style;
    };

    struct Paragraph
    {
        int start = 0;
        int length = 0;
        int alignment = 0;
        int leftIndent = 0;
        int rightIndent = 0;
        int firstLineIndent = 0;
        int spaceBefore = 0;
        int spaceAfter = 0;
        float lineSpacing = 1.0f;
        // 0 = normal paragraph, 1 = bulleted, 2 = numbered.
        int listType = 0;
    };

    struct EditOperation
    {
        enum Type
        {
            InsertText,
            DeleteText,
            ReplaceText,
            ApplyStyle,
            SetAlignment,
            SetMargins,
            SetHeader,
            SetFooter,
            SetList,
            InsertImage,
            SetImageSize,
            SetImageWrap,
            InsertStroke,
            DeleteStroke,
            SetLineSpacing
        };

        Type type = InsertText;
        int target = 0;
        int position = 0;
        std::wstring text;
        std::wstring replacedText;
        std::vector<TextStyle> oldStyles;
        std::vector<TextStyle> newStyles;
        std::vector<int> oldParagraphLists;
        std::vector<int> newParagraphLists;

        int oldCursor = 0;
        int newCursor = 0;
        int oldSelectionStart = 0;
        int oldSelectionEnd = 0;
        int newSelectionStart = 0;
        int newSelectionEnd = 0;
        int oldEditTarget = 0;
        int newEditTarget = 0;

        int oldMarginLeft = 0;
        int oldMarginRight = 0;
        int oldMarginTop = 0;
        int oldMarginBottom = 0;
        int newMarginLeft = 0;
        int newMarginRight = 0;
        int newMarginTop = 0;
        int newMarginBottom = 0;

        bool oldEnabled = false;
        bool newEnabled = false;
        int oldAlignment = 0;
        int newAlignment = 0;
        TextStyle oldStyle;
        TextStyle newStyle;
        EmbeddedImage image;
        bool hasImage = false;
        InkStroke stroke;
        bool hasStroke = false;
        int oldImageWidth = 0;
        int oldImageHeight = 0;
        int newImageWidth = 0;
        int newImageHeight = 0;
        int paragraphIndex = -1;
        float oldSpacing = 1.0f;
        float newSpacing = 1.0f;
        int oldWrap = 0;
        int newWrap = 0;
        int imageId = 0;
        // Pictures removed by a DeleteText operation, so undo can put
        // them back instead of only restoring the placeholder character.
        std::vector<EmbeddedImage> deletedImages;
        std::uint64_t oldState = 0;
        std::uint64_t newState = 0;
    };

    struct LayoutLine
    {
        int start = 0;
        int length = 0;
        bool paragraphEnd = false;
        // Square-wrap float: this line is shifted right by xOffset because
        // a floating picture sits to its left.
        int xOffset = 0;
        // This line is only the anchor of a floating (Square) picture:
        // it takes no vertical space and draws the picture instead of text.
        bool floatAnchor = false;
        // Page break (Ctrl+Enter) before this line.
        bool pageBreakBefore = false;
    };

    struct Document
    {
        std::wstring text;

        TextStyle style;
        TextStyle headerStyle;
        TextStyle footerStyle;
        // Style runs are the authoritative body-formatting model.
        std::vector<TextRun> runs;
        std::vector<TextStyle> headerCharacterStyles;
        std::vector<TextStyle> footerCharacterStyles;
        std::vector<Paragraph> paragraphs;
        std::vector<TextRun> headerRuns;
        std::vector<TextRun> footerRuns;

        // Kept as a compatibility cache for the existing renderer/printing code.
        // It is rebuilt from runs and is not written to disk.
        std::vector<TextStyle> characterStyles;

        int marginLeft = 72;
        int marginRight = 72;
        int marginTop = 72;
        int marginBottom = 72;

        bool header = false;
        bool footer = false;

        int headerAlignment = 0;
        int footerAlignment = 0;

        std::wstring headerText;
        std::wstring footerText;

        std::vector<EmbeddedImage> images;
        std::vector<InkStroke> strokes;

        std::wstring filename;

        bool modified = false;
    };

    enum
    {
        CMD_NEW = 1001,
        CMD_OPEN,
        CMD_SAVE,
        CMD_SAVE_AS,
        CMD_PRINT,
        CMD_PRINT_PREVIEW,
        CMD_EXIT,
        CMD_EXPORT_DOCX,

        CMD_BOLD,
        CMD_ITALIC,
        CMD_UNDERLINE,

        CMD_ALIGN_LEFT,
        CMD_ALIGN_CENTER,
        CMD_ALIGN_RIGHT,
        CMD_ALIGN_JUSTIFY,

        CMD_FONT,
        CMD_FONT_SIZE,
        CMD_FONT_COLOR,

        CMD_MARGIN,
        CMD_HEADER,
        CMD_FOOTER,
        CMD_UNDO,
        CMD_REDO,
        CMD_BULLET_LIST,
        CMD_NUMBERED_LIST,
        CMD_INSERT_IMAGE,
        CMD_PAGE_BREAK,
        CMD_LINE_SPACING,
        CMD_WRAP_TEXT,
        CMD_INK_PEN_BLACK,
        CMD_INK_PEN_BLUE,
        CMD_INK_PEN_RED,
        CMD_INK_HIGHLIGHTER,
        CMD_INK_ERASER,
        CMD_INK_CLEAR
    };

    // Ribbon tabs (m_activeTab).
    enum
    {
        TAB_HOME = 0,
        TAB_INSERT,
        TAB_DRAW,
        TAB_LAYOUT
    };

    HINSTANCE m_instance;

    OW::Graphics m_graphics;
    Document m_document;

    ULONG_PTR m_gdiplusToken = 0;
    int m_nextImageId = 1;
    // Decoded pictures, cached by image id so a repaint does not
    // re-decode the file bytes every frame.
    std::map<int, void*> m_imageBitmaps;

    bool m_fileMenu = false;
    bool m_previewMode = false;

    int m_activeTab = TAB_HOME;
    // Ink tool: 0 = off, 1 = pen, 2 = highlighter, 3 = eraser.
    int m_inkTool = 0;
    OW::Color m_inkColor{0, 0, 0};
    int m_nextStrokeId = 1;
    bool m_drawingInk = false;
    InkStroke m_currentStroke;
    // Selected picture (by image id, 0 = none) and resize drag state.
    int m_selectedImageId = 0;
    bool m_resizingImage = false;
    int m_resizeImageId = 0;
    int m_resizeCorner = 0; // 0 = top-left, 1 = top-right, 2 = bottom-left, 3 = bottom-right
    int m_resizeStartX = 0;
    int m_resizeStartY = 0;
    int m_resizeStartWidth = 0;
    int m_resizeStartHeight = 0;

    int m_cursor = 0;
    int m_selectionStart = 0;
    int m_selectionEnd = 0;

    bool m_selecting = false;
    bool m_cursorVisible = true;
    int m_editTarget = 0;
    int m_scrollY = 0;
    // Smooth scrolling: the wheel moves this target and a short
    // timer glides m_scrollY towards it, so the page glides
    // instead of jumping 60 px per notch. The glide is timed
    // (see onTimer), so it always takes the same wall-clock
    // time no matter how fast the timer ticks. Kept in step with
    // m_scrollY whenever the scroll is set directly.
    int m_scrollTargetY = 0;
    // Where the current glide started, and when (GetTickCount).
    int m_scrollAnimFrom = 0;
    DWORD m_scrollAnimStart = 0;
    // Scroll limit, kept fresh by paint() (see onMouseWheel). -1
    // means no paint has run yet. Wheel delta left over from a
    // partial notch, so smooth-scroll wheels still scroll evenly.
    int m_scrollMaximum = -1;
    int m_wheelRemainder = 0;

    bool m_showColorMenu = false;
    bool m_showFontMenu = false;
    bool m_showSizeMenu = false;

    // Hover state for the title bar, ribbon and File menu. Drawing and
    // hit-testing both read ribbonLayout(), so they can never drift apart.
    int m_hoverCommand = 0;
    int m_hoverTitleCommand = 0;
    int m_hoverFileItem = -1;

    int m_fontSize = 12;

    // Spellcheck: red squiggles + right-click suggestions. The
    // misspelling lists hold [start, end) character ranges in the
    // body, header and footer text; they are rebuilt lazily whenever
    // the text (or the ignore/custom word sets) changes.
    bool m_spellDirty = true;
    std::vector<std::pair<int, int>> m_bodyMisspellings;
    std::vector<std::pair<int, int>> m_headerMisspellings;
    std::vector<std::pair<int, int>> m_footerMisspellings;
    std::set<std::string> m_ignoredWords; // lowercase, this session only
    std::set<std::string> m_customWords;  // lowercase, from custom.dic
    std::wstring m_customDictPath;

    std::vector<std::wstring> m_fonts;

    std::vector<EditOperation> m_undoStack;
    std::vector<EditOperation> m_redoStack;
    std::uint64_t m_currentHistoryState = 1;
    std::uint64_t m_savedHistoryState = 1;
    std::uint64_t m_nextHistoryState = 2;

    void writeTextStyle(
        std::ofstream& file,
        const TextStyle& style
    );

    bool readTextStyle(
        std::ifstream& file,
        TextStyle& style
    );

    void newDocument();

    void clearHistory();
    void pushUndo(EditOperation operation, bool allowMerge = false);
    bool canUndo() const;
    bool canRedo() const;
    void undo();
    void redo();
    void applyEditOperation(const EditOperation& operation, bool reverse);
    void finishEditOperation(EditOperation& operation);
    void coalesceSelectionReplacement();

    void normalizeStyleRuns();
    void rebuildStyleCache();
    void rebuildRunsFromStyleCache();
    void rebuildParagraphs();
    void toggleList(int listType);
    int paragraphIndexAt(int position) const;

    TextStyle styleAtPosition(int position) const;
    std::vector<TextStyle> stylesForRange(int start, int length) const;
    void replaceStyleRange(
        int start,
        int length,
        const std::vector<TextStyle>& styles
    );
    void insertStyleRange(
        int position,
        const std::vector<TextStyle>& styles
    );
    void eraseStyleRange(
        int position,
        int length
    );

    // Header/footer per-character formatting.
    TextStyle styleAtHeaderPosition(int position) const;
    TextStyle styleAtFooterPosition(int position) const;

    std::vector<TextStyle> stylesForHeaderRange(
        int start,
        int length
    ) const;

    std::vector<TextStyle> stylesForFooterRange(
        int start,
        int length
    ) const;

    void insertHeaderStyleRange(
        int position,
        const std::vector<TextStyle>& styles
    );

    void insertFooterStyleRange(
        int position,
        const std::vector<TextStyle>& styles
    );

    void eraseHeaderStyleRange(
        int position,
        int length
    );

    void eraseFooterStyleRange(
        int position,
        int length
    );

    void replaceHeaderStyleRange(
        int start,
        int length,
        const std::vector<TextStyle>& styles
    );

    void replaceFooterStyleRange(
        int start,
        int length,
        const std::vector<TextStyle>& styles
    );
    void rebuildHeaderFooterStyleRuns();
    void syncHeaderFooterInsertionStyle();
    std::vector<LayoutLine> buildLayoutLines();
    int layoutLineHeight(const LayoutLine& line) const;
    std::vector<int> calculateLayoutPages(const std::vector<LayoutLine>& lines) const;

    bool openDocument(
        const std::wstring& filename
    );

    bool saveDocument();

    bool saveDocumentAs();

    // Export to Word: shows the Save dialog and writes a .docx.
    bool exportToDocx();

    bool writeDocxFile(
        const std::wstring& filename
    );

    bool saveOWDOC(
        const std::wstring& filename
    );

    bool loadOWDOC(
        const std::wstring& filename
    );

    bool printDocument();
    void printPreview();

    void registerFileAssociation();

    // One centred page position, shared by drawing, hit-testing and
    // the I-beam cursor check, so clicks always land where the page is.
    int pageX() const;

    struct RibbonLayout
    {
        int clientWidth = 1280;
        int controlsY = 52;
        int controlsH = 34;
        OW::Rect fileTab{0, 0, 64, 40};
        OW::Rect homeTab{64, 0, 68, 40};
        OW::Rect insertTab{132, 0, 68, 40};
        OW::Rect drawTab{200, 0, 62, 40};
        OW::Rect layoutTab{262, 0, 72, 40};
        OW::Rect save{1158, 6, 34, 28};
        OW::Rect undo{1196, 6, 34, 28};
        OW::Rect redo{1234, 6, 34, 28};
        OW::Rect font{12, 52, 148, 34};
        OW::Rect size{166, 52, 60, 34};
        OW::Rect bold{232, 52, 34, 34};
        OW::Rect italic{270, 52, 34, 34};
        OW::Rect underline{308, 52, 34, 34};
        OW::Rect color{348, 52, 58, 34};
        OW::Rect alignLeft{426, 52, 36, 34};
        OW::Rect alignCenter{466, 52, 36, 34};
        OW::Rect alignRight{506, 52, 36, 34};
        OW::Rect alignJustify{546, 52, 36, 34};
        OW::Rect bullets{602, 52, 84, 34};
        OW::Rect numbered{692, 52, 96, 34};
        OW::Rect margin{808, 52, 88, 34};
        OW::Rect header{902, 52, 78, 34};
        OW::Rect footer{986, 52, 78, 34};
        OW::Rect picture{1072, 52, 92, 34};
        // Insert tab.
        OW::Rect pageBreak{114, 52, 104, 34};
        OW::Rect wrap{400, 52, 132, 34};
        // Draw tab.
        OW::Rect inkBlack{12, 52, 84, 34};
        OW::Rect inkBlue{102, 52, 84, 34};
        OW::Rect inkRed{192, 52, 74, 34};
        OW::Rect inkHighlighter{272, 52, 100, 34};
        OW::Rect inkEraser{378, 52, 80, 34};
        OW::Rect inkClear{464, 52, 90, 34};
        // Layout tab.
        OW::Rect lineSpacing{106, 52, 118, 34};
    };

    RibbonLayout ribbonLayout() const;
    // 0 = nothing in the ribbon/title bar. Otherwise a CMD_* value.
    int ribbonCommandAt(int x, int y) const;
    int titleCommandAt(int x, int y) const;
    // -1 = not on a File-menu item, otherwise the item index (0..6).
    int fileMenuItemAt(int x, int y) const;
    OW::Rect caretRect();
    void invalidateCaret();

    const EmbeddedImage* imageAtPosition(int position) const;
    EmbeddedImage* imageAtPosition(int position);
    int imageWidthAt(int position) const;
    void* bitmapForImage(const EmbeddedImage& image);
    void clearImageBitmaps();
    void shiftImages(int fromPosition, int delta);
    void removeImagesInRange(int first, int last);
    void insertImage();
    void setLineSpacing(float spacing);
    void insertPageBreak();
    void cycleWrapText();
    bool pictureScreenRect(const EmbeddedImage& image, OW::Rect& rect);
    void selectImageAt(int x, int y);
    void deleteSelectedImage();
    void beginInkStroke(int x, int y);
    void addInkPoint(int x, int y);
    void endInkStroke();
    void eraseStrokeAt(int x, int y);
    void clearInkStrokes();
    std::wstring wrapModeName() const;
    bool loadImageFile(const std::wstring& filename, EmbeddedImage& image);
    void insertText(const std::wstring& text);
    void copySelectionToClipboard();
    void pasteFromClipboard();

    void drawMenu();

    void drawToolbar();

    void drawDocument(
        const std::vector<LayoutLine>& lines,
        const std::vector<int>& linePages
    );

    void drawStatusBar(
        const std::vector<LayoutLine>& lines,
        const std::vector<int>& linePages
    );

    void drawButton(
        const OW::Rect& rect,
        const std::wstring& label,
        bool selected = false,
        bool hover = false,
        bool disabled = false,
        bool textBold = false,
        bool textItalic = false,
        bool textUnderline = false
    );

    void drawDropdownButton(
        const OW::Rect& rect,
        const std::wstring& label,
        bool hover
    );

    void drawAlignButton(
        const OW::Rect& rect,
        int alignment,
        bool selected,
        bool hover
    );

    void drawColorButton(
        const OW::Rect& rect,
        const TextStyle& activeStyle,
        bool hover
    );

    void insertCharacter(
        wchar_t character
    );

    void deleteSelection();

    void deleteBack();

    void deleteForward();

    void moveCursorLeft();

    void moveCursorRight();

    void moveCursorUp();

    void moveCursorDown();

    // Body only: move one visual (wrapped) line up (-1) or down (+1).
    void moveCursorVisualLine(int direction);

    void selectAll();

    int textPositionFromPoint(
        int x,
        int y
    );

    void markSpellDirty();
    void ensureSpellChecked();
    void scanTextForMisspellings(
        const std::wstring& text,
        std::vector<std::pair<int, int>>& out
    );
    bool isWordCorrect(const std::wstring& word) const;
    std::vector<std::wstring> spellingSuggestions(
        const std::wstring& word
    ) const;
    bool wordBoundariesAt(
        const std::wstring& text,
        int position,
        int& start,
        int& end
    ) const;
    bool positionFromPoint(int x, int y, int& target, int& position);
    void selectWordAt(int target, int position);
    void replaceWord(
        int target,
        int wordStart,
        int wordEnd,
        const std::wstring& replacement
    );
    // One right-click menu: spelling fixes (when the word is
    // misspelled) on top, Cut/Copy/Paste/Select All underneath.
    void showContextMenu(
        int x,
        int y,
        int target,
        int wordStart,
        int wordEnd,
        const std::wstring& word,
        bool misspelled
    );
    void loadCustomDictionary();
    void addWordToDictionary(const std::wstring& word);
    void drawSquiggle(int x, int y, int width);

    std::vector<std::wstring>
    splitLines(
        const std::wstring& text
    ) const;

    std::wstring
    getFileNameOnly(
        const std::wstring& path
    ) const;

    std::wstring
    getFileExtension(
        const std::wstring& path
    ) const;

    void setTitle();

    void resetCursorBlink();

    const TextStyle& styleAt(
        int position
    ) const;

    void applyStyleToSelection(
        void (Writer::*change)(TextStyle&)
    );

    void toggleBold(TextStyle& style);
    void toggleItalic(TextStyle& style);
    void toggleUnderline(TextStyle& style);
    void setFont(TextStyle& style);
    void setFontSize(TextStyle& style);
    void setFontAndSize(TextStyle& style);
    void chooseFontAndSize();
    void chooseColor();
    void setColor(TextStyle& style);
    void alignSelection(int alignment);
    void editMargins();
    void reflowBodyText();

    int headerAreaHeight() const;
    int headerFooterPositionFromPoint(int x, int y, bool header);
    int footerAreaHeight() const;
    int bodyLineHeight(int lineStart, int lineLength) const;
    int pageBodyHeight() const;
    std::vector<int> calculateLinePages(
        const std::vector<std::wstring>& lines
    ) const;
};
