#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <tuple>
#include <vector>

using std::max;
using std::min;
#define PROGMEM
#define pgm_read_byte(p) (*(p))
#define pgm_read_word(p) (*(p))
constexpr int OUTPUT = 1, LOW = 0, HIGH = 1, VSPI = 3;
constexpr uint16_t TFT_BLACK = 0, TFT_WHITE = 1, TFT_RED = 2, TFT_GREEN = 3,
                   TFT_YELLOW = 4, TFT_CYAN = 5, TFT_MAGENTA = 6;

inline uint32_t fakeMillis = 0;
inline uint32_t millis() { return fakeMillis; }
inline void delay(unsigned) {}
inline void pinMode(int, int) {}
inline void digitalWrite(int, int) {}
inline int lastPwm = -1;
inline void analogWrite(int, int value) { lastPwm = value; }
inline void randomSeed(unsigned) {}
inline long random(long lo, long) { return lo; }
inline unsigned esp_random() { return 1; }
inline long map(long v, long lo, long hi, long a, long b) {
    return (v - lo) * (b - a) / (hi - lo) + a;
}
template <class T, class L, class H> T constrain(T v, L lo, H hi) {
    return std::clamp(v, static_cast<T>(lo), static_cast<T>(hi));
}

class String : public std::string {
public:
    using std::string::string;
    void toLowerCase() {
        std::transform(begin(), end(), begin(), [](unsigned char ch) { return std::tolower(ch); });
    }
    int indexOf(const char *s) const {
        const auto i = find(s);
        return i == npos ? -1 : static_cast<int>(i);
    }
};

inline struct {
    std::string input;
    size_t readPos = 0, rxBytes = 256;
    bool started = false, configuredBeforeBegin = false;
    void begin(int) { started = true; }
    size_t setRxBufferSize(size_t n) {
        configuredBeforeBegin = !started;
        return rxBytes = n;
    }
    size_t available() const { return input.size() - readPos; }
    int read() {
        const unsigned char result = input.at(readPos++);
        if (readPos == input.size()) { input.clear(); readPos = 0; }
        return result;
    }
} Serial;

inline struct {
    bool restarted = false;
    void restart() { restarted = true; }
} ESP;

struct TFT_eSPI {
    std::vector<std::tuple<int, int, std::string>> textWrites;
    std::vector<std::pair<std::string, uint16_t>> textColors;
    std::vector<std::tuple<int, int, uint16_t>> glyphWrites;
    std::vector<std::tuple<int, int, int, int, uint16_t>> rectangles;
    std::vector<std::tuple<int, int, int, int>> bitmaps;
    int fullClears = 0;
    std::string dialogue, settingsLabels;
    int contentFills = 0, printCalls = 0, x = 0, y = 0;
    uint16_t foreground = 0;
    void init() {}
    int rotation = 0;
    void setRotation(int value) { rotation = value; }
    void setTextFont(int) {}
    void setTextSize(int) {}
    void setTextColor(uint16_t color, uint16_t) { foreground = color; }
    void setCursor(int x_, int y_) { x = x_; y = y_; }
    void print(const char *text) {
        ++printCalls;
        textWrites.emplace_back(x, y, text);
        textColors.emplace_back(text, foreground);
        if (y == 69 && text[0] == '|') dialogue = text;
        if (x == 10 && text[0] == '>' && text[1] == ' ') {
            settingsLabels += text;
            settingsLabels += '\n';
        }
    }
    void drawChar(int x, int y, uint16_t glyph, uint16_t, uint16_t, int) {
        glyphWrites.emplace_back(x, y, glyph);
    }
    void drawFastHLine(int, int, int, uint16_t) {}
    void drawFastVLine(int, int, int, uint16_t) {}
    void drawBitmap(int x, int y, const uint8_t *, int w, int h, uint16_t) {
        bitmaps.emplace_back(x, y, w, h);
    }
    void drawBitmap(int x, int y, const uint8_t *bitmap, int w, int h, uint16_t color, uint16_t) {
        drawBitmap(x, y, bitmap, w, h, color);
    }
    void fillRect(int x, int y, int w, int h, uint16_t color) {
        rectangles.emplace_back(x, y, w, h, color);
        if (x == 0 && y == 34 && w == 320 && h == 184) ++contentFills;
    }
    void fillScreen(uint16_t) { ++fullClears; }
    void resetTrace() {
        textWrites.clear(); textColors.clear(); glyphWrites.clear();
        rectangles.clear(); bitmaps.clear(); fullClears = 0;
    }
    void startWrite() {}
    void endWrite() {}
    uint16_t color565(int, int, int) { return 0; }
};

struct SPIClass {
    SPIClass(int) {}
    void begin(int, int, int, int) {}
};
struct TS_Point { int x = 0, y = 0; };
struct XPT2046_Touchscreen {
    bool pressed = false;
    TS_Point point;
    XPT2046_Touchscreen(int, int) {}
    void begin(SPIClass &) {}
    void setRotation(int) {}
    bool touched() const { return pressed; }
    TS_Point getPoint() const { return point; }
};
struct Preferences {
    std::vector<std::pair<std::string, int>> writes;
    void begin(const char *, bool) {}
    int getInt(const char *key, int fallback) const {
        for (auto it = writes.rbegin(); it != writes.rend(); ++it)
            if (it->first == key)
                return it->second;
        return fallback;
    }
    void putInt(const char *key, int value) { writes.emplace_back(key, value); }
};
