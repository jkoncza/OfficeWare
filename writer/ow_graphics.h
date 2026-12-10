#pragma once

#include <windows.h>
#include <string>
#include <vector>
#include <map>
#include <tuple>

namespace OW
{
    struct Color
    {
        BYTE r = 0;
        BYTE g = 0;
        BYTE b = 0;
        BYTE a = 255;

        COLORREF rgb() const
        {
            return RGB(r, g, b);
        }
    };

    struct Rect
    {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;

        bool contains(int px, int py) const
        {
            return px >= x &&
                   py >= y &&
                   px < x + w &&
                   py < y + h;
        }
    };

    class Graphics
    {
    public:
        Graphics();
        ~Graphics();
        using PaintCallback = void (*)(void*, HDC);
        void setPaintCallback(
            PaintCallback callback,
            void* data
        );

        bool create(
            HINSTANCE instance,
            const wchar_t* title,
            int width,
            int height,
            void* owner
        );

        int run();

        HWND hwnd() const { return m_hwnd; }
        HDC dc() const { return m_dc; }

        void invalidate();
        void invalidateRect(const Rect& rect);

        void begin(HDC dc);
        void end();
    void setClip(const Rect& rect);
    void resetClip();

        void clear(Color color);

        void fill(
            const Rect& rect,
            Color color
        );

        void outline(
            const Rect& rect,
            Color color,
            int thickness = 1
        );

        void line(
            int x1,
            int y1,
            int x2,
            int y2,
            Color color,
            int thickness = 1
        );

        void fillRounded(
            const Rect& rect,
            Color color,
            int radius = 6
        );

        void outlineRounded(
            const Rect& rect,
            Color color,
            int thickness = 1,
            int radius = 6
        );

        void text(
            const std::wstring& value,
            const Rect& rect,
            Color color,
            int size,
            bool bold = false,
            bool italic = false,
            bool underline = false,
            int align = DT_LEFT
        );

        SIZE measureText(
            const std::wstring& value,
            int size,
            bool bold = false
        );

        // Measure without allocating a temporary string (hot path:
        // layout and drawing measure one character at a time).
        SIZE measureSpan(
            const wchar_t* value,
            int length,
            int size,
            bool bold = false,
            bool italic = false,
            bool underline = false
        );

        void textSpan(
            const wchar_t* value,
            int length,
            const Rect& rect,
            Color color,
            int size,
            bool bold = false,
            bool italic = false,
            bool underline = false,
            int align = DT_LEFT
        );

        void setCursor(POINT point);

        void setFontFamily(
            const std::wstring& family
        );

        static LRESULT CALLBACK WindowProc(
            HWND hwnd,
            UINT message,
            WPARAM wParam,
            LPARAM lParam
        );

    private:
        HWND m_hwnd = nullptr;
        void* m_owner = nullptr;
        HINSTANCE m_instance = nullptr;
        std::wstring m_fontFamily = L"Segoe UI";
        PaintCallback m_paintCallback = nullptr;
        void* m_paintData = nullptr;
        HDC m_dc = nullptr;
        // Font cache: creating a GDI font per measured/drawn character
        // was the main reason typing got slower as a document grew.
        // Key: family, size, bold, italic, underline.
        std::map<std::tuple<std::wstring, int, bool, bool, bool>, HFONT> m_fontCache;
        HFONT cachedFont(int size, bool bold, bool italic, bool underline);
        void clearFontCache();
    };
}
