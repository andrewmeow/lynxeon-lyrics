#pragma once
#include <windowsx.h>

// The editor owns the scroll range (including wrapped lines). Only the visible
// track and thumb are drawn here, from the player's current playlist artwork.
struct PlaylistScroll {
    HWND editor = nullptr, bar = nullptr;
    HBITMAP image = nullptr;
    int grab = -1, previous = -1;
    static constexpr int width = 8, thumb = 18, strip = 20, trackX = 5;

    void skin(const wchar_t* directory) {
        HBITMAP next = nullptr;
        if (directory && *directory) {
            auto path = fs::path(directory) / L"pledit.bmp";
            next = (HBITMAP)LoadImageW(nullptr, path.c_str(), IMAGE_BITMAP, 0, 0,
                                       LR_LOADFROMFILE | LR_CREATEDIBSECTION);
            BITMAP bm{};
            if (next && (!GetObjectW(next, sizeof(bm), &bm) || bm.bmWidth < 69 || bm.bmHeight < 71)) {
                DeleteObject(next);
                next = nullptr;
            }
        }
        if (!next)
            next = (HBITMAP)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(199), IMAGE_BITMAP, 0, 0,
                                       LR_CREATEDIBSECTION);
        if (image)
            DeleteObject(image);
        image = next;
        if (bar)
            InvalidateRect(bar, nullptr, FALSE);
    }
    void reset() {
        if (image)
            DeleteObject(image);
        image = nullptr;
        bar = editor = nullptr;
        grab = previous = -1;
    }
    void layout(int x, int y, int visible, int h, int right, int bottom) {
        // Keep RichEdit's native scroll metrics, but clip the system gutter.
        int full = visible + GetSystemMetrics(SM_CXVSCROLL);
        SetWindowPos(editor, nullptr, x, y, full, h, SWP_NOZORDER | SWP_NOACTIVATE);
        RECT client{};
        GetClientRect(editor, &client);
        if (client.right != visible)
            SetWindowPos(editor, nullptr, x, y, full + visible - client.right, h,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        HRGN clip = CreateRectRgn(0, 0, visible, h);
        if (clip && !SetWindowRgn(editor, clip, TRUE))
            DeleteObject(clip);
        SetWindowPos(bar, nullptr, right - strip, 0, strip, bottom, SWP_NOZORDER | SWP_NOACTIVATE);
        update(true);
    }
    struct Range {
        int maximum, pos, travel;
        int offset() const { return maximum > 0 ? MulDiv(pos, travel, maximum) : 0; }
    };
    Range range() const {
        SCROLLINFO si{};
        si.cbSize = sizeof(si);
        si.fMask = SIF_ALL;
        GetScrollInfo(editor, SB_VERT, &si);
        RECT r{};
        GetClientRect(bar, &r);
        int limit = std::max(0, si.nMax - si.nMin - std::max(0, int(si.nPage) - 1));
        return {limit, std::clamp(si.nPos - si.nMin, 0, limit), std::max(0, int(r.bottom) - thumb)};
    }
    void update(bool force = false) {
        if (!bar || !editor)
            return;
        auto y = range().offset();
        if (force || previous != y)
            InvalidateRect(bar, nullptr, FALSE);
        previous = y;
    }
    void move(int y) {
        Range s = range();
        if (!s.travel || !s.maximum)
            return;
        int target = MulDiv(std::clamp(y - grab, 0, s.travel), s.maximum, s.travel);
        POINT point{0, target};
        SendMessage(editor, EM_SETSCROLLPOS, 0, (LPARAM)&point);
        update(true);
    }
    void paint(HDC dc) {
        auto s = range();
        const int height = s.travel + thumb, offset = s.offset();
        if (image) {
            HDC source = CreateCompatibleDC(dc);
            auto before = SelectObject(source, image);
            for (int y = 0; y < height; y += 29)
                BitBlt(dc, 0, y, strip, std::min(height - y, 29), source, 31, 42, SRCCOPY);
            BitBlt(dc, trackX, offset, width, thumb, source, grab >= 0 ? 61 : 52, 53, SRCCOPY);
            SelectObject(source, before);
            DeleteDC(source);
        } else {
            RECT rail{0, 0, strip, height}, knob{trackX, offset, trackX + width, offset + thumb};
            FillRect(dc, &rail, GetSysColorBrush(COLOR_3DDKSHADOW));
            DrawEdge(dc, &knob, grab >= 0 ? EDGE_SUNKEN : EDGE_RAISED, BF_RECT | BF_MIDDLE);
        }
    }
    static LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
        auto& self = *reinterpret_cast<PlaylistScroll*>(data);
        switch (msg) {
        case WM_ERASEBKGND:
            return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(w, &ps);
            self.paint(dc);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_PRINTCLIENT:
            self.paint((HDC)wp);
            return 0;
        case WM_LBUTTONDBLCLK:
        case WM_LBUTTONDOWN: {
            int y = GET_Y_LPARAM(lp), dy = y - self.range().offset();
            self.grab = (dy >= 0 && dy < thumb) ? dy : thumb / 2;
            SetCapture(w);
            self.move(y);
            self.update(true);
            return 0;
        }
        case WM_MOUSEMOVE:
            if (self.grab >= 0)
                self.move(GET_Y_LPARAM(lp));
            return 0;
        case WM_LBUTTONUP:
            if (self.grab >= 0) {
                self.move(GET_Y_LPARAM(lp));
                ReleaseCapture();
            }
            return 0;
        case WM_CANCELMODE:
            if (GetCapture() == w)
                ReleaseCapture();
            return 0;
        case WM_CAPTURECHANGED:
            self.grab = -1;
            self.update(true);
            return 0;
        case WM_MOUSEWHEEL:
            return SendMessage(self.editor, msg, wp, lp);
        case WM_NCDESTROY:
            RemoveWindowSubclass(w, proc, id);
            self.bar = nullptr;
            break;
        }
        return DefSubclassProc(w, msg, wp, lp);
    }
    bool attach(HWND body, HWND rail, const wchar_t* directory) {
        editor = body;
        bar = rail;
        skin(directory);
        return SetWindowSubclass(bar, proc, 1, (DWORD_PTR)this) != FALSE;
    }
};
