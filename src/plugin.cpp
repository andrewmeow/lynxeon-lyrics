#include "network.hpp"
#include <commctrl.h>
#include <commdlg.h>
#include <richedit.h>
using namespace ly;
#include "playlist_scroll.hpp"
#include "lettering.hpp"

// Winamp 5 General Purpose plug-in ABI. Only the public IPC interface is used.
struct Plugin {
    int version;
    const char* description;
    int(__cdecl* init)();
    void(__cdecl* config)();
    void(__cdecl* quit)();
    HWND player;
    HINSTANCE module;
};
struct Frame {
    HWND hwnd;
    int flags;
    RECT rect;
    void* data;
    INT_PTR internal[64];
};
struct Tag {
    const wchar_t* file;
    const wchar_t* field;
    wchar_t* value;
    size_t capacity;
};
static_assert(sizeof(Frame) == 284 && sizeof(Plugin) == 28, "Build for x86 Winamp");
extern Plugin plugin;
static LRESULT ipc(int code, WPARAM arg = 0) {
    return SendMessage(plugin.player, WM_USER, arg, code);
}
static W copyString(LRESULT p) {
    return p > 65535 || p < -1 ? W(reinterpret_cast<LPCWSTR>(p)) : W();
}
static W tag(const W& path, const wchar_t* name) {
    wchar_t buffer[512] = {};
    Tag t{path.c_str(), name, buffer, 512};
    ipc(3026, reinterpret_cast<WPARAM>(&t));
    buffer[511] = 0;
    return clean(buffer);
}
static W text(HWND w) {
    W v(GetWindowTextLength(w) + 1, 0);
    v.resize(GetWindowText(w, v.data(), int(v.size())));
    return trim(v);
}
static void set(HWND w, const W& s) {
    SetWindowText(w, s.c_str());
}
static Frame frame{};
static HMODULE editModule;
static HMENU menu;
static UINT command;
static UINT restoreMessage;
static fs::path dataDir, ini;
static constexpr wchar_t panelClass[] = L"Lynxeon.Lyrics.Panel.1";
static int setting(const wchar_t* key, int fallback) {
    return int(GetPrivateProfileInt(L"Lyrics", key, fallback, ini.c_str()));
}
static void persist(const wchar_t* key, int value) {
    WritePrivateProfileString(L"Lyrics", key, std::to_wstring(value).c_str(), ini.c_str());
}
static RECT placement() {
    RECT main{}, stack{}, work{};
    GetWindowRect(plugin.player, &main);
    stack = main;
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < 2; ++i) {
            HWND panel = (HWND)ipc(260, i);
            RECT r, hit, around = stack;
            InflateRect(&around, 1, 1);
            if (IsWindowVisible(panel) && GetWindowRect(panel, &r) && IntersectRect(&hit, &around, &r))
                UnionRect(&stack, &stack, &r);
        }
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfo(MonitorFromWindow(plugin.player, MONITOR_DEFAULTTONEAREST), &info);
    work = info.rcWork;
    LONG w = std::clamp(setting(L"Width", 350), 275, 4096);
    LONG h = std::clamp(setting(L"Height", std::max(348L, stack.bottom - stack.top)), 261, 4096);
    LONG x = stack.right + w <= work.right ? stack.right : stack.left - w;
    LONG y = stack.top;
    if (x < work.left) {
        x = main.left;
        y = stack.bottom + h <= work.bottom ? stack.bottom : stack.top - h;
    }
    LONG sx = setting(L"X", x), sy = setting(L"Y", y);
    POINT corner{sx, sy};
    auto monitor = MonitorFromPoint(corner, MONITOR_DEFAULTTONULL);
    if (monitor && GetMonitorInfo(monitor, &info)) {
        x = sx;
        y = sy;
        work = info.rcWork;
    }
    w = std::min(w, work.right - work.left);
    h = std::min(h, work.bottom - work.top);
    x = std::clamp(x, work.left, work.right - w);
    y = std::clamp(y, work.top, work.bottom - h);
    return {x, y, x + w, y + h};
}
enum Id {
    Heading = 101,
    Artist,
    Title,
    Find,
    Variants,
    Body,
    Status,
    Search,
    File,
    Follow,
    Earlier,
    Reset,
    Later,
    CacheToggle,
    ScrollRail
};
static COLORREF parseColor(const W& file, const wchar_t* key, COLORREF def) {
    if (file.empty())
        return def;
    wchar_t buf[32] = {};
    GetPrivateProfileString(L"Text", key, L"", buf, 32, file.c_str());
    const wchar_t* s = buf + (*buf == L'#');
    if (wcslen(s) != 6 || wcsspn(s, L"0123456789ABCDEFabcdef") != 6)
        return def;
    auto c = wcstoul(s, nullptr, 16);
    return RGB(c >> 16, c >> 8, c);
}
struct Panel {
    HWND hwnd = nullptr;
    HWND tips = nullptr;
    HWND item(int id) const { return GetDlgItem(hwnd, id); }
    HBRUSH bg = nullptr;
    HFONT uiFont = nullptr, titleFont = nullptr;
    COLORREF normal = RGB(0, 255, 0), highlight = RGB(255, 255, 255), background = RGB(0, 0, 0);
    int size = 12, active = -1, wheel = 0, scrollWheel = 0;
    bool follow = true, expanded = false, updating = false, dialog = false, first = true;
    Query source, lastQuery;
    Record rec;
    std::shared_ptr<Work> job;
    ULONGLONG due = 0;
    fs::path cache;
    bool cacheEnabled = false, english = true;
    PlaylistScroll scroll;
    W lastFile;
    std::vector<Hit> hits;
    std::vector<Line> lines;
    std::vector<CHARRANGE> ranges;
    void stop() {
        due = 0;
        if (job)
            job->cancelled = true;
        job.reset();
    }
    Message currentStatus;
    bool defaultHeading = true;
    LPCWSTR tr(LPCWSTR en, LPCWSTR ru) const { return english ? en : ru; }
    LPCWSTR title() const { return tr(L"Lyrics", L"Текст песни"); }
    LPCWSTR menuTitle() const { return tr(L"Lyrics\tCtrl+Alt+L", L"Текст песни\tCtrl+Alt+L"); }
    void status(Message message) {
        currentStatus = std::move(message);
        set(item(Status), currentStatus.get(english));
    }
    bool instrumental() const {
        // Prior versions cached this placeholder for instrumental LRCLIB entries.
        return rec.id > 0 && rec.text == L"Инструментальная композиция";
    }
    LPCWSTR hint(int id) const {
        if (lines.empty() && (id == Earlier || id == Reset || id == Later))
            return tr(L"Timed lyrics are required to adjust highlighting",
                      L"Для настройки подсветки нужен текст с метками времени");
        switch (id) {
        case Earlier:
            return tr(L"Decrease the highlight delay by 0.5 s", L"Уменьшить задержку подсветки на 0,5 с");
        case Later:
            return tr(L"Increase the highlight delay by 0.5 s", L"Увеличить задержку подсветки на 0,5 с");
        case Reset:
            return tr(L"Reset the highlight delay", L"Сбросить задержку подсветки");
        case Search:
            return expanded
                       ? tr(L"Hide the search fields and versions", L"Скрыть поля поиска и список версий")
                       : tr(L"Edit the artist, title or song version",
                            L"Изменить исполнителя, название или версию песни");
        case Find:
            return tr(L"Search LRCLIB by artist and title",
                      L"Найти текст на LRCLIB по исполнителю и названию");
        case File:
            return tr(L"Open lyrics from a TXT or LRC file", L"Открыть текст песни из файла TXT или LRC");
        case Follow:
            return follow ? tr(L"Turn off auto-scroll and line highlighting",
                               L"Отключить автопрокрутку и подсветку строк")
                          : tr(L"Scroll and highlight lines in time with the music",
                               L"Включить автопрокрутку и подсветку в такт песне");
        case CacheToggle:
            return cacheEnabled ? tr(L"Turn off caching and keep existing files",
                                     L"Отключить кэш. Старые файлы останутся на диске")
                                : tr(L"Save lyrics locally for offline use",
                                     L"Сохранять тексты на диске для чтения без интернета");
        case Variants:
            return tr(L"Choose another recording of this song", L"Выбрать другую запись этой песни");
        default:
            return L"";
        }
    }
    void sizeHintAreas(bool add) {
        // Disabled buttons pass mouse events to their parent.
        if (!tips)
            return;
        for (int id : {Earlier, Reset, Later}) {
            TOOLINFOW t{};
            t.cbSize = sizeof(t);
            t.hwnd = hwnd;
            t.uId = id;
            t.uFlags = TTF_SUBCLASS;
            t.lpszText = LPSTR_TEXTCALLBACKW;
            GetWindowRect(item(id), &t.rect);
            MapWindowPoints(nullptr, hwnd, (POINT*)&t.rect, 2);
            SendMessageW(tips, add ? TTM_ADDTOOLW : TTM_NEWTOOLRECTW, 0, (LPARAM)&t);
        }
    }
    void createHints() {
        tips = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW, nullptr,
                               WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, hwnd, nullptr,
                               plugin.module, nullptr);
        if (!tips)
            return;
        SendMessage(tips, TTM_SETMAXTIPWIDTH, 0, 340);
        SendMessage(tips, TTM_SETDELAYTIME, TTDT_INITIAL, 450);
        SendMessage(tips, TTM_SETDELAYTIME, TTDT_RESHOW, 100);
        for (int id : {Earlier, Reset, Later, Search, Find, File, Follow, CacheToggle, Variants}) {
            TOOLINFOW t{};
            t.cbSize = sizeof(t);
            t.hwnd = hwnd;
            t.uId = (UINT_PTR)item(id);
            t.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
            t.lpszText = LPSTR_TEXTCALLBACKW;
            SendMessageW(tips, TTM_ADDTOOLW, 0, (LPARAM)&t);
        }
        sizeHintAreas(true);
    }
    void place(int id, int x, int y, int w, int h) {
        SetWindowPos(item(id), nullptr, x, y, std::max(1, w), std::max(1, h), SWP_NOZORDER | SWP_NOACTIVATE);
    }
    static constexpr int gap = 3, height = 20, padding = 5, footer = 2 * (padding + height) + gap;
    void paintBackground(HDC dc) {
        RECT area{};
        GetClientRect(hwnd, &area);
        area.bottom -= footer;
        FillRect(dc, &area, bg);
        RECT band{0, area.bottom, area.right, area.bottom + footer};
        BITMAP bm{};
        if (scroll.image && GetObject(scroll.image, sizeof(bm), &bm) && bm.bmWidth >= 204) {
            // Tile the blank playlist footer, leaving its bottom border to the host.
            HDC src = CreateCompatibleDC(dc);
            auto old = SelectObject(src, scroll.image);
            for (int x = 0; x < band.right; x += 25) {
                int n = std::min(25, int(band.right) - x);
                BitBlt(dc, x, band.top, n, 1, src, 179, 0, SRCCOPY);
                StretchBlt(dc, x, band.top + 1, n, footer - 1, src, 179, 1, n, 30, SRCCOPY);
            }
            SelectObject(src, old);
            DeleteDC(src);
        } else {
            SetDCBrushColor(dc, RGB(56, 56, 88));
            FillRect(dc, &band, (HBRUSH)GetStockObject(DC_BRUSH));
            DrawEdge(dc, &band, BDR_RAISEDINNER, BF_TOP);
        }
    }
    void layout() {
        RECT r{};
        GetClientRect(hwnd, &r);
        // Expose the frame's native resize corner below the playlist strip.
        const int end = r.bottom - footer;
        HRGN clip = CreateRectRgn(0, 0, r.right, r.bottom);
        HRGN corner = CreateRectRgn(r.right - 8, end, r.right, r.bottom);
        CombineRgn(clip, clip, corner, RGN_DIFF);
        DeleteObject(corner);
        if (!SetWindowRgn(hwnd, clip, TRUE))
            DeleteObject(clip);
        const int w = r.right - PlaylistScroll::strip - 6, b = r.bottom;
        place(Heading, 4, 0, w, 21);
        for (int id : {Artist, Title, Find, Variants})
            ShowWindow(item(id), expanded ? SW_SHOWNA : SW_HIDE);
        if (expanded) {
            place(Artist, 4, 23, w - 64, 21);
            place(Title, 4, 47, w - 64, 21);
            place(Find, w - 57, 23, 61, 45);
            place(Variants, 4, 71, w, 220);
            SendMessage(item(Variants), CB_SETDROPPEDWIDTH, 480, 0);
        }
        int y = expanded ? 96 : 23;
        scroll.layout(4, y, w, std::max(18, end - 20 - y), r.right, end);
        place(Status, 4, end - 18, w, 18);
        // Both rows share four columns. Reset spans the two middle cells.
        constexpr int left = 4;
        const int buttonWidth = r.right - 8 - 2 * left;
        const int col = (buttonWidth - 3 * gap) / 4;
        // Reserve space for the longer toggle labels in narrow panels.
        const int searchWidth = col - std::clamp(63 - col, 0, 7);
        const int fileWidth = col - std::clamp(68 - col, 0, 10);
        const int cacheWidth = 2 * col - searchWidth;
        const int fileX = left + searchWidth + gap;
        const int followX = fileX + fileWidth + gap;
        const int cacheX = left + buttonWidth - cacheWidth;
        const int top = end + padding, bottom = b - padding - height;
        place(Earlier, left, top, searchWidth, height);
        place(Reset, fileX, top, cacheX - fileX - gap, height);
        place(Later, cacheX, top, cacheWidth, height);
        place(Search, left, bottom, searchWidth, height);
        place(File, fileX, bottom, fileWidth, height);
        place(Follow, followX, bottom, cacheX - followX - gap, height);
        place(CacheToggle, cacheX, bottom, cacheWidth, height);
        sizeHintAreas(false);
        InvalidateRect(hwnd, nullptr, TRUE);
    }
    void searchCaption() {
        set(item(Search), english ? (expanded ? L"HIDE" : L"SEARCH") : (expanded ? L"СКРЫТЬ" : L"ПОИСК"));
    }
    void toggleCaptions() {
        set(item(Follow),
            english ? (follow ? L"AUTO ON" : L"AUTO OFF") : (follow ? L"АВТО ВКЛ" : L"АВТО ВЫКЛ"));
        set(item(CacheToggle), english ? (cacheEnabled ? L"CACHE ON" : L"CACHE OFF")
                                       : (cacheEnabled ? L"КЭШ ВКЛ" : L"КЭШ ВЫКЛ"));
    }
    void captions() {
        if (tips)
            SendMessage(tips, TTM_POP, 0, 0);
        SetWindowText(frame.hwnd, title());
        InvalidateRect(frame.hwnd, nullptr, FALSE);
        if (IsMenu(menu)) {
            MENUITEMINFO info{};
            info.cbSize = sizeof(info);
            info.fMask = MIIM_STRING;
            info.dwTypeData = const_cast<LPWSTR>(menuTitle());
            SetMenuItemInfo(menu, command, FALSE, &info);
        }
        if (defaultHeading)
            set(item(Heading), title());
        set(item(Status), currentStatus.get(english));
        set(item(ScrollRail), tr(L"Scroll", L"Прокрутка"));
        SendMessage(item(Artist), EM_SETCUEBANNER, TRUE, (LPARAM)tr(L"Artist", L"Исполнитель"));
        SendMessage(item(Title), EM_SETCUEBANNER, TRUE, (LPARAM)tr(L"Title", L"Название"));
        if (instrumental())
            display();
        set(item(Find), english ? L"FIND" : L"НАЙТИ");
        set(item(File), english ? L"FILE" : L"ФАЙЛ");
        searchCaption();
        toggleCaptions();
        updateDelay();
    }
    void clearCache() {
        dialog = true;
        int answer = MessageBox(frame.hwnd,
                                tr(L"Delete automatically downloaded lyrics and their timing adjustments? "
                                   L"Manually selected lyrics and local files will be kept.",
                                   L"Удалить автоматически загруженные тексты и их поправки времени? "
                                   L"Выбранные вручную версии и локальные файлы останутся."),
                                title(), MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
        dialog = false;
        if (answer != IDYES || !hwnd)
            return;
        try {
            W n = std::to_wstring(clearAutomaticCache(dataDir / L"cache"));
            status({L"Cache entries removed: " + n, L"Удалено из кэша: " + n});
        } catch (...) {
            status({L"Could not clear the entire cache", L"Не удалось полностью очистить кэш"});
        }
    }
    bool languageMenu(HWND target, LPARAM pos) {
        int id = GetDlgCtrlID(target);
        if (target != hwnd && id != Find && (id < Search || id > CacheToggle))
            return false;
        POINT pt{GET_X_LPARAM(pos), GET_Y_LPARAM(pos)};
        RECT r{};
        GetWindowRect(target, &r);
        if (pos == -1)
            pt = {(r.left + r.right) / 2, r.bottom};
        else if (target == hwnd && pt.y < r.bottom - footer)
            return false;
        HMENU popup = CreatePopupMenu();
        if (!popup)
            return false;
        AppendMenu(popup, MF_STRING, 1, L"English");
        AppendMenu(popup, MF_STRING, 2, L"Русский");
        CheckMenuRadioItem(popup, 1, 2, english ? 1 : 2, MF_BYCOMMAND);
        if (id == CacheToggle) {
            AppendMenu(popup, MF_SEPARATOR, 0, nullptr);
            AppendMenu(popup, MF_STRING, 3, tr(L"Clear automatic cache…", L"Очистить автокэш…"));
        }
        int choice = TrackPopupMenu(popup, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0,
                                    hwnd, nullptr);
        DestroyMenu(popup);
        if (choice == 3 && IsWindow(hwnd)) {
            clearCache();
            return true;
        }
        if ((choice == 1 || choice == 2) && IsWindow(hwnd)) {
            english = choice == 1;
            captions();
            if (!WritePrivateProfileString(L"Lyrics", L"EnglishButtons", english ? L"1" : L"0", ini.c_str()))
                status({L"Could not save the language", L"Не удалось сохранить язык"});
        }
        return true;
    }
    void showSearch(bool show) {
        expanded = show;
        searchCaption();
        layout();
    }
    void updateDelay() {
        wchar_t value[32];
        swprintf_s(value, L"%+.1f", rec.delay / 1000.);
        W label = rec.delay ? value : L"0.0";
        std::replace(label.begin(), label.end(), english ? L',' : L'.', english ? L'.' : L',');
        set(item(Reset), label + (english ? L" S" : L" с"));
        for (int id : {Earlier, Later, Reset})
            EnableWindow(item(id), !lines.empty());
    }
    void format(int index, COLORREF color) {
        if (index < 0 || size_t(index) >= ranges.size())
            return;
        auto body = item(Body);
        SendMessage(body, EM_EXSETSEL, 0, (LPARAM)&ranges[index]);
        CHARFORMAT2W cf{};
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_COLOR;
        cf.crTextColor = color;
        SendMessage(body, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    }
    void sync() {
        if (!follow || lines.empty() || scroll.grab >= 0)
            return;
        int ms = int(ipc(105));
        int next = ms < 0 ? -1 : activeLine(lines, ms, rec.delay);
        if (next == active)
            return;
        auto body = item(Body);
        CHARRANGE old{};
        SendMessage(body, EM_EXGETSEL, 0, (LPARAM)&old);
        if (old.cpMin != old.cpMax)
            return;
        SendMessage(body, WM_SETREDRAW, FALSE, 0);
        format(active, normal);
        active = next;
        format(next, highlight);
        LONG pos = next >= 0 ? ranges[next].cpMin : 0;
        CHARRANGE caret{pos, pos};
        SendMessage(body, EM_EXSETSEL, 0, (LPARAM)&caret);
        int target = int(SendMessage(body, EM_EXLINEFROMCHAR, 0, pos));
        int top = int(SendMessage(body, EM_GETFIRSTVISIBLELINE, 0, 0));
        RECT rect{};
        GetClientRect(body, &rect);
        int before = std::max(1, int(rect.bottom) / (size * 4));
        SendMessage(body, EM_LINESCROLL, 0, target - before - top);
        SendMessage(body, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(body, nullptr, FALSE);
    }
    void zoom(int delta) {
        size = std::clamp(size + delta, 8, 32);
        persist(L"FontPt", size);
        auto body = item(Body);
        CHARFORMAT2W cf{};
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_SIZE;
        cf.yHeight = size * 20;
        SendMessage(body, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&cf);
        if (active >= 0)
            format(active, normal);
        SendMessage(body, EM_SETSEL, 0, 0);
        active = -1;
        sync();
    }
    void display() {
        lines = timed(rec.text);
        ranges.clear();
        active = -1;
        W contents;
        if (lines.empty())
            contents = instrumental() ? tr(L"Instrumental", L"Инструментальная композиция") : rec.text;
        else
            for (auto& line : lines) {
                if (!ranges.empty())
                    contents += L'\r';
                LONG begin = LONG(contents.size());
                contents += line.text;
                ranges.push_back({begin, LONG(contents.size())});
            }
        auto body = item(Body);
        set(body, contents);
        CHARFORMAT2W cf{};
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_COLOR | CFM_SIZE | CFM_FACE;
        wcscpy_s(cf.szFaceName, L"Segoe UI");
        cf.crTextColor = normal;
        cf.yHeight = size * 20;
        SendMessage(body, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&cf);
        SendMessage(body, EM_SETSEL, 0, 0);
        SendMessage(body, WM_VSCROLL, SB_TOP, 0);
        updateDelay();
        sync();
    }
    void fill(const Query& q) {
        set(item(Artist), q.artist);
        set(item(Title), q.title);
        defaultHeading = q.title.empty();
        set(item(Heading), defaultHeading     ? title()
                           : q.artist.empty() ? q.title
                                              : q.artist + L" — " + q.title);
    }
    void storeRecord() {
        if (cacheEnabled && !cache.empty() && !rec.text.empty() && !save(cache, rec))
            status(Message{L"Could not save lyrics to cache", L"Не удалось сохранить кэш"});
    }
    void request(Query q, bool manual, int64_t id = 0) {
        stop();
        if (q.title.empty()) {
            status(Message{L"Enter a song title", L"Введи название песни"});
            return;
        }
        job = std::make_shared<Work>();
        job->q = q;
        job->manual = manual;
        job->selected = id;
        job->seconds = int(ipc(105, 1));
        if (!id) {
            lastQuery = q;
            hits.clear();
            SendMessage(item(Variants), CB_RESETCONTENT, 0, 0);
        }
        status(id ? Message{L"Loading version…", L"Загружаю версию…"}
                  : Message{L"Searching LRCLIB…", L"Ищу текст в LRCLIB…"});
        if (!start(job)) {
            job.reset();
            status(Message{L"Could not start the search", L"Не удалось запустить поиск"});
        }
    }
    void finish() {
        auto result = std::move(job);
        if (!result->hits.empty()) {
            hits = std::move(result->hits);
            for (auto& h : hits)
                SendMessage(item(Variants), CB_ADDSTRING, 0, (LPARAM)h.name.c_str());
            SendMessage(item(Variants), CB_SETCURSEL, 0, 0);
        }
        if (!result->error.empty()) {
            status(result->error);
            showSearch(true);
            return;
        }
        rec = {result->q, std::move(result->text), result->selected,
               result->selected == rec.id ? rec.delay : 0, result->manual};
        fill(rec.q);
        display();
        showSearch(false);
        status(result->simplified ? Message{L"LRCLIB · simplified search", L"LRCLIB · упрощённый поиск"}
               : lines.empty() ? Message{L"LRCLIB · plain lyrics", L"LRCLIB · без синхронизации"}
                               : Message{L"LRCLIB · synced lyrics", L"LRCLIB · синхронный текст"});
        storeRecord();
    }
    void refresh() {
        WPARAM idx = ipc(125);
        W path = copyString(ipc(214, idx));
        if (first || lastFile != path) {
            first = false;
            lastFile = path;
            stop();
            rec = {};
            cache.clear();
            source = {};
            hits.clear();
            SendMessage(item(Variants), CB_RESETCONTENT, 0, 0);
            bool local = !path.empty() && path.find(L"://") == W::npos;
            if (local) {
                W hash = keyFor(path);
                if (!hash.empty() && !dataDir.empty())
                    cache = dataDir / L"cache" / (hash + L".json");
                if (cacheEnabled && load(cache, rec)) {
                    fill(rec.q);
                    display();
                    showSearch(false);
                    status(rec.manual ? Message{L"Cache · your selection", L"Кэш · твой выбор"}
                                      : Message{L"Cache · LRCLIB", L"Кэш · LRCLIB"});
                    return;
                }
                source = {tag(path, L"artist"), tag(path, L"title")};
                if (source.artist.empty() || source.title.empty()) {
                    W caption = clean(copyString(ipc(213, idx)));
                    if (caption.find_first_of(L"\\/") == W::npos) {
                        auto pair = split(caption);
                        if (source.artist.empty())
                            source.artist = pair.artist;
                        if (source.title.empty())
                            source.title = pair.title;
                    }
                }
            }
            fill(source);
            display();
            if (source.artist.empty() || source.title.empty()) {
                showSearch(true);
                status(Message{L"Enter the artist and title", L"Укажи исполнителя и название"});
            } else {
                showSearch(false);
                status(Message{L"Search · LRCLIB", L"Поиск · LRCLIB"});
                due = GetTickCount64() + 600;
            }
        }
        if (due && GetTickCount64() >= due)
            request(source, false);
        if (job && job->ready.load())
            finish();
        sync();
    }
    void openFile() {
        wchar_t file[32768] = {};
        OPENFILENAME dlg{};
        dlg.lStructSize = sizeof(dlg);
        dlg.hwndOwner = frame.hwnd;
        dlg.lpstrFile = file;
        dlg.nMaxFile = 32768;
        dlg.lpstrTitle = tr(L"Open lyrics", L"Открыть текст песни");
        dlg.lpstrFilter = tr(L"Lyrics\0*.txt;*.lrc\0\0", L"Текст песни\0*.txt;*.lrc\0\0");
        dlg.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
        dialog = true;
        BOOL ok = GetOpenFileName(&dlg);
        dialog = false;
        if (!ok)
            return;
        W data = decode(readSmall(file, 500000));
        if (trim(data).empty()) {
            status(Message{L"Choose a text file up to 500 KB", L"Нужен текстовый файл до 500 КБ"});
            return;
        }
        if (lastFile != copyString(ipc(214, WPARAM(ipc(125))))) {
            refresh();
            status(
                Message{L"Track changed. Choose the file again.", L"Сменилась песня. Выбери файл ещё раз."});
            return;
        }
        stop();
        rec = {{text(item(Artist)), text(item(Title))}, std::move(data), 0, 0, true};
        auto name = fs::path(file).filename().wstring();
        display();
        showSearch(false);
        status({name, name});
        storeRecord();
    }
    void action(int id, int event) {
        switch (id) {
        case CacheToggle:
            if (!WritePrivateProfileString(L"Lyrics", L"CacheEnabled", cacheEnabled ? L"0" : L"1",
                                           ini.c_str())) {
                status(Message{L"Could not save the setting", L"Не удалось сохранить настройку"});
                break;
            }
            cacheEnabled = !cacheEnabled;
            toggleCaptions();
            status(cacheEnabled
                       ? Message{L"Cache on", L"Кэш включён"}
                       : Message{L"Cache off · existing files kept", L"Кэш выкл · файлы не удалены"});
            if (cacheEnabled)
                storeRecord();
            break;
        case Search:
            showSearch(!expanded);
            if (expanded)
                SetFocus(item(Artist));
            break;
        case Find:
            request({text(item(Artist)), text(item(Title))}, true);
            break;
        case File:
            openFile();
            break;
        case Variants:
            if (event == CBN_SELCHANGE) {
                size_t index = SendMessage(item(Variants), CB_GETCURSEL, 0, 0);
                if (index < hits.size())
                    request(lastQuery, true, hits[index].id);
            }
            break;
        case Follow:
            follow = !follow;
            persist(L"Follow", follow);
            toggleCaptions();
            if (active >= 0) {
                format(active, normal);
                SendMessage(item(Body), EM_SETSEL, 0, 0);
                active = -1;
            }
            sync();
            break;
        case Earlier:
        case Later:
        case Reset:
            rec.delay = id == Reset ? 0 : std::clamp(rec.delay + (id == Later ? 500 : -500), -60000, 60000);
            updateDelay();
            sync();
            storeRecord();
            break;
        }
    }
    void draw(const DRAWITEMSTRUCT& d) {
        bool pressed = (d.itemState & ODS_SELECTED) != 0;
        bool on = (d.CtlID == Follow && follow) || (d.CtlID == Search && expanded) ||
                  (d.CtlID == CacheToggle && cacheEnabled);
        auto dc = d.hDC;
        RECT box = d.rcItem;
        const bool down = pressed || on;
        auto layer = [&](COLORREF color) {
            SetDCBrushColor(dc, color);
            FillRect(dc, &box, (HBRUSH)GetStockObject(DC_BRUSH));
        };
        layer(RGB(22, 22, 34));
        InflateRect(&box, -1, -1);
        layer(down ? RGB(121, 130, 150) : RGB(70, 80, 93));
        --box.right;
        --box.bottom;
        layer(down ? RGB(22, 26, 38) : RGB(237, 255, 255));
        ++box.left;
        ++box.top;
        layer(on ? RGB(37, 40, 58) : pressed ? RGB(155, 169, 184) : RGB(191, 205, 211));
        SetTextColor(dc, (d.itemState & ODS_DISABLED) ? RGB(94, 103, 116)
                         : on                         ? RGB(0, 255, 0)
                                                      : RGB(18, 27, 43));
        box = d.rcItem;
        if (pressed)
            OffsetRect(&box, 1, 1);
        SetBkMode(dc, TRANSPARENT);
        W label = text(d.hwndItem);
        if (!lettering::draw(dc, box, label))
            DrawText(dc, label.c_str(), -1, &box, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (d.itemState & ODS_FOCUS) {
            InflateRect(&box, -3, -3);
            DrawFocusRect(dc, &box);
        }
    }
    static LRESULT CALLBACK input(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
        auto self = reinterpret_cast<Panel*>(data);
        if (msg == WM_KEYDOWN && wp == VK_RETURN && (id == Artist || id == Title)) {
            PostMessage(self->hwnd, WM_COMMAND, Find, 0);
            return 0;
        }
        if (msg == WM_CHAR && wp == VK_RETURN)
            return 0;
        if (msg == WM_MOUSEWHEEL && (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL)) {
            self->wheel += GET_WHEEL_DELTA_WPARAM(wp);
            if (abs(self->wheel) >= 120) {
                self->zoom(self->wheel / 120);
                self->wheel %= 120;
            }
            return 0;
        }
        if (id == Body && msg == WM_MOUSEWHEEL) {
            self->scrollWheel += GET_WHEEL_DELTA_WPARAM(wp);
            int steps = self->scrollWheel / WHEEL_DELTA;
            self->scrollWheel %= WHEEL_DELTA;
            UINT count = 3;
            SystemParametersInfo(SPI_GETWHEELSCROLLLINES, 0, &count, 0);
            if (count == WHEEL_PAGESCROLL) {
                for (int i = 0; i < abs(steps); ++i)
                    SendMessage(w, WM_VSCROLL, steps > 0 ? SB_PAGEUP : SB_PAGEDOWN, 0);
            } else if (steps && count) {
                SendMessage(w, EM_LINESCROLL, 0, -steps * int(std::min(count, 1000u)));
            }
            return 0;
        }
        if (msg == WM_NCDESTROY)
            RemoveWindowSubclass(w, input, id);
        if (id == Body && (msg == WM_MOUSEWHEEL || msg == WM_VSCROLL || msg == WM_KEYDOWN ||
                           msg == EM_LINESCROLL || msg == EM_SETSCROLLPOS || msg == EM_SETCHARFORMAT)) {
            auto ret = DefSubclassProc(w, msg, wp, lp);
            self->scroll.update();
            return ret;
        }
        return DefSubclassProc(w, msg, wp, lp);
    }
    bool create(HWND h) {
        hwnd = h;
        first = true;
        expanded = false;
        updating = false;
        dialog = false;
        wheel = scrollWheel = 0;
        size = std::clamp(setting(L"FontPt", 12), 8, 32);
        follow = setting(L"Follow", 1) != 0;
        std::error_code ec;
        cacheEnabled = setting(L"CacheEnabled", fs::is_directory(dataDir / L"cache", ec) ? 1 : 0) != 0;
        wchar_t dir[MAX_PATH] = {};
        ipc(1201, (WPARAM)dir);
        W skin = *dir ? W(dir) + L"\\pledit.txt" : W();
        normal = parseColor(skin, L"Normal", RGB(0, 255, 0));
        background = parseColor(skin, L"NormalBG", RGB(0, 0, 0));
        highlight = COLORREF(ipc(503, 4));
        if (highlight == background || highlight == normal)
            highlight = background == 0 ? RGB(255, 255, 255) : RGB(250, 160, 50);
        bg = CreateSolidBrush(background);
        uiFont = CreateFont(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                            L"Tahoma");
        titleFont = CreateFont(-13, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                               L"Segoe UI");
        auto add = [&](int id, LPCWSTR type, LPCWSTR label, DWORD style) {
            HWND c = CreateWindowEx(0, type, label, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, h,
                                    (HMENU)(INT_PTR)id, plugin.module, nullptr);
            if (!c)
                throw std::runtime_error("control");
            SendMessage(c, WM_SETFONT, (WPARAM)(id == Heading ? titleFont : uiFont), FALSE);
            if (id == Artist || id == Title || id == Body)
                SetWindowSubclass(c, input, id, (DWORD_PTR)this);
            return c;
        };
        add(Heading, L"STATIC", title(), SS_CENTERIMAGE | SS_ENDELLIPSIS | SS_NOPREFIX);
        add(Status, L"STATIC", L"", SS_CENTERIMAGE | SS_ENDELLIPSIS | SS_NOPREFIX);
        for (int id : {Artist, Title}) {
            HWND c = add(id, L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL);
            SendMessage(c, EM_SETLIMITTEXT, 512, 0);
        }
        add(Variants, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL);
        auto body =
            add(Body, MSFTEDIT_CLASS, L"",
                ES_READONLY | ES_MULTILINE | ES_AUTOVSCROLL | ES_DISABLENOSCROLL | WS_VSCROLL | WS_TABSTOP);
        auto rail = add(ScrollRail, L"STATIC", L"", SS_NOTIFY);
        if (!scroll.attach(body, rail, dir))
            return false;
        SendMessage(body, EM_EXLIMITTEXT, 0, 2000000);
        SendMessage(body, EM_SETBKGNDCOLOR, 0, background);
        auto button = [&](int id, LPCWSTR label) { add(id, L"BUTTON", label, BS_OWNERDRAW | WS_TABSTOP); };
        defaultHeading = true;
        currentStatus = {};
        for (int id : {Find, Search, File, Follow, CacheToggle, Reset})
            button(id, L"");
        button(Earlier, L"−");
        button(Later, L"+");
        captions();
        layout();
        createHints();
        return SetTimer(h, 1, 200, nullptr) != 0;
    }
    void close() {
        KillTimer(hwnd, 1);
        stop();
        scroll.reset();
        DeleteObject(bg);
        DeleteObject(uiFont);
        DeleteObject(titleFont);
        hwnd = nullptr;
        bg = nullptr;
        uiFont = titleFont = nullptr;
        lines.clear();
        ranges.clear();
        hits.clear();
        rec = {};
        cache.clear();
        lastFile.clear();
    }
};
static Panel ui;
static LRESULT CALLBACK childProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    try {
        switch (msg) {
        case WM_CREATE:
            return ui.create(h) ? 0 : -1;
        case WM_CONTEXTMENU:
            if (ui.languageMenu((HWND)wp, lp))
                return 0;
            break;
        case WM_NOTIFYFORMAT:
            return NFR_UNICODE;
        case WM_NOTIFY: {
            auto hdr = reinterpret_cast<NMHDR*>(lp);
            if (hdr && hdr->hwndFrom == ui.tips && hdr->code == TTN_GETDISPINFOW) {
                auto info = reinterpret_cast<NMTTDISPINFOW*>(lp);
                int id = (info->uFlags & TTF_IDISHWND) ? GetDlgCtrlID((HWND)hdr->idFrom) : int(hdr->idFrom);
                info->lpszText = const_cast<LPWSTR>(ui.hint(id));
                return 0;
            }
            break;
        }
        case WM_DESTROY:
            if (ui.tips) {
                DestroyWindow(ui.tips);
                ui.tips = nullptr;
            }
            break;
        case WM_TIMER:
            if (!ui.updating && !ui.dialog && IsWindowVisible(h)) {
                ui.updating = true;
                ui.refresh();
                ui.scroll.update();
                ui.updating = false;
            }
            return 0;
        case WM_NCDESTROY:
            ui.close();
            break;
        case WM_WINDOWPOSCHANGING: {
            auto pos = (WINDOWPOS*)lp;
            // Winamp reserves eight pixels for the generic right border.
            // The playlist strip contains that border, so cover it as well.
            if (!(pos->flags & SWP_NOSIZE))
                pos->cx += 8;
            break;
        }
        case WM_CLOSE:
            PostMessage(GetParent(h), WM_CLOSE, 0, 0);
            return 0;
        case WM_SIZE:
            if (ui.hwnd && ui.item(Body))
                ui.layout();
            return 0;
        case WM_COMMAND:
            ui.action(LOWORD(wp), HIWORD(wp));
            return 0;
        case WM_DRAWITEM:
            ui.draw(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));
            return TRUE;
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLORSTATIC:
            SetTextColor((HDC)wp, GetDlgCtrlID((HWND)lp) == Heading ? ui.highlight : ui.normal);
            SetBkColor((HDC)wp, ui.background);
            return (LRESULT)ui.bg;
        case WM_ERASEBKGND:
            ui.paintBackground((HDC)wp);
            return TRUE;
        case WM_USER + 0x201:
            if (!lp)
                RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
            return 0;
        }
    } catch (...) {
        if (msg == WM_CREATE)
            return -1;
        ui.updating = false;
        ui.stop();
        ui.status(Message{L"Could not process lyrics", L"Не удалось обработать текст"});
        return 0;
    }
    return DefWindowProc(h, msg, wp, lp);
}
static LRESULT CALLBACK frameProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    // Classic Winamp reserves space for the title but skips Cyrillic glyphs.
    if (!ui.english && (msg == WM_PAINT || msg == WM_NCACTIVATE)) {
        LRESULT result = DefSubclassProc(h, msg, wp, lp);
        RECT r{};
        POINT origin{};
        if (ui.hwnd && GetClientRect(h, &r) && ClientToScreen(ui.hwnd, &origin) &&
            ScreenToClient(h, &origin) && origin.y == 20 && r.right >= 175) {
            HDC dc = GetDC(h);
            if (dc) {
                const int center = (r.right / 25) * 25 / 2;
                bool active = msg == WM_NCACTIVATE ? wp != 0 : GetForegroundWindow() == h;
                SetTextColor(dc, active ? RGB(245, 245, 255) : RGB(170, 170, 190));
                lettering::draw(dc, {center - 37, 4, center + 38, 11}, L"ТЕКСТ ПЕСНИ");
                ReleaseDC(h, dc);
            }
        }
        return result;
    }
    // Winamp destroys the frame on shutdown. Only an explicit close opts out.
    if (msg == WM_CLOSE) {
        if (!ui.dialog && DestroyWindow(h))
            persist(L"PanelOpen", 0);
        return 0;
    }
    if (msg == WM_WINDOWPOSCHANGING) {
        auto pos = (WINDOWPOS*)lp;
        if (!(pos->flags & SWP_NOSIZE))
            pos->cy = std::max(261, pos->cy);
    }
    if (msg == WM_DESTROY) {
        RECT r{};
        if (!IsIconic(h) && GetWindowRect(h, &r)) {
            persist(L"X", r.left);
            persist(L"Y", r.top);
            persist(L"Width", r.right - r.left);
            persist(L"Height", r.bottom - r.top);
        }
        if (IsMenu(menu))
            CheckMenuItem(menu, command, MF_BYCOMMAND | MF_UNCHECKED);
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(h, frameProc, id);
        frame.hwnd = nullptr;
    }
    return DefSubclassProc(h, msg, wp, lp);
}
static void toggle() {
    restoreMessage = 0;
    if (IsWindow(frame.hwnd)) {
        PostMessage(frame.hwnd, WM_CLOSE, 0, 0);
        return;
    }
    const RECT desired = placement();
    frame = {};
    frame.flags = 4;
    frame.rect = desired;
    HWND h = (HWND)ipc(505, (WPARAM)&frame);
    if (!IsWindow(h))
        return;
    frame.hwnd = h;
    SetWindowText(h, ui.title());
    if (!SetWindowSubclass(h, frameProc, 1, 0) ||
        !CreateWindowEx(0, panelClass, L"", WS_VISIBLE | WS_CHILD | WS_CLIPCHILDREN, 11, 20, 300, 300, h,
                        nullptr, plugin.module, nullptr)) {
        DestroyWindow(h);
        frame.hwnd = nullptr;
        MessageBox(plugin.player, ui.tr(L"Could not open the lyrics panel.", L"Не удалось открыть панель."),
                   L"Lynxeon Lyrics", MB_ICONERROR);
        return;
    }
    // Classic Winamp rounds the initial embed to 25 x 29 pixel tiles.
    RECT actual{};
    if (GetWindowRect(h, &actual) && !EqualRect(&actual, &desired))
        SetWindowPos(h, nullptr, desired.left, desired.top, desired.right - desired.left,
                     desired.bottom - desired.top, SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(h, SW_SHOWNOACTIVATE);
    persist(L"PanelOpen", 1);
    if (IsMenu(menu))
        CheckMenuItem(menu, command, MF_BYCOMMAND | MF_CHECKED);
}
static void attachMenu() {
    auto current = (HMENU)ipc(281);
    if (!IsMenu(current))
        return;
    menu = current;
    if (GetMenuState(menu, command, MF_BYCOMMAND) == UINT(-1)) {
        int n = GetMenuItemCount(menu);
        InsertMenu(menu, std::max(0, n - 1), MF_BYPOSITION | MF_STRING | (frame.hwnd ? MF_CHECKED : 0),
                   command, ui.menuTitle());
    }
}
static LRESULT CALLBACK playerProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (restoreMessage && msg == restoreMessage) {
        restoreMessage = 0;
        if (!IsWindow(frame.hwnd))
            toggle();
        return 0;
    }
    if (msg == WM_USER && lp == 3018 && ui.scroll.bar) {
        wchar_t dir[MAX_PATH] = {};
        ipc(1201, (WPARAM)dir);
        ui.scroll.skin(dir);
    }
    if (msg == WM_COMMAND && LOWORD(wp) == command) {
        toggle();
        return 0;
    }
    if (msg == WM_INITMENUPOPUP && HMENU(wp) != menu)
        attachMenu();
    if ((msg == WM_SYSKEYDOWN || msg == WM_KEYDOWN) && wp == 'L' && (GetKeyState(VK_CONTROL) & 0x8000) &&
        (GetKeyState(VK_MENU) & 0x8000)) {
        if (!(lp & (1 << 30)))
            toggle();
        return 0;
    }
    if (msg == WM_LBUTTONDBLCLK && (wp & MK_CONTROL)) {
        int x = LOWORD(lp), y = HIWORD(lp);
        RECT r;
        GetClientRect(h, &r);
        if (r.right >= 550) {
            x /= 2;
            y /= 2;
        }
        if (x >= 117 && x < 266 && y >= 24 && y < 36) {
            toggle();
            return 0;
        }
    }
    if (msg == WM_NCDESTROY)
        RemoveWindowSubclass(h, playerProc, id);
    return DefSubclassProc(h, msg, wp, lp);
}
static int __cdecl init() {
    try {
        W profile = copyString(ipc(1334));
        if (profile.empty())
            return 1;
        dataDir = fs::path(profile).parent_path() / L"LynxeonLyrics";
        ini = dataDir / L"settings.ini";
        std::error_code ec;
        fs::create_directories(dataDir, ec);
        auto cmd = ipc(3019);
        if (cmd < 2 || cmd > 65535)
            return 1;
        command = UINT(cmd);
        editModule = LoadLibraryExW(L"msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!editModule)
            return 1;
        WNDCLASS wc{};
        wc.hInstance = plugin.module;
        wc.lpfnWndProc = childProc;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.lpszClassName = panelClass;
        if (!RegisterClass(&wc) || !SetWindowSubclass(plugin.player, playerProc, (UINT_PTR)&plugin, 0)) {
            UnregisterClass(panelClass, plugin.module);
            FreeLibrary(editModule);
            return 1;
        }
        ui.english = setting(L"EnglishButtons", 1) != 0;
        attachMenu();
        // Let Winamp finish loading the skin and the other panels first.
        if (setting(L"PanelOpen", 0)) {
            restoreMessage = RegisterWindowMessage(L"Lynxeon.Lyrics.RestorePanel");
            if (restoreMessage)
                PostMessage(plugin.player, restoreMessage, 0, 0);
        }
        return 0;
    } catch (...) {
        return 1;
    }
}
static void __cdecl quit() {
    restoreMessage = 0;
    if (IsWindow(frame.hwnd))
        DestroyWindow(frame.hwnd);
    ui.stop();
    RemoveWindowSubclass(plugin.player, playerProc, (UINT_PTR)&plugin);
    if (IsMenu(menu))
        RemoveMenu(menu, command, MF_BYCOMMAND);
    UnregisterClass(panelClass, plugin.module);
    if (editModule)
        FreeLibrary(editModule);
}
Plugin plugin{0x10,   "Lynxeon Lyrics " LY_VERSION " Public Beta (Ctrl+Alt+L)", init, toggle, quit, nullptr,
              nullptr};
extern "C" __declspec(dllexport) Plugin* __cdecl winampGetGeneralPurposePlugin() {
    return &plugin;
}
