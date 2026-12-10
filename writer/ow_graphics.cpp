#include "ow_graphics.h"
#include "writer.h"
#include <windowsx.h>

namespace
{
    const wchar_t* OW_WINDOW_CLASS =
        L"OfficeWareWriterWindow";

    HBRUSH makeBrush(OW::Color color)
    {
        return CreateSolidBrush(color.rgb());
    }

    HPEN makePen(OW::Color color, int thickness)
    {
        return CreatePen(
            PS_SOLID,
            thickness,
            color.rgb()
        );
    }

    HFONT makeFont(
        int size,
        bool bold,
        bool italic,
        bool underline,
        const wchar_t* family
    )
    {
        return CreateFontW(
            -size,
            0,
            0,
            0,
            bold ? FW_BOLD : FW_NORMAL,
            italic ? TRUE : FALSE,
            underline ? TRUE : FALSE,
            FALSE,
            DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE,
            family
        );
    }
}

namespace OW
{
    Graphics::Graphics()
    {
    }

    void Graphics::setPaintCallback(
        PaintCallback callback,
        void* data
    )
    {
        m_paintCallback = callback;
        m_paintData = data;
    }

    Graphics::~Graphics()
    {
        clearFontCache();
        if (m_hwnd)
        {
            DestroyWindow(m_hwnd);
            m_hwnd = nullptr;
        }
    }

    HFONT Graphics::cachedFont(int size, bool bold, bool italic, bool underline)
    {
        auto key = std::make_tuple(m_fontFamily, size, bold, italic, underline);
        auto it = m_fontCache.find(key);
        if (it != m_fontCache.end())
            return it->second;
        HFONT font = makeFont(size, bold, italic, underline, m_fontFamily.c_str());
        if (font)
            m_fontCache.emplace(key, font);
        return font;
    }

    void Graphics::clearFontCache()
    {
        for (auto& entry : m_fontCache)
            if (entry.second)
                DeleteObject(entry.second);
        m_fontCache.clear();
    }

    bool Graphics::create(
        HINSTANCE instance,
        const wchar_t* title,
        int width,
        int height,
        void* owner
    )
    {
        m_instance = instance;
        m_owner = owner;

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.hInstance = instance;
        wc.lpfnWndProc = WindowProc;
        wc.lpszClassName = OW_WINDOW_CLASS;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wc.hIconSm = wc.hIcon;
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;

        wc.hbrBackground =
            static_cast<HBRUSH>(
                GetStockObject(WHITE_BRUSH)
            );

        RegisterClassExW(&wc);

        m_hwnd = CreateWindowExW(
            0,
            OW_WINDOW_CLASS,
            title,
            WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            width,
            height,
            nullptr,
            nullptr,
            instance,
            this
        );

        if (!m_hwnd)
            return false;

        ShowWindow(m_hwnd, SW_SHOW);
        UpdateWindow(m_hwnd);

        return true;
    }

    int Graphics::run()
    {
        MSG msg{};

        while (GetMessageW(
            &msg,
            nullptr,
            0,
            0) > 0)
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        return static_cast<int>(msg.wParam);
    }

    void Graphics::invalidate()
    {
        if (m_hwnd)
        {
            InvalidateRect(
                m_hwnd,
                nullptr,
                FALSE
            );
        }
    }

    void Graphics::invalidateRect(const Rect& rect)
    {
        if (!m_hwnd)
            return;
        RECT r{rect.x, rect.y, rect.x + rect.w, rect.y + rect.h};
        InvalidateRect(m_hwnd, &r, FALSE);
    }

    void Graphics::begin(HDC dc)
    {
        m_dc = dc;
    }

    void Graphics::end()
    {
        m_dc = nullptr;
    }
    void Graphics::setClip(const Rect& rect)
    {
        if (!m_dc)
            return;

        IntersectClipRect(
            m_dc,
            rect.x,
            rect.y,
            rect.x + rect.w,
            rect.y + rect.h
        );
    }

    void Graphics::resetClip()
    {
        if (!m_dc)
            return;

        SelectClipRgn(m_dc, nullptr);
    }

    void Graphics::clear(Color color)
    {
        if (!m_dc)
            return;

        RECT r{};
        GetClientRect(m_hwnd, &r);

        HBRUSH brush = makeBrush(color);

        FillRect(
            m_dc,
            &r,
            brush
        );

        DeleteObject(brush);
    }

    void Graphics::fill(
        const Rect& rect,
        Color color
    )
    {
        if (!m_dc)
            return;

        RECT r{
            rect.x,
            rect.y,
            rect.x + rect.w,
            rect.y + rect.h
        };

        HBRUSH brush = makeBrush(color);

        FillRect(
            m_dc,
            &r,
            brush
        );

        DeleteObject(brush);
    }

    void Graphics::outline(
        const Rect& rect,
        Color color,
        int thickness
    )
    {
        if (!m_dc)
            return;

        HPEN pen = makePen(
            color,
            thickness
        );

        HGDIOBJ oldPen =
            SelectObject(m_dc, pen);

        HGDIOBJ oldBrush =
            SelectObject(
                m_dc,
                GetStockObject(HOLLOW_BRUSH)
            );

        Rectangle(
            m_dc,
            rect.x,
            rect.y,
            rect.x + rect.w,
            rect.y + rect.h
        );

        SelectObject(m_dc, oldPen);
        SelectObject(m_dc, oldBrush);

        DeleteObject(pen);
    }

    void Graphics::fillRounded(const Rect& rect, Color color, int radius)
    {
        if (!m_dc)
            return;
        HBRUSH brush = makeBrush(color);
        HGDIOBJ oldBrush = SelectObject(m_dc, brush);
        HPEN pen = makePen(color, 1);
        HGDIOBJ oldPen = SelectObject(m_dc, pen);
        RoundRect(m_dc, rect.x, rect.y, rect.x + rect.w, rect.y + rect.h,
                  radius * 2, radius * 2);
        SelectObject(m_dc, oldPen);
        SelectObject(m_dc, oldBrush);
        DeleteObject(pen);
        DeleteObject(brush);
    }

    void Graphics::outlineRounded(const Rect& rect, Color color, int thickness, int radius)
    {
        if (!m_dc)
            return;
        HPEN pen = makePen(color, thickness);
        HGDIOBJ oldPen = SelectObject(m_dc, pen);
        HGDIOBJ oldBrush = SelectObject(m_dc, GetStockObject(HOLLOW_BRUSH));
        RoundRect(m_dc, rect.x, rect.y, rect.x + rect.w, rect.y + rect.h,
                  radius * 2, radius * 2);
        SelectObject(m_dc, oldPen);
        SelectObject(m_dc, oldBrush);
        DeleteObject(pen);
    }

    void Graphics::line(
        int x1,
        int y1,
        int x2,
        int y2,
        Color color,
        int thickness
    )
    {
        if (!m_dc)
            return;

        HPEN pen = makePen(
            color,
            thickness
        );

        HGDIOBJ oldPen =
            SelectObject(m_dc, pen);

        MoveToEx(
            m_dc,
            x1,
            y1,
            nullptr
        );

        LineTo(
            m_dc,
            x2,
            y2
        );

        SelectObject(
            m_dc,
            oldPen
        );

        DeleteObject(pen);
    }

    void Graphics::text(
        const std::wstring& value,
        const Rect& rect,
        Color color,
        int size,
        bool bold,
        bool italic,
        bool underline,
        int align
    )
    {
        textSpan(value.c_str(), static_cast<int>(value.size()), rect, color,
                 size, bold, italic, underline, align);
    }

    void Graphics::textSpan(
        const wchar_t* value,
        int length,
        const Rect& rect,
        Color color,
        int size,
        bool bold,
        bool italic,
        bool underline,
        int align
    )
    {
        if (!m_dc || !value || length <= 0)
            return;

        HFONT font = cachedFont(size, bold, italic, underline);
        if (!font)
            return;

        HGDIOBJ oldFont = SelectObject(m_dc, font);
        SetTextColor(m_dc, color.rgb());
        SetBkMode(m_dc, TRANSPARENT);
        RECT r{rect.x, rect.y, rect.x + rect.w, rect.y + rect.h};
        DrawTextW(m_dc, value, length, &r,
                  align | DT_NOPREFIX | DT_SINGLELINE | DT_VCENTER);
        SelectObject(m_dc, oldFont);
    }

    SIZE Graphics::measureText(
        const std::wstring& value,
        int size,
        bool bold
    )
    {
        return measureSpan(value.c_str(), static_cast<int>(value.size()),
                           size, bold, false, false);
    }

    SIZE Graphics::measureSpan(
        const wchar_t* value,
        int length,
        int size,
        bool bold,
        bool italic,
        bool underline
    )
    {
        SIZE result{};
        if (!value || length <= 0)
            return result;

        HDC dc = m_dc;
        bool releaseDc = false;
        if (!dc && m_hwnd)
        {
            dc = GetDC(m_hwnd);
            releaseDc = true;
        }
        if (!dc)
            return result;

        HFONT font = cachedFont(size, bold, italic, underline);
        if (!font)
        {
            if (releaseDc)
                ReleaseDC(m_hwnd, dc);
            return result;
        }
        HGDIOBJ oldFont = SelectObject(dc, font);
        GetTextExtentPoint32W(dc, value, length, &result);
        SelectObject(dc, oldFont);
        if (releaseDc)
            ReleaseDC(m_hwnd, dc);
        return result;
    }

    void Graphics::setFontFamily(
        const std::wstring& family
    )
    {
        if (!family.empty() && family != m_fontFamily)
        {
            m_fontFamily = family;
            clearFontCache();
        }
    }

    void Graphics::setCursor(POINT point)
    {
        SetCursor(
            LoadCursorW(
                nullptr,
                IDC_IBEAM
            )
        );
    }

    LRESULT CALLBACK Graphics::WindowProc(
        HWND hwnd,
        UINT message,
        WPARAM wParam,
        LPARAM lParam
    )
    {
        Graphics* graphics =
            reinterpret_cast<Graphics*>(
                GetWindowLongPtrW(
                    hwnd,
                    GWLP_USERDATA
                )
            );

        if (message == WM_NCCREATE)
        {
            auto* cs =
                reinterpret_cast<CREATESTRUCTW*>(
                    lParam
                );

            graphics =
                static_cast<Graphics*>(
                    cs->lpCreateParams
                );

            SetWindowLongPtrW(
                hwnd,
                GWLP_USERDATA,
                reinterpret_cast<LONG_PTR>(
                    graphics
                )
            );
        }

        if (graphics &&
            graphics->m_owner)
        {
            auto* writer =
                static_cast<Writer*>(
                    graphics->m_owner
                );

            switch (message)
            {
                case WM_SETCURSOR:
                {
                    POINT point{};
                    GetCursorPos(&point);
                    ScreenToClient(hwnd, &point);

                    RECT clientRect{};
                    GetClientRect(hwnd, &clientRect);
                    const int pageX = std::max(24, static_cast<int>(clientRect.right - 816) / 2);
                    const int pageTop = 40 + 98 + 25 - writer->scrollOffset();
                    bool onPage =
                        point.x >= pageX &&
                        point.x <= pageX + 816 &&
                        point.y >= pageTop &&
                        point.y <= pageTop + 1056;

                    SetCursor(
                        LoadCursorW(
                            nullptr,
                            onPage ? IDC_IBEAM : IDC_ARROW
                        )
                    );

                    return TRUE;
                }

                case WM_CHAR:
                    if (wParam == VK_BACK)
                        return 0;

                    writer->onChar(
                        static_cast<wchar_t>(wParam)
                    );
                    return 0;

                case WM_KEYDOWN:
                    writer->onKeyDown(wParam);
                    return 0;

                case WM_LBUTTONDOWN:
                    SetCapture(hwnd);
                    writer->onMouseDown(
                        GET_X_LPARAM(lParam),
                        GET_Y_LPARAM(lParam)
                    );
                    return 0;

                case WM_LBUTTONDBLCLK:
                    writer->onMouseDoubleClick(
                        GET_X_LPARAM(lParam),
                        GET_Y_LPARAM(lParam)
                    );
                    return 0;

                case WM_RBUTTONDOWN:
                    writer->onMouseRightDown(
                        GET_X_LPARAM(lParam),
                        GET_Y_LPARAM(lParam)
                    );
                    return 0;

                case WM_MOUSEMOVE:
                    writer->onMouseMove(
                        GET_X_LPARAM(lParam),
                        GET_Y_LPARAM(lParam)
                    );
                    return 0;

                case WM_LBUTTONUP:
                    if (GetCapture() == hwnd)
                        ReleaseCapture();
                    writer->onMouseUp(
                        GET_X_LPARAM(lParam),
                        GET_Y_LPARAM(lParam)
                    );
                    return 0;

                case WM_MOUSEWHEEL:
                    writer->onMouseWheel(
                        GET_WHEEL_DELTA_WPARAM(wParam)
                    );
                    return 0;

                case WM_TIMER:
                    writer->onTimer(
                        static_cast<UINT_PTR>(wParam)
                    );
                    return 0;
            }
        }

        switch (message)
        {
            case WM_PAINT:
            {
                PAINTSTRUCT ps{};

                HDC dc = BeginPaint(hwnd, &ps);

                if (graphics && graphics->m_paintCallback)
                {
                    RECT client{};
                    GetClientRect(hwnd, &client);
                    if (client.right <= 0 || client.bottom <= 0)
                    {
                        EndPaint(hwnd, &ps);
                        return 0;
                    }

                    HDC buffer = CreateCompatibleDC(dc);
                    HBITMAP bitmap = CreateCompatibleBitmap(
                        dc,
                        client.right,
                        client.bottom
                    );
                    HGDIOBJ oldBitmap = SelectObject(buffer, bitmap);

                    graphics->m_paintCallback(
                        graphics->m_paintData,
                        buffer
                    );

                    BitBlt(
                        dc,
                        0,
                        0,
                        client.right,
                        client.bottom,
                        buffer,
                        0,
                        0,
                        SRCCOPY
                    );

                    SelectObject(buffer, oldBitmap);
                    DeleteObject(bitmap);
                    DeleteDC(buffer);
                }

                EndPaint(hwnd, &ps);

                return 0;
            }
            case WM_ERASEBKGND:
                return 1;

            case WM_NCDESTROY:
                SetWindowLongPtrW(
                    hwnd,
                    GWLP_USERDATA,
                    0
                );
                break;

            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;

        }

        return DefWindowProcW(
            hwnd,
            message,
            wParam,
            lParam
        );
    }
}
