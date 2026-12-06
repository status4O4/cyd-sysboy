// Host-only TFT framebuffer for the SYSBOY documentation screenshots.
// Reuse the hardware stubs but replace their trace-only display and test colors.
#define TFT_eSPI TraceTFT
#define TFT_BLACK traceBlack
#define TFT_WHITE traceWhite
#define TFT_RED traceRed
#define TFT_GREEN traceGreen
#define TFT_YELLOW traceYellow
#define TFT_CYAN traceCyan
#define TFT_MAGENTA traceMagenta
#include "../firmware/tests/firmware_stubs.hpp"
#undef TFT_eSPI
#undef TFT_BLACK
#undef TFT_WHITE
#undef TFT_RED
#undef TFT_GREEN
#undef TFT_YELLOW
#undef TFT_CYAN
#undef TFT_MAGENTA

#include <array>
#include <cassert>
#include <fstream>
#include <iterator>
#include "Fonts/glcdfont.c"

constexpr uint16_t TFT_BLACK = 0x0000, TFT_WHITE = 0xffff, TFT_RED = 0xf800,
                   TFT_GREEN = 0x07e0, TFT_YELLOW = 0xffe0, TFT_CYAN = 0x07ff,
                   TFT_MAGENTA = 0xf81f;

// TFT_eSPI's LOAD_GLCD font uses 5 LSB-first columns plus one blank column;
// drawBitmap() instead uses MSB-first rows, each aligned to a byte.
class TFT_eSPI {
    static constexpr int width = 320, height = 240;
    std::array<uint16_t, width * height> pixels{};
    int x = 0, y = 0, scale = 1;
    uint16_t fg = TFT_WHITE, bg = TFT_BLACK;

    void bitmap(int x0, int y0, const uint8_t *bits, int w, int h,
                uint16_t color, const uint16_t *background) {
        const int stride = (w + 7) / 8;
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i)
                if (bits[j * stride + i / 8] & (0x80 >> (i % 8)))
                    fillRect(x0 + i, y0 + j, 1, 1, color);
                else if (background)
                    fillRect(x0 + i, y0 + j, 1, 1, *background);
    }

public:
    void init() {}
    void setRotation(int rotation) { assert(rotation == 1 || rotation == 3); }
    void setTextFont(int face) { assert(face == 1); }
    void setTextSize(int size) { scale = size; }
    void setTextColor(uint16_t color, uint16_t background) { fg = color; bg = background; }
    void setCursor(int x0, int y0) { x = x0; y = y0; }

    uint16_t color565(int r, int g, int b) {
        return ((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3);
    }
    void fillScreen(uint16_t color) { pixels.fill(color); }
    void fillRect(int x0, int y0, int w, int h, uint16_t color) {
        const int left = max(0, x0), right = min(width, x0 + w);
        if (right <= left)
            return;
        for (int j = max(0, y0); j < min(height, y0 + h); ++j)
            std::fill(pixels.begin() + j * width + left, pixels.begin() + j * width + right, color);
    }
    void drawFastHLine(int x0, int y0, int w, uint16_t color) { fillRect(x0, y0, w, 1, color); }
    void drawFastVLine(int x0, int y0, int h, uint16_t color) { fillRect(x0, y0, 1, h, color); }

    void drawChar(int x0, int y0, uint16_t c, uint16_t color, uint16_t background, int size) {
        // Firmware routes non-ASCII UI glyphs through its own bitmap routines.
        assert(c < 128);
        for (int i = 0; i < 6; ++i) {
            const uint8_t column = i == 5 ? 0 : font[c * 5 + i];
            for (int j = 0; j < 8; ++j)
                if (column & (1 << j))
                    fillRect(x0 + i * size, y0 + j * size, size, size, color);
                else if (color != background)
                    fillRect(x0 + i * size, y0 + j * size, size, size, background);
        }
    }
    void print(const char *text) {
        for (; *text; ++text) {
            if (*text == '\r')
                continue;
            if (*text == '\n' || x + 6 * scale > width) {
                x = 0;
                y += 8 * scale;
                if (*text == '\n')
                    continue;
            }
            drawChar(x, y, static_cast<unsigned char>(*text), fg, bg, scale);
            x += 6 * scale;
        }
    }
    void drawBitmap(int x0, int y0, const uint8_t *bits, int w, int h, uint16_t color) {
        bitmap(x0, y0, bits, w, h, color, nullptr);
    }
    void drawBitmap(int x0, int y0, const uint8_t *bits, int w, int h, uint16_t color, uint16_t background) {
        bitmap(x0, y0, bits, w, h, color, &background);
    }

    void save(const char *file) const {
        std::ofstream out(file, std::ios::binary);
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out << "P6\n" << width << ' ' << height << "\n255\n";
        for (const uint16_t p : pixels) {
            const int r = p >> 11, g = (p >> 5) & 63, b = p & 31;
            out.put(static_cast<char>((r << 3) | (r >> 2)));
            out.put(static_cast<char>((g << 2) | (g >> 4)));
            out.put(static_cast<char>((b << 3) | (b >> 2)));
        }
    }
};

#include "../firmware/src/main.cpp"

int main() {
    setup();
    // Feed one synthetic packet per second through the real UART parser and loop.
    // Historical swings make the rolling peaks and SYSTEM graphs visible.
    for (int second = 1; second <= 66; ++second) {
        int cpu = 12 + (second * 7 % 33) + (second % 15 < 5 ? 20 : 0);
        int gpu = 28 + (second * 3 % 46) + (second % 19 > 10 ? 10 : 0);
        int ram = 43 + (second * 3 % 22);
        if (second == 25) cpu = 87;
        if (second == 32) gpu = 91;
        if (second == 39) ram = 74;
        // Let the display bands settle before taking the screenshots.
        if (second >= 63) { cpu = 24; gpu = 68; ram = 58; }
        char frame[360];
        snprintf(frame, sizeof(frame),
                 "{\"cpu\":%d,\"gpu\":%d,\"ram\":%d,\"temp\":72,\"cpu_temp\":64,\"gpu_temp\":72,"
                 "\"vram\":43,\"cpu_mhz\":4200,\"gpu_mhz\":1860,\"uptime\":27720,"
                 "\"clock\":\"15:48\",\"disk\":72,\"disk_read\":12.4,\"disk_write\":0.8,"
                 "\"track\":\"Massive Attack - Teardrop\"}\n", cpu, gpu, ram);
        fakeMillis = second * 1000;
        Serial.input = frame;
        loop();
    }
    // Finish the in-progress glance and capture the familiar resting face.
    fakeMillis += 700;
    loop();
    assert(page == HOME && state == NORMAL && online(fakeMillis));
    assert(previousPeaks[0] == 87 && previousPeaks[1] == 91 && previousPeaks[2] == 74);
    // Select the approved preview's line from the actual firmware dialogue table.
    const auto &lines = phrases[NORMAL];
    const auto line = std::find_if(std::begin(lines), std::end(lines), [](const char *phrase) {
        return strcmp(phrase, "Coffee break pending.") == 0;
    });
    assert(line != std::end(lines));
    talk(fakeMillis, NORMAL, *line);
    tft.save("home-simulator.ppm");
    change(SYSTEM);
    loop();
    tft.save("system-simulator.ppm");
    change(SETTINGS);
    loop();
    tft.save("settings-simulator.ppm");
}
