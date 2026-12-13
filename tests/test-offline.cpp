#include "core.hpp"
#include <winhttp.h>
#include <cassert>
#include <iostream>
// Stub only the outbound call. Exercise the same error handling as the DLL.
static int attempts = 0;
static BOOL WINAPI offline(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR) {
    ++attempts;
    SetLastError(ERROR_WINHTTP_NAME_NOT_RESOLVED);
    return FALSE;
}
#define WinHttpSendRequest offline
#include "plugin.cpp"
#undef WinHttpSendRequest
int main() {
    Connection client;
    Work job;
    try {
        client.get(L"/api/get/1", job);
        return 1;
    } catch (const Message& e) {
        assert(e.en.find(L"12007") != W::npos && e.ru.find(L"12007") != W::npos);
    }
    gate.pause(429, 30, GetTickCount64());
    try {
        client.get(L"/api/get/2", job);
        return 2;
    } catch (const Message& e) {
        assert(e.en.find(L"retry") != W::npos);
    }
    assert(attempts == 1);
    for (bool en : {true, false}) {
        ui.english = en;
        for (int id : {Earlier, Later, Reset}) {
            W tip = ui.hint(id);
            assert(tip.find(en ? L"Timed lyrics" : L"метками времени") != W::npos);
        }
        for (int id : {Search, Find, File, Follow, CacheToggle, Variants})
            assert(*ui.hint(id));
    }
    std::cout << "Offline DNS, cooldown, EN/RU hints passed" << std::endl;
}
