#pragma once
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <memory>
#include <regex>
#include <sstream>
#include "vendor/json.hpp"

namespace ly {
using W = std::wstring;
using S = std::string;
using Json = nlohmann::json;
namespace fs = std::filesystem;
using namespace std::regex_constants;
inline W trim(const W& s) {
    auto first = s.find_first_not_of(L" \t\r\n");
    return first == W::npos ? L"" : s.substr(first, s.find_last_not_of(L" \t\r\n") - first + 1);
}
inline S utf(const W& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    S s(n, 0);
    if (n)
        WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
inline W wide(const S& s, UINT cp = CP_UTF8) {
    auto flags = cp == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0;
    int n = MultiByteToWideChar(cp, flags, s.data(), int(s.size()), nullptr, 0);
    W w(n, 0);
    if (n)
        MultiByteToWideChar(cp, flags, s.data(), int(s.size()), w.data(), n);
    return w;
}
inline W decode(const S& bytes) {
    if (bytes.size() >= 2 && bytes[0] == '\xff' && bytes[1] == '\xfe') {
        W text((bytes.size() - 2) / 2, 0);
        memcpy(text.data(), bytes.data() + 2, text.size() * 2);
        return text;
    }
    W text = wide(bytes);
    if (text.empty())
        return wide(bytes, 1251);
    if (text.front() == 0xfeff)
        text.erase(0, 1);
    return text;
}
inline S escape(const W& value) {
    const char* hex = "0123456789ABCDEF";
    S out;
    for (unsigned char c : utf(value)) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
            c == '.' || c == '_' || c == '~')
            out += c;
        else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}
inline W clean(W value) {
    static const std::wregex site(
        LR"([\[(]\s*(?:https?://)?(?:[a-zа-яё0-9-]+\.)+[a-zа-яё]{2,24}(?:[/?#][^\s\])]+)?\s*[\])]|(?:^|\s)(?:(?:https?://|www\.)\S+|mp3xa\.me)(?=\s|$))",
        icase);
    static const std::wregex edge(LR"(^(?:[-–—|]\s+)+|(?:\s+[-–—|])+$)"), spaces(LR"(\s{2,})");
    value = trim(value.substr(0, 1024));
    auto result = trim(std::regex_replace(value, site, L" "));
    if (result == value)
        return value;
    return trim(std::regex_replace(std::regex_replace(result, edge, L""), spaces, L" "));
}
struct Query {
    W artist, title;
};
inline Query split(W caption) {
    static const std::wregex prefix(LR"(^\d+\.\s+)"), sep(LR"(\s+[-–—]\s+)");
    W s = clean(std::regex_replace(caption.substr(0, 1024), prefix, L""));
    std::wsmatch m;
    if (std::regex_search(s, m, sep))
        return {trim(m.prefix().str()), trim(m.suffix().str())};
    return {L"", s};
}
// Only retry when the original query has no usable results.
inline W simplify(W title) {
    static const std::wregex edition(
        LR"(\s*(?:[\[(]\s*(?:(?:\d{4}\s+)?(?:remaster(?:ed)?|radio edit|album version|single version|original mix|deluxe edition|live|feat\.?|ft\.?)\b[^\])]*|\d{4})[\])]|[-–—]\s*(?:\d{4}\s+)?(?:remaster(?:ed)?|radio edit|album version|single version|original mix|live)\b.*$))",
        icase);
    auto simple = trim(std::regex_replace(title, edition, L""));
    return simple.empty() ? title : simple;
}
struct Line {
    int ms;
    W text;
};
inline std::vector<Line> timed(const W& data) {
    std::wistringstream in(data);
    W row;
    std::vector<Line> result;
    size_t expanded = 0;
    static const std::wregex stamp(LR"(^\[(\d{1,3}):([0-5]\d)(?:[.:](\d{1,3}))?\])");
    static const std::wregex adjust(LR"(^\[offset:([+-]?\d{1,6})\])", icase);
    int offset = 0;
    while (std::getline(in, row)) {
        row = trim(row);
        std::wsmatch m;
        if (std::regex_search(row, m, adjust)) {
            offset = std::stoi(m[1].str());
            continue;
        }
        std::vector<int> times;
        while (times.size() < 64 && std::regex_search(row, m, stamp)) {
            W fraction = m[3].str();
            fraction.resize(3, L'0');
            times.push_back((std::stoi(m[1].str()) * 60 + std::stoi(m[2].str())) * 1000 +
                            std::stoi(fraction));
            row = trim(m.suffix().str());
        }
        for (int ms : times) {
            expanded += row.size() + 1;
            if (result.size() >= 20000 || expanded > 2000000)
                return {}; // display as plain text
            result.push_back({ms, row});
        }
    }
    for (auto& l : result)
        l.ms -= offset;
    std::stable_sort(result.begin(), result.end(), [](auto& a, auto& b) { return a.ms < b.ms; });
    return result;
}
inline int activeLine(const std::vector<Line>& lines, int ms, int delay) {
    return int(std::upper_bound(lines.begin(), lines.end(), int64_t(ms) - delay,
                                [](int64_t p, const Line& l) { return p < l.ms; }) -
               lines.begin()) -
           1;
}
inline W field(const Json& j, const char* key) {
    auto it = j.find(key);
    return it != j.end() && it->is_string() ? wide(it->get<S>()) : L"";
}
struct Hit {
    int64_t id;
    W name;
    int duration;
    bool synced;
};
inline std::vector<Hit> rank(const Json& rows, int duration) {
    if (!rows.is_array())
        throw std::runtime_error("API shape");
    std::vector<Hit> hits;
    for (auto& row : rows) {
        if (!row.is_object() || !row.contains("id") || !row["id"].is_number_integer())
            continue;
        auto id = row["id"].get<int64_t>();
        bool synced = row.value("hasSyncedLyrics", false);
        if (id <= 0 || (!synced && !row.value("hasPlainLyrics", false) && !row.value("instrumental", false)))
            continue;
        int d = row.contains("duration") && row["duration"].is_number()
                    ? int(std::clamp(row["duration"].get<double>(), 0., 86400.))
                    : 0;
        W name = field(row, "artistName") + L" — " + field(row, "trackName");
        if (d)
            name +=
                L"  " + std::to_wstring(d / 60) + L":" + (d % 60 < 10 ? L"0" : L"") + std::to_wstring(d % 60);
        W album = field(row, "albumName");
        if (!album.empty())
            name += L" · " + album;
        hits.push_back({id, (synced ? L"♪ " : L"") + name, d, synced});
        if (hits.size() >= 50)
            break;
    }
    std::stable_sort(hits.begin(), hits.end(), [duration](auto& a, auto& b) {
        int da = duration > 0 ? abs(a.duration - duration) : 0,
            db = duration > 0 ? abs(b.duration - duration) : 0;
        return da == db ? a.synced > b.synced : da < db;
    });
    return hits;
}
struct Record {
    Query q;
    W text;
    int64_t id = 0;
    int delay = 0;
    bool manual = false;
};
inline W keyFor(const W& identity) {
    unsigned char hash[32];
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return L"";
    auto ok = BCryptHash(alg, nullptr, 0, (PUCHAR)identity.data(), ULONG(identity.size() * sizeof(wchar_t)),
                         hash, sizeof(hash));
    BCryptCloseAlgorithmProvider(alg, 0);
    if (ok < 0)
        return L"";
    W key;
    const wchar_t* hex = L"0123456789abcdef";
    for (auto b : hash) {
        key += hex[b >> 4];
        key += hex[b & 15];
    }
    return key;
}
inline S readSmall(const fs::path& path, size_t limit) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in || in.tellg() <= 0 || size_t(in.tellg()) > limit)
        return {};
    S s(size_t(in.tellg()), 0);
    in.seekg(0);
    return in.read(s.data(), s.size()) ? s : S{};
}
inline bool save(const fs::path& path, const Record& rec) {
    if (path.empty() || rec.text.empty())
        return false;
    try {
        fs::create_directories(path.parent_path());
        Json j = {{"artist", utf(rec.q.artist)}, {"title", utf(rec.q.title)},
                  {"text", utf(rec.text)},       {"id", rec.id},
                  {"delay", rec.delay},          {"manual", rec.manual}};
        auto tmp = path.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
        std::ofstream out(fs::path(tmp), std::ios::binary | std::ios::trunc);
        out << j.dump();
        out.close();
        return out &&
               MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    } catch (...) {
        return false;
    }
}
inline bool load(const fs::path& path, Record& rec) {
    if (path.empty())
        return false;
    try {
        auto j = Json::parse(readSmall(path, 4 * 1024 * 1024));
        Record r{{field(j, "artist"), field(j, "title")},
                 field(j, "text"),
                 j.value("id", int64_t(0)),
                 std::clamp(j.value("delay", 0), -60000, 60000),
                 j.value("manual", false)};
        if (r.text.empty() || r.text.size() > 500000)
            return false;
        rec = std::move(r);
        return true;
    } catch (...) {
        return false;
    }
}
inline bool automaticCacheFile(const fs::path& path) {
    W name = path.filename().wstring();
    if (name.size() != 69 || name.substr(64) != L".json" || name.find_first_not_of(L"0123456789abcdef") != 64)
        return false;
    DWORD attr = GetFileAttributesW(path.c_str());
    if (attr & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
        return false;
    Record r;
    return load(path, r) && !r.manual && r.id > 0;
}
inline size_t clearAutomaticCache(const fs::path& dir) {
    DWORD attr = GetFileAttributesW(dir.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND)
        return 0;
    if (attr & FILE_ATTRIBUTE_REPARSE_POINT)
        throw std::runtime_error("cache path");
    size_t count = 0;
    for (auto& entry : fs::directory_iterator(dir)) {
        if (automaticCacheFile(entry.path()) && fs::remove(entry.path()))
            ++count;
    }
    return count;
}
} // namespace ly
