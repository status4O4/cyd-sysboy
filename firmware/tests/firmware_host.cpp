#include "../src/main.cpp"
#include <cassert>
#include <string_view>

void tickAt(uint32_t t) {
    fakeMillis = t;
    loop();
}

void tap(int touchY, uint32_t t) {
    touch.pressed = true;
    touch.point = {300, touchY};
    tickAt(t);
    touch.pressed = false;
    tickAt(t + 10);
}

std::string tickerText() {
    for (const auto &[x, y, text] : tft.textWrites) {
        if (x == 22 && y == 25)
            return text;
    }
    return {};
}

int main(int argc, char **argv) {
    assert(argc == 2);
    const std::string_view test = argv[1];
    setup();
    if (test == "situational_dialogue") {
        Serial.input = "{\"cpu\":20,\"ram\":40}\n";
        tickAt(3000);
        tickAt(5000);
        Serial.input = "{\"cpu\":20,\"ram\":40,\"track\":\"First\"}\n";
        tickAt(5100);
        assert(talking && tft.dialogue.find("Now playing") != std::string::npos);
        const auto firstEnd = talkEnd;
        Serial.input = "{\"cpu\":20,\"ram\":40,\"track\":\"Second\"}\n";
        tickAt(5200);
        assert(talkEnd == firstEnd);
        Serial.input = "{\"cpu\":20,\"ram\":40,\"temp\":92}\n";
        tickAt(5300);
        assert(state == HOT && talking && talkEnd != firstEnd);
    } else if (test == "mascot_easter_egg") {
        Serial.input = "{\"cpu\":20,\"ram\":40}\n";
        tickAt(3000);
        for (uint32_t t : {3010, 3510, 4010, 4510})
            tap(1800, t);
        assert(tft.dialogue.find("Secret mode unlocked!") != std::string::npos);
        assert(std::string_view(shownFace) == "(o_o)/");
    } else if (test == "status_pose_variants") {
        const char *success = "{\"cpu\":20,\"ram\":40,\"event\":\"build-success\"}\n";
        Serial.input = success;
        tickAt(3000);
        tickAt(5760);
        assert(state == SUCCESS && std::string_view(shownFace) == "(＾◡＾)");
        Serial.input = "{\"cpu\":20,\"ram\":40,\"event\":\"resume\"}\n";
        tickAt(5900);
        tickAt(7900);
        assert(state == NORMAL);
        Serial.input = success;
        tickAt(8000);
        tickAt(10760);
        assert(state == SUCCESS && std::string_view(shownFace) == "(^_^)/");
    } else if (test == "home_disk_row") {
        Serial.input = "{\"cpu\":20,\"ram\":40,\"disk\":72,\"disk_read\":2.5,\"disk_write\":0}\n";
        tickAt(3000);
        const auto textAtPoint = [](int x, int y, const std::string &text) {
            return std::find(tft.textWrites.begin(), tft.textWrites.end(), std::make_tuple(x, y, text)) !=
                   tft.textWrites.end();
        };
        const auto hasColor = [](const std::string &text, uint16_t color) {
            return std::find(tft.textColors.begin(), tft.textColors.end(), std::make_pair(text, color)) !=
                   tft.textColors.end();
        };
        assert(textAtPoint(8, 195, "DISK 72% ") && textAtPoint(68, 195, "[") && textAtPoint(296, 195, "]"));
        assert(textAtPoint(74, 208, "R") && textAtPoint(190, 208, "W") &&
               textAtPoint(86, 208, "2.5 MB/s    "));
        assert(hasColor("R", TFT_CYAN) && hasColor("W", pal[2]));
        assert(textAtPoint(222, 50, "CPU") && textAtPoint(222, 95, "GPU") && textAtPoint(222, 140, "RAM"));
        assert(textAtPoint(8, 231, "< 01/07 HOME"));
        tft.resetTrace();
        tickAt(8001);
        assert(textAtPoint(8, 195, "DISK --  ") && hasColor("R", pal[2]));
        assert(textAtPoint(202, 208, "--          "));
        assert(textAtPoint(74, 195, std::string(37, '.')));
    } else if (test == "review_auto_home") {
        Serial.input = "{\"cpu\":20,\"ram\":40}\n";
        tickAt(3000);
        change(SYSTEM);
        tickAt(3050);
        Serial.input = "{\"cpu\":20,\"ram\":40}\n";
        tickAt(62000);
        tft.resetTrace();
        Serial.input = "{\"cpu\":42,\"ram\":48}\n";
        tickAt(64001);
        assert(page == HOME && !dirty && tft.fullClears == 1);
        assert(std::find(tft.textWrites.begin(), tft.textWrites.end(),
                         std::make_tuple(8, 231, std::string("< 01/07 HOME"))) != tft.textWrites.end());
    } else if (test == "host_os_dialogue") {
        Serial.input = "{\"cpu\":20,\"ram\":40,\"os\":\"windows\"}\n";
        tickAt(3000);
        tickAt(5000);
        assert(tft.dialogue.find("Windows") != std::string::npos);
        tft.dialogue.clear();
        Serial.input = "{\"cpu\":20,\"ram\":40,\"os\":\"windows\"}\n";
        tickAt(10000);
        assert(tft.dialogue.find("Windows") == std::string::npos);
        Serial.input = "{\"cpu\":20,\"ram\":40,\"os\":\"windows\"}\n";
        tickAt(252000);
        assert(tft.dialogue.find("Windows") != std::string::npos);
        tickAt(259500);
        tft.dialogue.clear();
        Serial.input = "{\"cpu\":20,\"ram\":40,\"os\":\"linux\"}\n";
        tickAt(259510);
        tickAt(261520);
        assert(tft.dialogue.find("Linux") != std::string::npos);
    } else if (test == "static_logs_power") {
        constexpr const char *packet = "{\"cpu\":20,\"ram\":40,\"cpu_w\":17.25}\n";
        Serial.input = packet;
        tickAt(3000);
        change(LOGS);
        tickAt(3100);
        tft.resetTrace();
        Serial.input = packet;
        tickAt(4100);
        assert(tft.contentFills == 0 && tft.textWrites.empty());
        change(POWER);
        tickAt(4200);
        tft.resetTrace();
        Serial.input = packet;
        tickAt(5200);
        assert(tft.contentFills == 0 && tft.textWrites.empty());
        Serial.input = "{\"cpu\":20,\"ram\":40,\"cpu_w\":24.0}\n";
        tickAt(6200);
        assert(tft.contentFills == 0 && tft.textWrites.size() == 1);
        assert(tft.textWrites.front() == std::make_tuple(10, 65, std::string("CPU W: 24.0")));
    } else if (test == "home_static_metrics") {
        constexpr const char *packet = "{\"cpu\":20,\"gpu\":50,\"ram\":40,\"disk\":72,\"disk_read\":2.51,\"disk_write\":0}\n";
        Serial.input = packet;
        tickAt(3000);
        Serial.input = packet;
        tickAt(4000); // Prime the previous peak and band caches.
        tft.resetTrace();
        Serial.input = "{\"cpu\":20,\"gpu\":50,\"ram\":40,\"disk\":72,\"disk_read\":2.52,\"disk_write\":0}\n";
        tickAt(5000);
        assert(std::none_of(tft.textWrites.begin(), tft.textWrites.end(), [](const auto &w) {
            auto [x, y, text] = w;
            return (x >= 222 && y >= 46 && y < 187) || (y >= 195 && y < 221);
        }));
        tft.resetTrace();
        Serial.input = "{\"cpu\":21,\"gpu\":50,\"ram\":40,\"disk\":72,\"disk_read\":2.7,\"disk_write\":0}\n";
        tickAt(6000);
        assert(std::find(tft.textWrites.begin(), tft.textWrites.end(),
                         std::make_tuple(222, 61, std::string("21%  "))) != tft.textWrites.end());
        assert(std::find(tft.textWrites.begin(), tft.textWrites.end(),
                         std::make_tuple(86, 208, std::string("2.7 MB/s    "))) != tft.textWrites.end());
    } else if (test == "cjk_music") {
        const auto packet = [](const std::string &title) {
            return "{\"cpu\":0,\"ram\":0,\"track\":\"" + title + "\"}\n";
        };
        std::string wide;
        for (int i = 0; i < 12; ++i)
            wide += "音楽";
        Serial.input = packet(wide);
        tickAt(3000);
        int count = 0;
        for (const auto &[x, y, w, h] : tft.bitmaps)
            if (w == 12 && h == 12) {
                assert(x == 22 + count * 12 && y == 22);
                ++count;
            }
        assert(count == 24);
        tft.resetTrace();
        tickAt(4000);
        assert(tft.bitmaps.empty());
        Serial.input = packet(wide + "A");
        tickAt(4010);
        tft.resetTrace();
        tickAt(5010);
        assert(std::find(tft.textWrites.begin(), tft.textWrites.end(),
                         std::make_tuple(298, 25, std::string("A "))) != tft.textWrites.end());
        assert(std::any_of(tft.textColors.begin(), tft.textColors.end(), [](const auto &write) {
            return write.first == "A " && write.second == TFT_CYAN;
        }));
        tft.resetTrace();
        Serial.input = packet("\\u4e2d\\u6587\\u304b\\u306a\\ud55c\\uae00"); // 中文かな한글
        tickAt(5020);
        for (const auto &[x, y, w, h] : tft.bitmaps)
            assert(x >= 22 && x + w <= 310 && y == 22 && w == 12 && h == 12);
        assert(tft.bitmaps.size() == 6);
    } else if (test == "home_peak") {
        Serial.input = "{\"cpu\":91,\"ram\":40}\n";
        tickAt(3000);
        tft.resetTrace();
        Serial.input = "{\"cpu\":20,\"ram\":38}\n";
        tickAt(4000);
        auto coloredLike = [](const char *text, uint16_t color) {
            return std::any_of(tft.textColors.begin(), tft.textColors.end(), [&](const auto &write) {
                return write.first.find(text) != std::string::npos && write.second == color;
            });
        };
        assert(coloredLike("20%", pal[3]) && coloredLike("/ 91%", pal[2]));
        assert(coloredLike("/ 40%", pal[2]));
        assert(!coloredLike("/ --", pal[2]));
        for (uint32_t t = 5000; t <= 64000; t += 1000) {
            tft.resetTrace();
            Serial.input = "{\"cpu\":20,\"ram\":38}\n";
            tickAt(t);
        }
        assert(coloredLike("/ 20%", pal[2]) && !coloredLike("/ 91%", pal[2]));
    } else if (test == "cyrillic_ticker") {
        const auto packet = [](const std::string &title) {
            return "{\"cpu\":0,\"ram\":0,\"track\":\"" + title + "\"}\n";
        };
        std::string title = "Ё" + std::string(47, 'X');
        Serial.input = packet("\\u0401" + std::string(47, 'X')); // JSON from the Linux agent escapes Unicode.
        tickAt(3000);
        assert(std::find(tft.bitmaps.begin(), tft.bitmaps.end(), std::make_tuple(22, 25, 5, 8)) !=
               tft.bitmaps.end());
        tft.resetTrace();
        Serial.input = packet(title);
        tickAt(4000);
        assert(tickerText().empty() && tft.bitmaps.empty()); // 49 bytes but only 48 screen cells.
        title += "Я";
        Serial.input = packet(title);
        tickAt(4010);
        tft.resetTrace();
        tickAt(5010);
        assert(tickerText() == std::string(47, 'X'));
        assert(std::find(tft.bitmaps.begin(), tft.bitmaps.end(), std::make_tuple(304, 25, 5, 8)) !=
               tft.bitmaps.end());
    } else if (test == "v13_gestures") {
        assert(std::find(tft.textWrites.begin(), tft.textWrites.end(),
                         std::make_tuple(10, 10, std::string("CYD SYSBOY"))) != tft.textWrites.end());
        Serial.input = "{\"cpu\":20,\"ram\":40,\"event\":\"build-success\"}\n";
        tickAt(3000);
        assert(state == SUCCESS && std::string_view(shownFace) == "(・_・!)");
        tft.resetTrace();
        tickAt(3195);
        assert(std::string_view(shownFace) == "(＾◡＾)");
        assert(std::any_of(tft.glyphWrites.begin(), tft.glyphWrites.end(), [](const auto &g) {
            return std::get<2>(g) == '*';
        }));
        tft.resetTrace();
        tickAt(3495);
        assert(std::string_view(shownFace) == "(＾◡＾)");
        assert(std::any_of(tft.glyphWrites.begin(), tft.glyphWrites.end(), [](const auto &g) {
            return std::get<2>(g) == '+';
        }));
        assert(!tft.fullClears);
        tft.resetTrace();
        tickAt(3505);
        assert(tft.glyphWrites.empty() && tft.rectangles.empty());
    } else if (test == "header_time") {
        Serial.input = "{\"cpu\":3,\"ram\":40,\"clock\":\"12:34\"}\n";
        tickAt(3000);
        assert(std::find(tft.textWrites.begin(), tft.textWrites.end(),
                         std::make_tuple(8, 3, std::string("12:34"))) != tft.textWrites.end());
        assert(std::none_of(tft.textWrites.begin(), tft.textWrites.end(),
                            [](const auto &w) { return std::get<2>(w) == "SYSBOY"; }));
        change(SYSTEM);
        tickAt(3010);
        tft.resetTrace();
        tickAt(3020);
        assert(tft.textWrites.empty());
        Serial.input = "{\"cpu\":3,\"ram\":40,\"clock\":\"12:35\"}\n";
        tickAt(3030);
        assert(tft.textWrites.size() == 1 && tft.textWrites[0] == std::make_tuple(8, 3, std::string("12:35")));
        tft.resetTrace();
        tickAt(8031);
        assert(std::find(tft.textWrites.begin(), tft.textWrites.end(),
                         std::make_tuple(8, 3, std::string("--:--"))) != tft.textWrites.end());
    } else if (test == "coffee_steam") {
        Serial.input = "{\"cpu\":20,\"ram\":40,\"event\":\"coffee\"}\n";
        tickAt(3000);
        assert(state == COFFEE);
        assert(std::any_of(tft.glyphWrites.begin(), tft.glyphWrites.end(), [](const auto &glyph) {
            const auto [x, y, cp] = glyph;
            return x >= 165 && x < 189 && y >= 102 && y < 117 && cp == '~';
        }));
        tft.resetTrace();
        tickAt(3300); // Steam moves while the first coffee pose stays unchanged.
        assert(!tft.glyphWrites.empty());
        assert(tft.rectangles.size() == 1);
        assert(tft.rectangles[0] == std::make_tuple(165, 102, 24, 15, pal[0]));
    } else if (test == "status_keeps_temperature") {
        Serial.input = "{\"cpu\":20,\"ram\":40,\"temp\":56}\n";
        tickAt(3000);
        const auto temperature = std::find_if(tft.textWrites.begin(), tft.textWrites.end(),
            [](const auto &write) { return std::get<2>(write) == "TEMP 56 C"; });
        assert(temperature != tft.textWrites.end());
        const auto [tx, ty, text] = *temperature;
        const int right = tx + int(text.size()) * 12;
        tft.resetTrace();
        Serial.input = "{\"cpu\":20,\"ram\":40,\"temp\":56,\"event\":\"build-success\"}\n";
        tickAt(3100); // Status refresh occurs before the next one-second HUD refresh.
        assert(std::any_of(tft.textWrites.begin(), tft.textWrites.end(),
            [](const auto &write) { return std::get<2>(write) == "BUILD OK"; }));
        assert(!tft.fullClears);
        for (const auto &[x, y, w, h, color] : tft.rectangles)
            assert(x + w <= tx || x >= right || y + h <= ty || y >= ty + 16);
    } else if (test == "mascot_touch") {
        Serial.input = "{\"cpu\":20,\"ram\":40}\n";
        tickAt(3000);
        tap(1500, 3010);
        assert(state == TOUCH && std::string_view(shownFace) == "(・_・!)");
        tft.resetTrace();
        tickAt(3270);
        assert(std::string_view(shownFace) == "(・_・!)");
        tickAt(3440);
        assert(std::string_view(shownFace) == "(>_<)");
        assert(!tft.fullClears);
        tickAt(3950);
        assert(std::string_view(shownFace) == "(＾◡＾)");
        tickAt(4920);
        assert(state == TOUCH && std::string_view(shownFace) == "(^_^)/");
        for (const auto &[x, y, w, h, color] : tft.rectangles)
            assert(x + w <= 210 && y >= 46 && y + h <= 187);
        tickAt(6139);
        assert(state == TOUCH && std::string_view(shownFace) == "(￣_￣)");
        tickAt(6140);
        assert(state == NORMAL); // An idle glance may begin as soon as the touch clip ends.
    } else if (test == "mascot_smoke") {
        Serial.input = "{\"cpu\":20,\"ram\":40}\n";
        tickAt(3000);
        tft.resetTrace();
        tickAt(5000);
        assert(std::string_view(shownFace) == "(<_<)y━･");
        assert(tft.glyphWrites.back() == std::make_tuple(192, 104, uint16_t('.')));
        tft.resetTrace();
        tickAt(5420);
        assert(tft.glyphWrites.size() == 1);
        assert(tft.glyphWrites.back() == std::make_tuple(193, 101, uint16_t(':')));
        assert(tft.rectangles.size() == 1);
        assert(tft.rectangles[0] == std::make_tuple(184, 87, 24, 26, pal[0]));
        assert(!tft.fullClears);
        tickAt(5900);
        assert(std::string_view(shownFace) == "(>_>)y━･");
        tft.resetTrace();
    } else if (test == "mascot_dialogue") {
        assert(sizeof(phrases[0]) / sizeof(phrases[0][0]) >= 24);
        for (const auto &row : phrases) {
            for (const char *phrase : row) {
                assert(phrase && *phrase && strlen(phrase) <= 24);
                assert(std::count_if(std::begin(row), std::end(row),
                                     [phrase](const char *other) { return !strcmp(phrase, other); }) == 1);
            }
        }
        assert(wordColor("[GPU]") == TFT_CYAN);
        assert(wordColor("melting...") == red);
        assert(wordColor("DISK!") == yellow);
        assert(wordColor("Program") == TFT_WHITE);
        assert(wordColor("espresso.") == TFT_MAGENTA);
        Serial.input = "{\"cpu\":20,\"ram\":40,\"disk\":96}\n";
        tickAt(3000);
        tickAt(5000);
        tft.resetTrace();
        talk(5010, NORMAL);
        assert(tft.dialogue.find("Disk is nearly full.") != std::string::npos);
        assert(std::find(tft.textColors.begin(), tft.textColors.end(),
                         std::make_pair(std::string("Disk"), yellow)) != tft.textColors.end());
    } else if (test == "mascot_coffee") {
        Serial.input = "{\"cpu\":20,\"ram\":40,\"event\":\"coffee\"}\n";
        const char *faces[] = {"(・_・) 旦", "(￣_￣)っ旦", "(・o・)っ旦", "(－_－)っ旦",
                               "(－.－) 旦", "(＾◡＾)っ旦", "(^_^) 旦", "(＾◡＾) 旦"};
        const uint32_t times[] = {3000, 3480, 3870, 4230, 4860, 5310, 5760, 6240};
        for (size_t i = 0; i < sizeof(times) / sizeof(times[0]); ++i) {
            tickAt(times[i]);
            assert(state == COFFEE && std::string_view(shownFace) == faces[i]);
        }
        Serial.input = "{\"cpu\":20,\"ram\":40,\"temp\":91,\"event\":\"touch\"}\n";
        tickAt(6500);
        assert(state == HOT && std::string_view(shownFace) == "(;>_<!)");
        tickAt(6770);
        assert(std::string_view(shownFace) == "(;￣Д￣)");
        tap(1500, 6780);
        assert(state == HOT && std::string_view(shownFace) == "(;￣Д￣)");
    } else if (test == "mascot_sleep") {
        Serial.input = "{\"cpu\":20,\"ram\":40,\"idle_sec\":300}\n";
        tickAt(3000);
        tickAt(5000);
        assert(state == SLEEP && std::string_view(shownFace) == "(￣.￣)");
        tickAt(5450);
        assert(std::string_view(shownFace) == "(－.－)");
        tickAt(5900);
        assert(std::string_view(shownFace) == "(－.－) z");
        tickAt(7550);
        assert(std::string_view(shownFace) == "(－.－) zZ");
        Serial.input = "{\"cpu\":20,\"ram\":40,\"idle_sec\":300}\n";
        tickAt(9200);
        assert(std::string_view(shownFace) == "(－.－) zZZ");
        Serial.input = "{\"cpu\":20,\"ram\":40}\n";
        tickAt(9300);
        tickAt(11300);
        assert(state == NORMAL && std::string_view(shownFace) == "(－_・)");
        tickAt(12500);
        assert(std::string_view(shownFace) == "(￣_￣)y━･");
    } else if (test == "music_home") {
        const char *songPacket = "{\"cpu\":0,\"ram\":0,\"track\":\"Alpha - A song\"}\n";
        Serial.input = songPacket;
        tickAt(3000);
        assert(tickerText() == "Alpha - A song" + std::string(34, ' '));
        assert(std::find(tft.bitmaps.begin(), tft.bitmaps.end(), std::make_tuple(8, 25, 8, 8)) !=
               tft.bitmaps.end());

        tft.resetTrace();
        tickAt(3900);
        assert(tickerText().empty());
        Serial.input = songPacket; // A repeated telemetry value must not restart the scroll.
        tickAt(4000);
        assert(tickerText().empty());
        assert(tft.bitmaps.empty() && !tft.fullClears);

        tft.resetTrace();
        Serial.input = "{\"cpu\":0,\"ram\":0,\"track\":\"New\\nSong\"}\n";
        tickAt(4010);
        assert(tickerText() == "New Song" + std::string(40, ' '));

        tft.resetTrace();
        change(1);
        tickAt(4020);
        tickAt(5300);
        assert(tickerText().empty() && tft.bitmaps.empty());
        change(0);
        tickAt(5310);
        assert(tickerText() == "New Song" + std::string(40, ' '));

        tft.resetTrace();
        tickAt(9011); // USB timeout removes the song and restores the divider.
        assert(tickerText().empty());
        assert(std::find(tft.rectangles.begin(), tft.rectangles.end(), std::make_tuple(0, 22, 320, 12, pal[0])) !=
               tft.rectangles.end());
        assert(std::find(tft.textWrites.begin(), tft.textWrites.end(), std::make_tuple(10, 25, std::string(50, '-'))) ==
               tft.textWrites.end());
    } else if (test == "wrap_pages") {
        tickAt(3000);
        change(SETTINGS);
        tickAt(3010);
        assert(std::find(tft.textWrites.begin(), tft.textWrites.end(),
                         std::make_tuple(8, 231, std::string("< 07/07 SETTINGS"))) != tft.textWrites.end());
        change(page + 1);
        tickAt(3020);
        assert(page == 0);
    } else if (test == "logs_and_navigation") {
        Serial.input = "{\"cpu\":3,\"ram\":40,\"clock\":\"12:34\",\"date\":\"Sat 06 Dec\"}\n";
        tickAt(3000);
        change(LOGS);
        tickAt(3010);
        assert(std::any_of(tft.textWrites.begin(), tft.textWrites.end(), [](const auto &write) {
            return std::get<2>(write) == "12:34 SYSTEM OK";
        }));
        tft.resetTrace();
        change(page + 1);
        tickAt(3020);
        assert(std::find(tft.textWrites.begin(), tft.textWrites.end(),
                         std::make_tuple(8, 231, std::string("< 06/07 POWER"))) != tft.textWrites.end());
        assert(std::none_of(tft.textWrites.begin(), tft.textWrites.end(), [](const auto &write) {
            return std::get<2>(write) == "DISK / ROOT";
        }));
        change(page - 1);
        tickAt(3030);
        assert(page == LOGS);
    } else if (test == "partial_system") {
        const char *packet = R"({"cpu":0,"ram":0,"cpu_temp":80})";
        Serial.input = std::string(packet) + '\n';
        tickAt(3000);
        change(1);
        tickAt(3010);
        tft.resetTrace();
        Serial.input = std::string(packet) + '\n';
        tickAt(4000);
        assert(tft.textWrites.empty() && tft.rectangles.empty() && !tft.fullClears);

        Serial.input = "{\"cpu\":0,\"ram\":0,\"cpu_temp\":9}\n";
        tickAt(5000);
        assert(tft.textWrites.size() == 1);
        assert(tft.textWrites[0] == std::make_tuple(10, 120, std::string("CPU 9 C")));
        assert(tft.rectangles.size() == 1);
        assert(tft.rectangles[0] == std::make_tuple(52, 120, 6, 8, pal[0]));

        tft.resetTrace();
        change(2);
        tickAt(5010);
        change(1);
        tickAt(5020);
        assert(std::find(tft.textWrites.begin(), tft.textWrites.end(),
                         std::make_tuple(10, 120, std::string("CPU 9 C"))) != tft.textWrites.end());
    } else if (test == "partial_network") {
        Serial.input = "{\"cpu\":0,\"ram\":0,\"rx_mbps\":1.0,\"tx_mbps\":0.0}\n";
        tickAt(3000);
        change(2);
        tickAt(3010);
        tft.resetTrace();
        Serial.input = "{\"cpu\":0,\"ram\":0,\"rx_mbps\":2.0,\"tx_mbps\":0.0}\n";
        tickAt(4000);
        assert(tft.textWrites.size() == 1);
        assert(tft.textWrites[0] == std::make_tuple(10, 58, std::string("RX 2.00 MB/s")));
        assert(tft.rectangles.size() == 2 && !tft.fullClears);
        assert(tft.rectangles[0] == std::make_tuple(10, 75, 4, 24, pal[0])); // Old peak shrinks.
        assert(tft.rectangles[1] == std::make_tuple(15, 75, 4, 48, pal[3])); // New peak appears.
    } else if (test == "partial_processes") {
        Serial.input = "{\"cpu\":0,\"ram\":0,\"top\":[{\"pid\":1,\"name\":\"A\"},{\"pid\":2,\"name\":\"B\"}]}\n";
        tickAt(3000);
        change(3);
        tickAt(3010);
        tft.resetTrace();
        Serial.input = "{\"cpu\":0,\"ram\":0,\"top\":[{\"pid\":1,\"name\":\"A\"}]}\n";
        tickAt(4000);
        assert(tft.textWrites.empty() && !tft.fullClears);
        assert(tft.rectangles.size() == 1);
        assert(tft.rectangles[0] == std::make_tuple(10, 99, 222, 8, pal[0]));

        tft.resetTrace();
        tickAt(9001); // USB timeout clears the last row and shows the empty state.
        assert(tft.rectangles.size() == 1);
        assert(tft.rectangles[0] == std::make_tuple(10, 78, 222, 8, pal[0]));
        assert(std::find(tft.textWrites.begin(), tft.textWrites.end(),
                         std::make_tuple(115, 110, std::string("NO PROCESS DATA"))) != tft.textWrites.end());
    } else if (test == "missing_gpu") {
        Serial.input = "{\"cpu\":3,\"ram\":40,\"gpu\":null}\n";
        tickAt(3000);
        assert(desired(fakeMillis) == IDLE);
    } else if (test == "long_idle") {
        Serial.input = "{\"cpu\":3,\"ram\":40,\"idle_sec\":90000}\n";
        tickAt(3000);
        assert(desired(fakeMillis) == SLEEP);
    } else if (test == "brightness") {
        Serial.input = "{\"cpu\":3,\"ram\":40,\"brightness\":95}\n";
        tickAt(3000);
        change(SETTINGS);
        touch.pressed = true;
        touch.point = {300, 840}; // First settings row.
        tickAt(3010);
        touch.pressed = false;
        tickAt(3020);
        assert(brightness == 100);
        assert(lastPwm == 255);
    } else if (test == "temperature_header") {
        tickAt(3000);
        change(LOGS);
        tickAt(3010);
        auto temperature = [](const char *text, uint16_t color) {
            return std::find(tft.textWrites.begin(), tft.textWrites.end(), std::make_tuple(310 - int(strlen(text)) * 12, 3, std::string(text))) !=
                   tft.textWrites.end() && std::find(tft.textColors.begin(), tft.textColors.end(),
                   std::make_pair(std::string(text), color)) != tft.textColors.end();
        };
        assert(temperature("TEMP --", pal[2]));
        tft.resetTrace();
        Serial.input = "{\"cpu\":3,\"ram\":40,\"temp\":72}\n";
        tickAt(3020);
        assert(temperature("TEMP 72 C", yellow));
        tickAt(8021);
        assert(temperature("TEMP --", pal[2]));
        assert(std::none_of(tft.textWrites.begin(), tft.textWrites.end(), [](const auto &w) {
            return std::get<2>(w).find("USB:") != std::string::npos;
        }));
    } else if (test == "settings_rows") {
        tickAt(3000);
        change(SETTINGS);
        tickAt(3010);
        assert(tft.settingsLabels == "> BRIGHTNESS\n> WARN %\n> HIGH %\n> NIGHT MODE\n> ORIENTATION\n> REBOOT\n");
        tap(1104, 3020); // Warning threshold.
        assert(warnAt == 65 && highAt == 85);
        tap(1390, 3040); // High threshold.
        assert(warnAt == 65 && highAt == 90);
        assert((prefs.writes == std::vector<std::pair<std::string, int>>{{"warn", 65}, {"high", 90}}));
        tap(1676, 3060); // Night mode.
        assert(night && manualNight && !ESP.restarted);
        tap(1676, 3080); // Wake up first.
        assert(!night);
        tap(1962, 3100); // Flip the display, then use mirrored touch coordinates.
        assert(tft.rotation == 1);
        assert((prefs.writes.back() == std::make_pair(std::string("rotation"), 1)));
        setup();
        assert(tft.rotation == 1);
        tap(4000 - 1962, 3120); // Restore the original landscape orientation.
        assert(tft.rotation == 3);
        tap(2248, 3140); // Restart.
        assert(ESP.restarted);
        assert(prefs.writes.size() == 4); // Night, wake and reboot do not write to flash.
        prefs.putInt("warn", 95);
        prefs.putInt("high", 100);
        setup();
        assert(warnAt == 95 && highAt == 100);
    } else if (test == "night_without_clock") {
        Serial.input = "{\"cpu\":3,\"ram\":40,\"clock\":\"12:34\"}\n";
        tickAt(3000);
        manualNight = true;
        tft.resetTrace();
        tickAt(3010);
        assert(night);
        assert(std::any_of(tft.textWrites.begin(), tft.textWrites.end(), [](const auto &write) {
            return std::get<2>(write) == "Touch to wake";
        }));
        assert(std::none_of(tft.textWrites.begin(), tft.textWrites.end(), [](const auto &write) {
            return std::get<1>(write) >= 34 && std::get<2>(write) == "12:34";
        }));
        tft.resetTrace();
        Serial.input = "{\"cpu\":3,\"ram\":40,\"clock\":\"12:35\"}\n";
        tickAt(4000);
        assert(tft.textWrites.size() == 1 && tft.textWrites[0] == std::make_tuple(8, 3, std::string("12:35")));
        assert(tft.rectangles.empty() && !tft.fullClears);
    } else if (test == "uart_buffer") {
        assert(Serial.started && Serial.rxBytes >= 1024);
        assert(Serial.configuredBeforeBegin);
    } else if (test == "bar_runs") {
        const auto before = tft.printCalls;
        bar(10, 85, 50, 0, 40);
        assert(tft.printCalls - before == 4); // Brackets and two contiguous color runs.
    } else if (test == "boot_alert") {
        Serial.input = "{\"cpu\":3,\"ram\":40,\"vram\":95,\"event\":\"build-failed\"}\n";
        tickAt(3000);
        assert(state == FAILED && talking);
        assert(severity == 2);
        assert(tft.dialogue.find(phrases[FAILED][0]) != std::string::npos);
    } else if (test == "split_packets") {
        Serial.input = "{\"cpu\":3,";
        tickAt(3000);
        assert(!received);
        Serial.input = "\"ram\":40}\r\n";
        tickAt(3010);
        assert(received && m.cpu == 3 && m.ram == 40);
        Serial.input = std::string(5000, 'x') + "\n{\"cpu\":9,\"ram\":41}\n";
        tickAt(3020);
        assert(m.cpu == 9 && m.ram == 41);
    } else {
        assert(false);
    }
}
