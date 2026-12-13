#pragma once
#include "core.hpp"
#include <winhttp.h>
#include <mutex>
#define LY_VERSION "0.4.0"
#define LY_WIDEN_(s) L##s
#define LY_WIDEN(s) LY_WIDEN_(s)

namespace ly {
struct Internet {
    HINTERNET handle;
    explicit Internet(HINTERNET h) : handle(h) {
        if (!h)
            throw std::runtime_error("WinHTTP");
    }
    ~Internet() { WinHttpCloseHandle(handle); }
    Internet(const Internet&) = delete;
};
// The UI chooses the language when displaying a result, even after an in-flight switch.
struct Message {
    W en, ru;
    const W& get(bool english) const { return english ? en : ru; }
    bool empty() const { return en.empty() && ru.empty(); }
};
inline Message withCode(const wchar_t* en, const wchar_t* ru, DWORD code) {
    auto suffix = std::to_wstring(code);
    return {en + suffix, ru + suffix};
}
struct Work {
    Query q;
    int seconds = 0;
    int64_t selected = 0;
    bool manual = false, simplified = false;
    std::vector<Hit> hits;
    W text;
    Message error;
    std::atomic<bool> cancelled{false}, ready{false};
};

inline Message httpError(DWORD status) {
    if (status == 429)
        return {L"LRCLIB rate limit. Try again later.", L"Лимит LRCLIB. Попробуй позже."};
    if (status == 503)
        return {L"LRCLIB is busy. Try again later.", L"LRCLIB занят. Попробуй позже."};
    return withCode(L"LRCLIB · error ", L"LRCLIB · ошибка ", status);
}
struct RequestGate {
    std::mutex lock;
    ULONGLONG next = 0, retry = 0;
    void pause(DWORD code, DWORD seconds, ULONGLONG now) {
        if (!seconds)
            seconds = code == 429 ? 60 : code == 503 ? 1 : 0;
        if (seconds)
            retry = std::max(retry, now + 1000ULL * seconds);
    }
    void check(ULONGLONG now) const {
        if (now >= retry)
            return;
        W n = std::to_wstring((retry - now + 999) / 1000);
        throw Message{L"LRCLIB · retry in " + n + L" s", L"LRCLIB · повтори через " + n + L" с"};
    }
};
inline RequestGate gate;
struct Connection {
    Internet session, host;
    Connection()
        : session(WinHttpOpen(L"Lynxeon Lyrics v" LY_WIDEN(LY_VERSION) L" (https://github.com/andrewmeow/lynxeon-lyrics)",
                              WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0)),
          host(WinHttpConnect(session.handle, L"lrclib.net", INTERNET_DEFAULT_HTTPS_PORT, 0)) {}
    Json get(const W& path, const Work& work) {
        std::unique_lock<std::mutex> serial(gate.lock, std::defer_lock);
        while (!serial.try_lock()) {
            if (work.cancelled)
                throw std::runtime_error("cancelled");
            Sleep(25);
        }
        gate.check(GetTickCount64());
        while (!work.cancelled && GetTickCount64() < gate.next)
            Sleep(20);
        if (work.cancelled)
            throw std::runtime_error("cancelled");
        struct Spacing {
            ~Spacing() { gate.next = GetTickCount64() + 250; }
        } spacing;
        Internet request(WinHttpOpenRequest(host.handle, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES,
                                            WINHTTP_FLAG_SECURE | WINHTTP_FLAG_ESCAPE_DISABLE));
        WinHttpSetTimeouts(request.handle, 6000, 8000, 10000, 15000);
        DWORD decompress = WINHTTP_DECOMPRESSION_FLAG_GZIP;
        if (!WinHttpSetOption(request.handle, WINHTTP_OPTION_DECOMPRESSION, &decompress, sizeof(decompress)))
            throw Message{L"HTTP decompression failed", L"Ошибка сжатия HTTP"};
        DWORD wait = 15000;
        WinHttpSetOption(request.handle, WINHTTP_OPTION_RECEIVE_RESPONSE_TIMEOUT, &wait, sizeof(wait));
        DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(request.handle, WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects));
        DWORD disable = WINHTTP_DISABLE_KEEP_ALIVE;
        WinHttpSetOption(request.handle, WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable));
        if (work.cancelled ||
            !WinHttpSendRequest(request.handle, L"Accept: */*\r\nAccept-Encoding: gzip\r\n", DWORD(-1),
                                nullptr, 0, 0, 0) ||
            !WinHttpReceiveResponse(request.handle, nullptr))
            throw withCode(L"Cannot connect to LRCLIB · ", L"Нет связи с LRCLIB · ", GetLastError());
        DWORD status = 0, size = sizeof(status);
        WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                            &status, &size, nullptr);
        if (status != 200) {
            DWORD seconds = 0, bytes = sizeof(seconds);
            if (!WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_RETRY_AFTER | WINHTTP_QUERY_FLAG_NUMBER,
                                     nullptr, &seconds, &bytes, nullptr))
                seconds = 0;
            gate.pause(status, seconds, GetTickCount64());
            throw httpError(status);
        }
        S body;
        char block[4096];
#ifdef LY_TEST
        wchar_t coding[64] = {};
        DWORD cap = sizeof(coding);
        WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_CONTENT_ENCODING, nullptr, coding, &cap, nullptr);
        std::cout << "Content coding: " << utf(coding) << std::endl;
#endif
        for (;;) {
            DWORD n = 0;
            if (work.cancelled || !WinHttpReadData(request.handle, block, sizeof(block), &n))
                throw withCode(L"Read error · ", L"Ошибка чтения · ", GetLastError());
            if (!n)
                break;
            body.append(block, n);
#ifdef LY_TEST
            std::cout << "Got " << n << std::endl;
#endif
            if (body.size() > 4 * 1024 * 1024)
                throw std::runtime_error("limit");
        }
        return Json::parse(body);
    }
};
template <class Fetch> void lookup(Work& w, Fetch fetch) {
    if (!w.selected) {
        auto search = [&](const W& title) {
            W path = L"/api/v2/search?track_name=" + wide(escape(title));
            if (!w.q.artist.empty())
                path += L"&artist_name=" + wide(escape(w.q.artist));
            return rank(fetch(path), w.seconds);
        };
        w.hits = search(w.q.title);
        if (w.hits.empty() && !w.cancelled) {
            W shortTitle = simplify(w.q.title);
            if (shortTitle != w.q.title) {
                w.simplified = true;
                w.hits = search(shortTitle);
            }
        }
        if (w.hits.empty()) {
            w.error = {L"No matches. Refine your search.", L"Нет совпадений. Уточни запрос."};
            return;
        }
        w.selected = w.hits.front().id;
    }
    if (w.cancelled)
        return;
    auto item = fetch(L"/api/get/" + std::to_wstring(w.selected));
    w.text = field(item, "syncedLyrics");
    if (trim(w.text).empty())
        w.text = field(item, "plainLyrics");
    if (trim(w.text).empty() && item.value("instrumental", false))
        w.text = L"Инструментальная композиция";
    if (trim(w.text).empty() || w.text.size() > 500000)
        w.error = {L"No lyrics. Choose another version.", L"Нет текста. Выбери другую версию."};
}
struct Task {
    HMODULE module;
    std::shared_ptr<Work> work;
};
// Keep the DLL resident while a cancelled HTTP read finishes, even during plug-in unload.
inline DWORD WINAPI worker(void* raw) {
    HMODULE module;
    {
        std::unique_ptr<Task> task(static_cast<Task*>(raw));
        module = task->module;
        Work& w = *task->work;
        try {
            if (!w.cancelled) {
                Connection client;
                lookup(w, [&](const W& url) { return client.get(url, w); });
            }
        } catch (const Message& e) {
            w.error = e;
        } catch (...) {
            w.error = {L"No response from LRCLIB. Try again.", L"Нет ответа от LRCLIB. Повтори поиск."};
        }
        w.ready.store(true);
    }
    FreeLibraryAndExitThread(module, 0);
}
inline bool start(const std::shared_ptr<Work>& work) {
    auto task = std::make_unique<Task>();
    task->work = work;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&worker),
                            &task->module))
        return false;
    auto raw = task.release();
    HANDLE thread = CreateThread(nullptr, 0, worker, raw, 0, nullptr);
    if (!thread) {
        FreeLibrary(raw->module);
        delete raw;
        return false;
    }
    CloseHandle(thread);
    return true;
}
} // namespace ly
