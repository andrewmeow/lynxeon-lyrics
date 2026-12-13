#define LY_TEST
#include <iostream>
#include "network.hpp"
using namespace ly;
#define CHECK(test)                                                                                          \
    do {                                                                                                     \
        if (!(test)) {                                                                                       \
            std::cerr << "FAIL line " << __LINE__ << ": " #test << std::endl;                                \
            return 1;                                                                                        \
        }                                                                                                    \
        ++count;                                                                                             \
    } while (0)
int main(int argc, char**) {
    if (argc > 1) {
        Work work;
        work.q = {L"Coldplay", L"Yellow"};
        work.seconds = 269;
        try {
            Connection client;
            lookup(work, [&](W path) {
                std::cout << utf(path) << std::endl;
                auto result = client.get(path, work);
                std::cout << "JSON size " << result.size() << std::endl;
                return result;
            });
            std::cout << "Hits: " << work.hits.size() << " lyrics chars: " << work.text.size() << std::endl;
            return work.text.empty() ? 1 : 0;
        } catch (const Message& e) {
            std::cout << utf(e.en) << "\n";
            return 1;
        } catch (const std::exception& e) {
            std::cout << "Error " << e.what() << "\n";
            return 1;
        }
    }
    int count = 0;
    CHECK(clean(L"ДДТ [mp3xa.me]") == L"ДДТ");
    CHECK(clean(L"ДДТ - https://mp3xa.me/test") == L"ДДТ");
    CHECK(clean(L"Трек [сайт.рф] (Live)") == L"Трек (Live)");
    CHECK(clean(L"will.i.am") == L"will.i.am");
    auto q = split(L"3. ДДТ [mp3xa.me] - Что такое осень (www.site.ru)");
    CHECK(q.artist == L"ДДТ" && q.title == L"Что такое осень");
    CHECK(escape(L"Д +&") == "%D0%94%20%2B%26");
    CHECK(simplify(L"Song (Radio Edit)") == L"Song");
    CHECK(simplify(L"Song - 2020 Remastered") == L"Song");
    CHECK(simplify(L"Трек [1999]") == L"Трек");
    CHECK(simplify(L"Песня (Почему?)") == L"Песня (Почему?)");
    CHECK(simplify(L"Live") == L"Live");
    CHECK(decode("\xC4\xC4\xD2") == L"ДДТ");
    auto lines = timed(L"[offset:100]\n[00:02.30][00:01.5]А\n[00:03.321]Б");
    CHECK(lines.size() == 3 && lines[0].ms == 1400 && lines[1].ms == 2200 && lines[2].ms == 3221);
    CHECK(activeLine(lines, 1399, 0) == -1);
    CHECK(activeLine(lines, 1400, 0) == 0);
    CHECK(activeLine(lines, 1500, 500) == -1);
    CHECK(activeLine(lines, 1000, -500) == 0);
    auto hits = Json::parse(
        R"([{"id":1,"duration":250,"hasPlainLyrics":true},{"id":2,"duration":201,"hasSyncedLyrics":true},{"id":3,"duration":201,"hasPlainLyrics":true}])");
    CHECK(rank(hits, 200).front().id == 2);
    Work w;
    w.q = {L"Artist", L"Song (Radio Edit)"};
    w.seconds = 200;
    std::vector<W> urls;
    lookup(w, [&](W url) {
        urls.push_back(url);
        if (urls.size() == 1)
            return Json::array();
        if (urls.size() == 2)
            return hits;
        return Json{{"syncedLyrics", "[00:01]Mock"}};
    });
    CHECK(w.simplified && urls.size() == 3 &&
          urls[1] == L"/api/v2/search?track_name=Song&artist_name=Artist");
    CHECK(w.text == L"[00:01]Mock" && w.selected == 2);
    Work missing;
    missing.q = w.q;
    lookup(missing, [](W) { return Json::array(); });
    CHECK(missing.error.get(true) == L"No matches. Refine your search.");
    CHECK(missing.error.get(false) == L"Нет совпадений. Уточни запрос.");
    Work empty;
    empty.selected = 7;
    lookup(empty, [](W) { return Json::object(); });
    CHECK(empty.error.get(true) == L"No lyrics. Choose another version.");
    CHECK(empty.error.get(false) == L"Нет текста. Выбери другую версию.");
    auto failed = withCode(L"Read error · ", L"Ошибка чтения · ", 12002);
    CHECK(failed.get(true) == L"Read error · 12002" && failed.get(false) == L"Ошибка чтения · 12002");
    Work exact;
    exact.q = w.q;
    lookup(exact, [&](W url) {
        return url.find(L"search") != W::npos ? hits : Json{{"plainLyrics", "literal"}};
    });
    CHECK(!exact.simplified && exact.text == L"literal");
    Work manual;
    manual.selected = 3;
    lookup(manual, [&](W url) { return Json{{"plainLyrics", utf(url)}}; });
    CHECK(manual.text == L"/api/get/3");
    Record r{q, L"[00:03]Проверка", 3, -500, true}, copy;
    auto path = fs::path("out") / ("test-" + std::to_string(GetCurrentProcessId()) + ".json");
    CHECK(save(path, r) && load(path, copy));
    CHECK(copy.q.artist == q.artist && copy.manual && copy.id == 3 && copy.delay == -500 &&
          copy.text == r.text);
    CHECK(keyFor(L"live.mp3").size() == 64 && keyFor(L"live.mp3") != keyFor(L"studio.mp3"));
    fs::remove(path);
    RequestGate throttling;
    throttling.pause(429, 15, 1000);
    throttling.pause(503, 2, 2000);
    CHECK(throttling.retry == 16000);
    bool blocked = false;
    try {
        throttling.check(15000);
    } catch (const Message& e) {
        blocked = e.en.find(L"1 s") != W::npos;
    }
    CHECK(blocked);
    throttling.check(16000);
    throttling.pause(429, 0, 20000);
    CHECK(throttling.retry == 80000);
    CHECK(httpError(503).en.find(L"busy") != W::npos);
    CHECK(httpError(404).ru.find(L"404") != W::npos);
    CHECK(activeLine(lines, INT_MAX, -60000) == 2);
    W large;
    for (int i = 0; i < 8; i++)
        large += L"[00:01]";
    CHECK(timed(large + W(260000, L'x')).empty());
    auto dir = path.parent_path() /
               ("fixture-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
    CHECK(fs::create_directory(dir));
    auto automatic = dir / (keyFor(L"auto") + L".json"), chosen = dir / (keyFor(L"manual") + L".json");
    auto local = dir / (keyFor(L"file") + L".json"), other = dir / "other.json";
    CHECK(save(chosen, r));
    r.manual = false;
    CHECK(save(automatic, r) && save(other, r));
    r.id = 0;
    CHECK(save(local, r));
    CHECK(clearAutomaticCache(dir) == 1 && !fs::exists(automatic));
    CHECK(fs::exists(chosen) && fs::exists(local) && fs::exists(other));
    CHECK(clearAutomaticCache(dir) == 0);
    for (auto& file : {chosen, local, other})
        fs::remove(file);
    fs::remove(dir);
    std::cout << count << " checks passed\n";
}
