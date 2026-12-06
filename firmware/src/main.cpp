#include <Arduino.h>
#include <TFT_eSPI.h>
#include <ArduinoJson.h>
#include <math.h>
#include <Preferences.h>
#include <SPI.h>
#include <XPT2046_Touchscreen.h>
#include <esp_system.h>
#include "glyphs.h"
#include "cyrillic.h"
#include "cjk_strike.h"
#include "dialogues.h"
#include "mascot.h"
#ifndef SYSBOY_ROTATION
#define SYSBOY_ROTATION 3
#endif
TFT_eSPI tft;
SPIClass touchSPI(VSPI);
XPT2046_Touchscreen touch(33, 36);
Preferences prefs;
#ifndef SYSBOY_TOUCH_XMIN
#define SYSBOY_TOUCH_XMIN 200
#define SYSBOY_TOUCH_XMAX 3800
#define SYSBOY_TOUCH_YMIN 200
#define SYSBOY_TOUCH_YMAX 3800
#endif
uint16_t green, yellow, red;
int warnAt = 60, highAt = 85;
int disk = -1;
float diskRead = -1, diskWrite = -1, cpuW = -1, gpuW = -1;
int cpuFan = -1, gpuFan = -1;
constexpr size_t TRACK_CELLS = 128;
uint16_t track[TRACK_CELLS];
size_t trackLength = 0;
char appEvent[24] = "";
int severity = 0;
uint32_t lastNav = 0;
enum Page { HOME, SYSTEM, NETWORK, PROCESSES, LOGS, POWER, SETTINGS, PAGE_COUNT };
enum SettingRow { BRIGHTNESS_ROW, WARN_ROW, HIGH_ROW, NIGHT_ROW, ORIENTATION_ROW, REBOOT_ROW, SETTINGS_ROWS };
constexpr int SETTINGS_TOP = 36, SETTINGS_PITCH = 19;
static_assert(SYSBOY_ROTATION == 1 || SYSBOY_ROTATION == 3, "SYSBOY requires landscape rotation");
int rotation = SYSBOY_ROTATION;
enum class HostOS { Unknown, Linux, Windows };
HostOS hostOS = HostOS::Unknown;
uint32_t nextHostTalk = 0;
int lastHostLine = -1;
char logRows[9][48] = {};
int logColors[9] = {}, logCount = 0;
int page = HOME, brightness = 80;
bool night = false, manualNight = false, dirty = true;
uint32_t lastTouch = 0;
int vram = -1, ct = -1, gt = -1, mhz = -1, gmhz = -1;
long uptime = -1;
float rxRate = -1, txRate = -1;
char logTime[8] = "--:--", iface[20] = "--", topName[6][19] = {};
int topPid[6] = {};
float topCpu[6] = {}, topMem[6] = {};
int topCount = 0;
constexpr int HISTORY_POINTS = 60;
int history[3][HISTORY_POINTS];
int previousPeaks[3] = {-1, -1, -1};
float netHistory[2][HISTORY_POINTS];
int histPos = 0, histCount = 0;
int bands[5] = {-1, -1, -1, -1, -1};
uint32_t bandSince[5] = {};
int bandCandidate[5] = {-1, -1, -1, -1, -1};
void light() { analogWrite(21, (night ? min(brightness, 15) : brightness) * 255 / 100); }

uint16_t pal[4];
static_assert(sizeof(phrases) / sizeof(phrases[0]) == COFFEE + 1, "Dialogue rows must match mascot states");

struct Metrics {
    int cpu = -1, gpu = -1, ram = -1, temp = -1;
    bool idle = false;
} m;
constexpr float SLEEP_AFTER_SECONDS = 300;
State state = BOOT, candidate = BOOT, eventState = NORMAL;
uint32_t bootAt, lastRx, candidateAt, stateAt, eventEnd, nextTalk, talkEnd, nextIdle, nextCoffee, lastHud;
bool received = false, eventActive = false, talking = false;
const FaceClip *idleClip = nullptr;
uint32_t idleAt = 0;
int8_t lastMsg[COFFEE + 1];
bool secretTouch = false, alternatePose = false;
uint16_t visitedMoods = 0;

constexpr FaceFrame secretFrames[] = {
    {"(o_o)/", 220, '?'}, {"(>_<)/", 200, '*', 0, -3}, {"(^_^)/", 400, '+'}, {"(＾◡＾)", 280},
};
constexpr FaceClip secretClip(secretFrames);
char rx[4096];
size_t pos = 0;
bool overflow = false;
char shownFace[96] = "";
const char *shownStatus = nullptr;
bool due(uint32_t now, uint32_t at) { return int32_t(now - at) >= 0; }
bool online(uint32_t now) { return received && now - lastRx <= 5000; }
uint32_t interval(long lo, long hi) { return uint32_t(random(lo, hi + 1)); }
int metric(JsonVariant v, int max) {
    if (!v.is<float>() && !v.is<int>())
        return -1;
    float x = v.as<float>();
    return isfinite(x) && x >= 0 && x <= max ? int(x + 0.5f) : -1;
}
void startEvent(State event, uint32_t now) {
    eventState = event;
    eventActive = true;
    eventEnd = now + (event == TOUCH ? (secretTouch ? secretClip : touchClip).duration() : 6000);
    if (state == event && (event == TOUCH || event == COFFEE))
        stateAt = now;
}
const uint8_t *cjkGlyph(uint16_t cp) {
    for (const auto &range : cjkRanges) {
        if (cp >= range.first && cp <= range.last) {
            const uint8_t *glyph = cjkStrike[range.offset + cp - range.first];
            // Blank entries for unassigned or unavailable characters use the ASCII fallback.
            if (cp == 0x3000)
                return glyph;
            for (int i = 0; i < 18; ++i)
                if (pgm_read_byte(glyph + i))
                    return glyph;
            break;
        }
    }
    return nullptr;
}

uint16_t nextCp(const char *&p);
void packet() {
    StaticJsonDocument<6144> d;
    if (deserializeJson(d, rx))
        return;
    int c = metric(d["cpu"], 100), r = metric(d["ram"], 100);
    if (c < 0 || r < 0)
        return;
    m.cpu = c;
    m.ram = r;
    m.gpu = metric(d["gpu"], 100);
    m.temp = metric(d["temp"], 150);
    const float idleSeconds = d["idle_sec"] | 0.0f;
    m.idle = isfinite(idleSeconds) && idleSeconds >= SLEEP_AFTER_SECONDS;
    vram = metric(d["vram"], 100);
    ct = metric(d["cpu_temp"], 150);
    gt = metric(d["gpu_temp"], 150);
    mhz = metric(d["cpu_mhz"], 20000);
    gmhz = metric(d["gpu_mhz"], 20000);
    uptime = d["uptime"] | -1L;
    rxRate = d["rx_mbps"] | -1.0f;
    txRate = d["tx_mbps"] | -1.0f;
    const char *clock = d["clock"] | "";
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    const bool validTime = strlen(clock) == 5 && digit(clock[0]) && digit(clock[1]) && clock[2] == ':' &&
                           digit(clock[3]) && digit(clock[4]) && clock[0] <= '2' &&
                           (clock[0] != '2' || clock[1] <= '3') && clock[3] <= '5';
    strcpy(logTime, validTime ? clock : "--:--");
    snprintf(iface, sizeof(iface), "%.18s", d["iface"] | "--");
    topCount = 0;
    for (JsonObject o : d["top"].as<JsonArray>()) {
        if (topCount == 6)
            break;
        int i = topCount++;
        snprintf(topName[i], 19, "%.18s", o["name"] | "?");
        topPid[i] = o["pid"] | 0;
        topCpu[i] = o["cpu"] | 0.0f;
        topMem[i] = o["mem"] | 0.0f;
    }
    disk = metric(d["disk"], 100);
    diskRead = d["disk_read"] | -1.0f;
    diskWrite = d["disk_write"] | -1.0f;
    cpuW = d["cpu_w"] | -1.0f;
    gpuW = d["gpu_w"] | -1.0f;
    cpuFan = metric(d["cpu_fan"], 30000);
    gpuFan = metric(d["gpu_fan"], 100);
    const char *song = d["track"] | "";
    trackLength = 0;
    while (*song && trackLength < TRACK_CELLS) {
        uint16_t cp = nextCp(song);
        if (cp < 32 || (cp >= 127 && cp <= 159))
            cp = ' ';
        else if (cp == 0x2013 || cp == 0x2014)
            cp = '-';
        else if (cp >= 127 && !cyrillicGlyph(cp) && !cjkGlyph(cp))
            cp = '?';
        track[trackLength++] = cp;
    }
    while (trackLength && track[trackLength - 1] == ' ')
        --trackLength;
    if (strlen(d["app_event"] | ""))
        snprintf(appEvent, sizeof(appEvent), "%.23s", d["app_event"] | "");
    received = true;
    lastRx = millis();
    const char *name = d["os"] | "";
    const HostOS reported = !strcmp(name, "linux") ? HostOS::Linux
                          : !strcmp(name, "windows") ? HostOS::Windows : HostOS::Unknown;
    if (reported != hostOS) {
        hostOS = reported;
        nextHostTalk = lastRx;
        lastHostLine = -1;
    }
    const char *e = d["event"] | "";
    if (!strcmp(e, "build-success"))
        startEvent(SUCCESS, lastRx);
    else if (!strcmp(e, "build-failed"))
        startEvent(FAILED, lastRx);
    else if (!strcmp(e, "coffee"))
        startEvent(COFFEE, lastRx);
    else if (!strcmp(e, "sleep"))
        startEvent(SLEEP, lastRx);
    else if (!strcmp(e, "touch"))
        startEvent(TOUCH, lastRx);
    else if (!strcmp(e, "wake") || !strcmp(e, "resume"))
        eventActive = false;
    if (d["brightness"].is<int>()) {
        const int requested = constrain(d["brightness"].as<int>(), 10, 100);
        if (requested != brightness) {
            brightness = requested;
            light();
            if (page == SETTINGS && !night)
                dirty = true;
        }
    }
}
void serialRead() {
    while (Serial.available()) {
        char c = Serial.read();
        if (c == '\n') {
            if (!overflow) {
                rx[pos] = 0;
                packet();
            }
            pos = 0;
            overflow = false;
        } else if (c != '\r') {
            if (pos < sizeof(rx) - 1)
                rx[pos++] = c;
            else
                overflow = true;
        }
    }
}
State desired(uint32_t now) {
    if (!received && now - bootAt < 4000)
        return BOOT;
    if (!online(now))
        return OFFLINE;
    if (m.temp >= (state == HOT ? 78 : 85))
        return HOT;
    if (eventActive && !due(now, eventEnd) && eventState == TOUCH)
        return TOUCH;
    if (m.ram >= (state == RAM_HIGH ? 85 : 92))
        return RAM_HIGH;
    if (m.cpu >= (state == CPU_HIGH ? 70 : 85))
        return CPU_HIGH;
    if (m.gpu >= (state == GPU_HIGH ? 70 : 85))
        return GPU_HIGH;
    if (eventActive && !due(now, eventEnd))
        return eventState;
    if (m.idle)
        return SLEEP;
    return m.cpu < 10 && m.gpu < 10 ? IDLE : NORMAL;
}
// Read exactly one UTF-8 scalar. The small display fonts use BMP glyphs only.
uint16_t nextCp(const char *&p) {
    const uint8_t lead = *p++;
    if (lead < 128)
        return lead;
    const int count = lead >= 0xc2 && lead <= 0xdf ? 1
                    : lead >= 0xe0 && lead <= 0xef ? 2
                    : lead >= 0xf0 && lead <= 0xf4 ? 3 : 0;
    if (!count)
        return '?';
    uint32_t cp = lead & (0x7f >> (count + 1));
    for (int i = 0; i < count; ++i) {
        const uint8_t byte = *p;
        if ((byte & 0xc0) != 0x80)
            return '?';
        ++p;
        cp = (cp << 6) | (byte & 0x3f);
    }
    if ((count == 2 && cp < 0x800) || cp > 0xffff || (cp >= 0xd800 && cp <= 0xdfff))
        return '?';
    return cp;
}
void faceGlyph(uint16_t cp, int x, int y, int scale) {
    if (cp < 128) {
        tft.drawChar(x + 3, y, cp, pal[3], pal[0], scale);
        return;
    }
    if (cp == 0x0414) { // Cyrillic D
        const uint8_t rows[] = {0x18, 0x28, 0x28, 0x48, 0x48, 0x7E, 0x42, 0};
        for (int j = 0; j < 8; j++)
            for (int i = 0; i < 8; i++)
                if (rows[j] & (128 >> i))
                    tft.fillRect(x + i * scale, y + j * scale, scale, scale, pal[3]);
        return;
    }
    for (size_t k = 0; k < sizeof(glyphs) / sizeof(glyphs[0]); k++) {
        if (pgm_read_word(&glyphs[k].cp) != cp)
            continue;
        for (int j = 0; j < 8; j++) {
            uint8_t b = pgm_read_byte(&glyphs[k].rows[j]);
            for (int i = 0; i < 8; i++)
                if (b & (128 >> i))
                    tft.fillRect(x + i * scale, y + j * scale, scale, scale, pal[3]);
        }
        return;
    }
    tft.drawChar(x + 3, y, '?', pal[3], pal[0], scale);
}
void textAt(int x, int y, const char *s, int size = 1, int color = 3) {
    tft.setTextFont(1);
    tft.setTextSize(size);
    tft.setTextColor(pal[color], pal[0]);
    tft.setCursor(x, y);
    tft.print(s);
}
void center(int y, const char *s, int size = 1, int color = 3) {
    textAt((320 - int(strlen(s)) * 6 * size) / 2, y, s, size, color);
}
// HOME regions share these edges so partial updates cannot erase their neighbors.
constexpr int MASCOT_W = 210, STAGE_TOP = 87, STAGE_BOTTOM = 150;
constexpr int METRIC_X = 222, DISK_Y = 195;

void clearTalk() {
    tft.fillRect(0, 46, MASCOT_W, STAGE_TOP - 46, pal[0]);
    talking = false;
}
void colored(int x, int y, const char *s, uint16_t c);
uint16_t wordColor(const char *text) {
    struct Highlight {
        uint16_t color;
        const char *words;
    };
    static constexpr Highlight groups[] = {
        {TFT_MAGENTA, "coffee caffeine espresso mug"},
        {TFT_RED, "error errors fail failed failure hot heat melting fire thermal alert lost"},
        {TFT_YELLOW, "warning warnings busy pressure cooling fans disk full timeout"},
        {TFT_GREEN, "success works ready victory passed approved green online unlocked"},
        {TFT_CYAN, "cpu gpu ram vram linux windows usb nvidia steam arch esp32 compiler shaders threads memory network mpris"},
    };
    const auto alphaNum = [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    };
    while (*text && !alphaNum(*text))
        ++text;
    size_t length = strlen(text);
    while (length && !alphaNum(text[length - 1]))
        --length;
    char word[25];
    if (!length || length >= sizeof(word))
        return TFT_WHITE;
    for (size_t i = 0; i < length; ++i)
        word[i] = text[i] >= 'A' && text[i] <= 'Z' ? text[i] + ('a' - 'A') : text[i];
    word[length] = '\0';
    for (const Highlight &group : groups) {
        const char *keyword = group.words;
        while (keyword) {
            if (!strncmp(keyword, word, length) && (keyword[length] == ' ' || keyword[length] == '\0'))
                return group.color;
            const char *separator = strchr(keyword, ' ');
            keyword = separator ? separator + 1 : nullptr;
        }
    }
    return TFT_WHITE;
}

const char *contextPhrase(State s) {
    if (s != NORMAL && s != IDLE)
        return nullptr;
    if (appEvent[0]) {
        const char *msg = !strcmp(appEvent, "steam") ? "Steam is awake."
                        : hostOS == HostOS::Linux && !strcmp(appEvent, "pacman") ? "Arch update time."
                                                      : nullptr;
        appEvent[0] = 0;
        if (msg)
            return msg;
    }
    if (random(0, 3) != 0)
        return nullptr;
    if (disk >= 90)
        return "Disk is nearly full.";
    if (rxRate >= 20 || txRate >= 20)
        return "Network is busy.";
    if (uptime >= 86400)
        return "Have you slept at all?";
    if (trackLength)
        return "Music and coffee?";
    return nullptr;
}

uint32_t chatterDelay(State s) {
    constexpr long base = 60000;
    if (s == OFFLINE || s == HOT || s == SLEEP)
        return interval(base * 2, base * 4);
    if (s == IDLE)
        return interval(base, base * 3);
    return interval(base / 2, base * 2);
}

void talk(uint32_t now, State s, const char *msg = nullptr) {
    if (!msg)
        msg = contextPhrase(s);
    if (!msg) {
        int i = random(0, PHRASES_PER_STATE);
        if (i == lastMsg[s])
            i = (i + 1) % PHRASES_PER_STATE;
        lastMsg[s] = i;
        msg = phrases[s][i];
    }
    char top[32], mid[32], bottom[32];
    const int w = 26;
    top[0] = bottom[0] = '+';
    for (int j = 1; j <= w; j++)
        top[j] = bottom[j] = '-';
    top[w + 1] = bottom[w + 1] = '+';
    top[w + 2] = bottom[w + 2] = 0;
    bottom[13] = 'v';
    snprintf(mid, sizeof(mid), "| %-24.24s |", msg);
    clearTalk();
    constexpr int bubbleX = (MASCOT_W - 28 * 6) / 2;
    textAt(bubbleX, 59, top, 1, 2);
    textAt(bubbleX, 69, mid);
    textAt(bubbleX, 79, bottom, 1, 2);
    for (int a = 2; a < 26;) {
        if (mid[a] == ' ') {
            a++;
            continue;
        }
        int b = a;
        while (b < 26 && mid[b] != ' ')
            b++;
        char word[25];
        memcpy(word, mid + a, b - a);
        word[b - a] = 0;
        const uint16_t color = wordColor(word);
        if (color != TFT_WHITE)
            colored(bubbleX + a * 6, 69, word, color);
        a = b;
    }
    talking = true;
    talkEnd = now + interval(4000, 7000);
    nextTalk = now + chatterDelay(state);
}
const char *situationalLine(uint32_t now) {
    static bool initialized = false, music = false, diskFull = false, busyNet = false, midnight = false;
    static bool hasSpoken = false;
    static uint32_t lastSpoken = 0;
    if (!online(now)) {
        initialized = false;
        return nullptr;
    }
    const bool playing = trackLength != 0;
    const bool crowded = disk >= (diskFull ? 85 : 90);
    const float limit = busyNet ? 12.0f : 20.0f;
    const bool network = rxRate >= limit || txRate >= limit;
    const bool witchingHour = !strcmp(logTime, "00:00");
    const char *line = nullptr;
    if (initialized) {
        if (crowded && !diskFull)
            line = "Disk is nearly full.";
        else if (network && !busyNet)
            line = "Network just woke up.";
        else if (playing && !music)
            line = "Now playing. Nice.";
        else if (witchingHour && !midnight)
            line = "Midnight kernel club.";
    }
    initialized = true;
    music = playing;
    diskFull = crowded;
    busyNet = network;
    midnight = witchingHour;
    if (!line || talking || (state != NORMAL && state != IDLE) || page != HOME || night ||
        (hasSpoken && now - lastSpoken < 25000))
        return nullptr;
    hasSpoken = true;
    lastSpoken = now;
    return line;
}

bool calm(State s) { return s == NORMAL || s == IDLE; }

const char *hostLine(uint32_t now) {
    if (hostOS == HostOS::Unknown || !online(now) || !calm(state) || talking || !due(now, nextHostTalk))
        return nullptr;
    constexpr const char *lines[][4] = {
        {"Linux link is live.", "Linux and coffee?", "Linux keeps humming.", "Linux at the helm."},
        {"Windows link is live.", "Windows and coffee?", "Windows on the wire.", "Windows at the helm."},
    };
    int i = random(0, 4);
    if (i == lastHostLine)
        i = (i + 1) % 4;
    lastHostLine = i;
    nextHostTalk = now + interval(120000, 240000);
    return lines[hostOS == HostOS::Windows][i];
}

void updateIdleAnimation(uint32_t now) {
    if (!calm(state)) {
        idleClip = nullptr;
        return;
    }
    if (idleClip && idleClip->at(now - idleAt))
        return;
    idleClip = nullptr;

    if (due(now, nextCoffee)) {
        nextCoffee = now + interval(30000, 90000);
        if (severity == 0) {
            idleClip = &coffeeClip;
            idleAt = now;
            return;
        }
    }
    if (due(now, nextIdle)) {
        idleClip = &glanceClip;
        idleAt = now;
        nextIdle = now + interval(5000, 15000);
    }
}

FacePose poseAt(uint32_t now) {
    const Mood &mood = moods[state];
    const FacePose rest(mood.rest);
    if (calm(state)) {
        const FacePose *pose = idleClip ? idleClip->at(now - idleAt) : nullptr;
        return pose ? *pose : rest;
    }
    const uint32_t elapsed = now - stateAt;
    if (state == TOUCH && secretTouch) {
        if (const FacePose *pose = secretClip.at(elapsed))
            return *pose;
    }
    if (mood.intro) {
        if (const FacePose *pose = mood.intro->at(elapsed))
            return *pose;
    }
    if (state == SLEEP)
        return *sleepClip.at((elapsed - sleepIntroClip.duration()) % sleepClip.duration());
    if (alternatePose) {
        switch (state) {
        case CPU_HIGH: return FacePose("(>_>;)");
        case GPU_HIGH: return FacePose("(●o●;)");
        case RAM_HIGH: return FacePose("(・_・;)");
        case OFFLINE: return FacePose("(<_<?)");
        case SUCCESS: return FacePose("(^_^)/");
        case FAILED: return FacePose("(╥﹏╥)");
        default: break;
        }
    }
    return rest;
}

State visualState() { return idleClip == &coffeeClip && calm(state) ? COFFEE : state; }

void renderSmoke(uint32_t now, bool faceRedrawn) {
    // These glyphs start just after the cigarette in the eight-cell calm faces.
    constexpr int x = 184, y = STAGE_TOP, stepMs = mascotTiming(280), cycleSteps = 10;
    static constexpr char glyphs[] = ".:~~.";
    static int shown = -1;
    int frame = -1;
    if (calm(state) && (!idleClip || idleClip == &glanceClip)) {
        const int phase = ((now - stateAt) / stepMs) % cycleSteps;
        if (phase < int(sizeof(glyphs) - 1))
            frame = phase;
    }
    if (!faceRedrawn && frame == shown)
        return;
    if (!faceRedrawn && shown >= 0)
        tft.fillRect(x, y, MASCOT_W - x - 2, 26, pal[0]);
    shown = frame;
    if (frame >= 0) {
        const uint16_t color = frame < 2 ? pal[3] : frame < 4 ? pal[2] : pal[1];
        tft.drawChar(x + 8 + frame, y + 17 - 3 * frame, glyphs[frame], color, color, 1);
        if (frame == 2 || frame == 3)
            tft.drawChar(x + 2 + frame, y + 18 - 2 * frame, '.', pal[2], pal[2], 1);
    }
}

void renderSteam(uint32_t now, int cupX, bool faceRedrawn) {
    // The steam box ends before the highest coffee pose.
    constexpr int top = 102, bottom = 117;
    static int shownFrame = -1, shownX = -1;
    const uint32_t startedAt = state == COFFEE ? stateAt : idleAt;
    const int frame = cupX >= 0 ? ((now - startedAt) / mascotTiming(200)) % 4 : -1;
    if (!faceRedrawn && frame == shownFrame && cupX == shownX)
        return;
    if (!faceRedrawn && shownFrame >= 0)
        tft.fillRect(shownX, top, 24, bottom - top, pal[0]);
    shownFrame = frame;
    shownX = cupX;
    if (frame >= 0) {
        static constexpr int curlX[] = {7, 5, 6, 9};
        static constexpr char wisps[] = "'.:'";
        tft.drawChar(cupX + curlX[frame], top + 7 - 2 * frame, '~', pal[3], pal[3], 1);
        tft.drawChar(cupX + 15 - (frame % 2) * 2, top + 3 + frame % 2, wisps[frame], pal[2], pal[2], 1);
    }
}

uint16_t accentColor(State s) {
    switch (s) {
    case SUCCESS: return green;
    case FAILED: case HOT: return red;
    case CPU_HIGH: case GPU_HIGH: case RAM_HIGH: return yellow;
    case TOUCH: return TFT_CYAN;
    default: return pal[2];
    }
}

void renderAccent(char mark, int faceRight, State visual, bool faceRedrawn) {
    constexpr int y = 94, width = 12, height = 16;
    static char shown = 0;
    static int shownX = 0;
    static uint16_t shownColor = 0;
    const int x = min(faceRight + 4, MASCOT_W - width);
    const uint16_t color = accentColor(visual);
    if (!faceRedrawn && mark == shown && (!mark || (x == shownX && color == shownColor)))
        return;
    if (!faceRedrawn && shown)
        tft.fillRect(shownX, y, width, height, pal[0]);
    shown = mark;
    shownX = x;
    shownColor = color;
    if (mark)
        tft.drawChar(x, y, mark, color, color, 2);
}

void renderFace(uint32_t now) {
    static int cupX = -1, faceRight = 0;
    static int shownDX = 0, shownY = 0;
    const State visual = visualState();
    const FacePose pose = poseAt(now);
    const int y = (visual == COFFEE ? 119 : 113) + pose.dy;
    const char *f = pose.text;
    const bool faceRedrawn = strcmp(shownFace, f) != 0 || shownDX != pose.dx || shownY != y;
    if (faceRedrawn) {
        strncpy(shownFace, f, sizeof(shownFace) - 1);
        shownDX = pose.dx;
        shownY = y;
        tft.fillRect(0, STAGE_TOP, MASCOT_W, STAGE_BOTTOM - STAGE_TOP, pal[0]);
        cupX = -1;
        int count = 0;
        const char *p = f;
        while (*p) {
            nextCp(p);
            count++;
        }
        const int scale = count * 24 + 6 <= MASCOT_W ? 3 : 2;
        const int pitch = 8 * scale;
        int x = (MASCOT_W - count * pitch) / 2 + pose.dx;
        p = f;
        while (*p) {
            const uint16_t cp = nextCp(p);
            if (visual == COFFEE && cp == 0x65E6) // Cup glyph: 旦
                cupX = x;
            faceGlyph(cp, x, y, scale);
            x += pitch;
        }
        faceRight = x;
    }
    renderAccent(pose.mark, faceRight, visual, faceRedrawn);
    renderSmoke(now, faceRedrawn);
    renderSteam(now, cupX, faceRedrawn);
    const char *status =
        severity == 1 && (visual == NORMAL || visual == IDLE || visual == COFFEE)   ? "MODERATE LOAD"
        : severity == 2 && (visual == NORMAL || visual == IDLE || visual == COFFEE) ? "HIGH LOAD"
                                                                                    : moods[visual].name;
    static int oldSeverity = -1;
    if (shownStatus != status || oldSeverity != severity) {
        constexpr int statusY = 157, textHeight = 8;
        oldSeverity = severity;
        tft.fillRect(0, statusY, MASCOT_W, textHeight, pal[0]);
        colored((MASCOT_W - int(strlen(status)) * 6) / 2, statusY, status,
                severity == 2   ? red
                : severity == 1 ? yellow
                                : TFT_WHITE);
        shownStatus = status;
    }
}

void rule(int y) { center(y, "--------------------------------------------------", 1, 2); }
void colored(int x, int y, const char *s, uint16_t c) {
    tft.setTextFont(1);
    tft.setTextSize(1);
    tft.setTextColor(c, pal[0]);
    tft.setCursor(x, y);
    tft.print(s);
}
void updateBand(int i, int v, uint32_t now) {
    if (v < 0) {
        bands[i] = bandCandidate[i] = -1;
        return;
    }
    int old = bands[i];
    int b = v >= highAt ? 2 : v >= warnAt ? 1 : 0;
    if (old == 2 && v >= highAt - 5)
        b = 2;
    else if (old >= 1 && v >= warnAt - 5 && b == 0)
        b = 1;
    if (old < 0) {
        bands[i] = b;
        return;
    }
    if (b != bandCandidate[i]) {
        bandCandidate[i] = b;
        bandSince[i] = now;
    }
    if (now - bandSince[i] >= 1500)
        bands[i] = b;
}
int barFill(int v, int len) { return v < 0 ? 0 : (min(v, 100) * len + 50) / 100; }
uint16_t barColor(int i) { return bands[i] == 2 ? red : bands[i] == 1 ? yellow : green; }

void bar(int x, int y, int v, int i, int len = 10) {
    constexpr int MAX_BAR = 40;
    len = constrain(len, 0, MAX_BAR);
    const int n = barFill(v, len);
    const uint16_t c = barColor(i);
    char run[MAX_BAR + 1];
    textAt(x, y, "[");
    if (n > 0) {
        memset(run, '#', n);
        run[n] = '\0';
        colored(x + 6, y, run, c);
    }
    if (n < len) {
        memset(run, '.', len - n);
        run[len - n] = '\0';
        colored(x + 6 * (n + 1), y, run, pal[1]);
    }
    textAt(x + 6 * (len + 1), y, "]");
}
struct MeterBar {
    int cells = 0;
    uint16_t color = 0;

    void draw(int x, int y, int value, int i, int width, bool force) {
        const int nextCells = barFill(value, width);
        const uint16_t nextColor = barColor(i);
        if (force || nextCells != cells || (nextCells && nextColor != color)) {
            bar(x, y, value, i, width);
            cells = nextCells;
            color = nextColor;
        }
    }
};
const char *pages[] = {"HOME", "SYSTEM", "NETWORK", "PROCESSES", "LOGS",
                       "POWER", "SETTINGS"};
static_assert(sizeof(pages) / sizeof(pages[0]) == PAGE_COUNT, "Page names must match the navigation order");
void headerIndicators(uint32_t now, bool force = false) {
    static char shownTime[sizeof(logTime)] = "";
    const char *value = online(now) ? logTime : "--:--";
    if (force || strcmp(shownTime, value)) {
        strcpy(shownTime, value);
        textAt(8, 3, value, 2);
    }
    static int shownTemp = -2;
    const int temp = online(now) ? m.temp : -1;
    if (force || temp != shownTemp) {
        char label[16];
        if (temp < 0)
            strcpy(label, "TEMP --");
        else
            snprintf(label, sizeof(label), "TEMP %d C", temp);
        if (!force)
            tft.fillRect(190, 3, 122, 16, pal[0]);
        const uint16_t foreground = temp >= 85 ? red : temp >= 70 ? yellow : temp < 0 ? pal[2] : green;
        tft.setTextFont(1);
        tft.setTextSize(2);
        tft.setTextColor(foreground, pal[0]);
        tft.setCursor(310 - int(strlen(label)) * 12, 3);
        tft.print(label);
        shownTemp = temp;
    }
}
void header(uint32_t now) {
    headerIndicators(now, true);
    if (page != HOME || night)
        rule(25);
}
void drawCjk(int x, int y, const uint8_t *packed, uint16_t color) {
    uint8_t pixels[24];
    for (int i = 0, j = 0; i < 18; i += 3, j += 4) {
        const uint8_t a = pgm_read_byte(packed + i);
        const uint8_t b = pgm_read_byte(packed + i + 1);
        const uint8_t c = pgm_read_byte(packed + i + 2);
        pixels[j] = a;
        pixels[j + 1] = b & 0xf0;
        pixels[j + 2] = uint8_t(b << 4 | c >> 4);
        pixels[j + 3] = uint8_t(c << 4);
    }
    tft.drawBitmap(x, y, pixels, 12, 12, color, pal[0]);
}

void musicTicker(uint32_t now, bool force = false) {
    constexpr int x = 22, y = 25, top = 22, height = 12, cell = 6, columns = (320 - x - 10) / cell, gap = 6;
    constexpr uint16_t tint = TFT_CYAN;
    constexpr uint32_t firstPauseMs = 1000, stepMs = 180;
    static const uint8_t note[] PROGMEM = {
        0x08, 0x0C, 0x0A, 0x08, 0x38, 0x78, 0x70, 0x00,
    };
    static uint16_t shown[TRACK_CELLS];
    static uint8_t widths[TRACK_CELLS];
    static size_t shownLength = 0, offset = 0;
    static bool scroll = false, wide = false;
    static uint32_t nextStep = 0;
    const size_t length = online(now) ? trackLength : 0;
    const bool playing = length != 0;
    const bool wasPlaying = shownLength != 0;
    const bool wasWide = wide;
    if (force || shownLength != length || memcmp(shown, track, length * sizeof(track[0]))) {
        memcpy(shown, track, length * sizeof(track[0]));
        shownLength = length;
        int cells = 0;
        for (size_t i = 0; i < length; ++i) {
            widths[i] = shown[i] >= 0x3000 && cjkGlyph(shown[i]) ? 2 : 1;
            cells += widths[i];
        }
        wide = cells != int(length);
        scroll = cells > columns;
        offset = 0;
        nextStep = now + firstPauseMs;
        if (force || playing != wasPlaying) {
            if (!force)
                tft.fillRect(0, top, 320, height, pal[0]);
            if (playing)
                tft.drawBitmap(8, y, note, 8, 8, tint);
        }
        if (!playing)
            return;
    } else {
        if (!scroll || !due(now, nextStep))
            return;
        offset = (offset + 1) % (length + gap);
        nextStep = now + stepMs;
    }

    if (!force && wasPlaying && (wide || wasWide))
        tft.fillRect(x, top, columns * cell, height, pal[0]);
    char ascii[columns + 1];
    int run = 0;
    int column = 0;
    for (size_t i = 0; column < columns; ++i) {
        const size_t pos = scroll ? (offset + i) % (length + gap) : i;
        const uint16_t cp = pos < length ? shown[pos] : ' ';
        const bool doubleWidth = pos < length && widths[pos] == 2;
        if (cp < 127 || (doubleWidth && column + 2 > columns)) {
            ascii[run++] = doubleWidth ? ' ' : char(cp);
            ++column;
            continue;
        }
        if (run) {
            ascii[run] = '\0';
            colored(x + (column - run) * cell, y, ascii, tint);
            run = 0;
        }
        if (doubleWidth)
            drawCjk(x + column * cell, top, cjkGlyph(cp), tint);
        else
            tft.drawBitmap(x + column * cell, y, cyrillicGlyph(cp), 5, 8, tint, pal[0]);
        column += doubleWidth ? 2 : 1;
    }
    if (run) {
        ascii[run] = '\0';
        colored(x + (column - run) * cell, y, ascii, tint);
    }
}

void footer() {
    char b[40];
    if (page == HOME && !night)
        tft.drawFastHLine(8, 221, 304, pal[1]);
    else
        rule(218);
    snprintf(b, sizeof(b), "< %02d/%02d %s", page + 1, PAGE_COUNT, pages[page]);
    textAt(8, 231, b);
    textAt(268, 231, "SWIPE >", 1, 2);
}
// Keep only the rendered HOME values. A full redraw bypasses the cache.
struct HomeHud {
    int values[3] = {}, peaks[3] = {}, used = 0;
    MeterBar bars[4];
    struct Rate { char text[13] = {}; uint16_t color = 0; } rates[2];

    void draw(uint32_t now, bool force) {
        const bool ok = online(now);
        const int load[] = {m.cpu, m.gpu, m.ram};
        for (int i = 0; i < 3; ++i) {
            const int y = 50 + i * 45;
            const int value = ok ? load[i] : -1;
            const int peak = ok ? previousPeaks[i] : -1;
            char number[8], label[14];
            if (force || values[i] != value) {
                percent(number, sizeof(number), value);
                snprintf(label, sizeof(label), "%-5s", number);
                textAt(METRIC_X, y + 11, label);
                values[i] = value;
            }
            if (force || peaks[i] != peak) {
                percent(number, sizeof(number), peak);
                snprintf(label, sizeof(label), "/ %-4s", number);
                colored(METRIC_X + 30, y + 11, label, pal[2]);
                peaks[i] = peak;
            }
            bars[i].draw(METRIC_X, y + 23, value, i, 12, force);
        }
        const int usage = ok ? disk : -1;
        if (force || usage != used) {
            char number[8], label[16];
            percent(number, sizeof(number), usage);
            snprintf(label, sizeof(label), "DISK %-4s", number);
            textAt(8, DISK_Y, label);
            used = usage;
        }
        bars[3].draw(68, DISK_Y, usage, 4, 37, force);
        rate(0, 74, "R", ok ? diskRead : -1, TFT_CYAN, force);
        rate(1, 190, "W", ok ? diskWrite : -1, TFT_MAGENTA, force);
    }

  private:
    static void percent(char *out, size_t size, int value) {
        if (value < 0)
            strcpy(out, "--");
        else
            snprintf(out, size, "%d%%", value);
    }

    void rate(int i, int x, const char *label, float speed, uint16_t activeColor, bool force) {
        char value[24] = "--", padded[13];
        const bool valid = isfinite(speed) && speed >= 0;
        if (valid)
            snprintf(value, sizeof(value), "%.1f MB/s", min(speed, 99999.0f));
        snprintf(padded, sizeof(padded), "%-12.12s", value);
        const uint16_t color = valid && speed > 0 ? activeColor : pal[2];
        Rate &shown = rates[i];
        if (force || shown.color != color) {
            colored(x, 208, label, color);
            shown.color = color;
        }
        if (force || strcmp(shown.text, padded)) {
            colored(x + 12, 208, padded, pal[2]);
            strcpy(shown.text, padded);
        }
    }
};
HomeHud homeHud;

// These pages share one cache: changing page or waking always calls redraw().
// Text uses the fixed 6x8 font with opaque background; only a shortened tail needs clearing.
struct PartialPage {
    char labels[11][52] = {};
    uint16_t colors[11] = {};
    uint8_t heights[3][HISTORY_POINTS] = {};
    MeterBar bars[4];
    bool force = false;

    void text(int slot, int x, int y, const char *value, uint16_t color) {
        char *previous = labels[slot];
        const size_t limit = min(int(sizeof(labels[0]) - 1), (320 - x) / 6);
        if (!force && colors[slot] == color && !strncmp(previous, value, limit))
            return;
        const size_t length = strnlen(value, limit);
        const size_t oldLength = force ? 0 : strlen(previous);
        if (length < oldLength)
            tft.fillRect(x + length * 6, y, (oldLength - length) * 6, 8, pal[0]);
        memcpy(previous, value, length);
        previous[length] = '\0';
        colors[slot] = color;
        if (length)
            colored(x, y, previous, color);
    }

    void graph(int x, int y, int w, int h, bool network, int idx) {
        float peak = network ? 0.1f : 100.0f;
        if (network) {
            for (int j = 0; j < histCount; j++) {
                const float v = netHistory[idx][j];
                if (isfinite(v))
                    peak = max(peak, v);
            }
        }
        const int bottom = y + h;
        const int columnWidth = max(1, w / HISTORY_POINTS - 1);
        int sample = (histPos - histCount + HISTORY_POINTS) % HISTORY_POINTS;
        for (int j = 0; j < HISTORY_POINTS; j++) {
            int height = 0;
            if (j < histCount) {
                const float value = network ? netHistory[idx][sample] : history[idx][sample];
                if (isfinite(value) && value > 0)
                    height = int(constrain(value * h / peak, 0.0f, float(h)));
                if (++sample == HISTORY_POINTS)
                    sample = 0;
            }
            const int oldHeight = force ? 0 : heights[idx][j];
            if (height != oldHeight) {
                const int columnX = x + j * w / HISTORY_POINTS;
                tft.fillRect(columnX, bottom - max(height, oldHeight), columnWidth,
                             abs(height - oldHeight), height > oldHeight ? pal[3] : pal[0]);
            }
            heights[idx][j] = height;
        }
        if (force)
            tft.drawFastHLine(x, bottom, w, pal[2]);
    }
};

void drawSystem(PartialPage &view, bool ok) {
    char b[80];
    const int values[] = {m.cpu, m.gpu, m.ram, vram};
    const char *names[] = {"CPU", "GPU", "RAM", "VRAM"};
    for (int i = 0; i < 4; i++) {
        const int y = 40 + i * 19;
        const int value = ok ? values[i] : -1;
        if (view.force)
            textAt(10, y, names[i]);
        view.bars[i].draw(64, y, value, i, 24, view.force);
        if (value < 0)
            strcpy(b, "--");
        else
            snprintf(b, sizeof(b), "%d%%", value);
        view.text(i, 260, y, b, pal[3]);
    }
    const int temperatures[] = {ok ? ct : -1, ok ? gt : -1};
    for (int i = 0; i < 2; i++) {
        const int value = temperatures[i];
        if (value < 0)
            snprintf(b, sizeof(b), "%s --", names[i]);
        else
            snprintf(b, sizeof(b), "%s %d C", names[i], value);
        view.text(4 + i, 10 + i * 155, 120, b,
                  value >= 85 ? red : value >= 70 ? yellow : value < 0 ? pal[2] : green);
    }
    snprintf(b, sizeof(b), "MHz CPU %d / GPU %d", ok ? mhz : -1, ok ? gmhz : -1);
    view.text(6, 10, 136, b, pal[3]);
    if (ok && uptime >= 0)
        snprintf(b, sizeof(b), "UP %ldh %02ldm", uptime / 3600, uptime / 60 % 60);
    else
        strcpy(b, "UP --");
    view.text(7, 10, 151, b, pal[3]);
    for (int i = 0; i < 3; i++) {
        int sum = 0, count = 0, peak = 0;
        for (int j = 0; j < histCount; j++) {
            const int v = history[i][j];
            if (v >= 0) {
                sum += v;
                count++;
                peak = max(peak, v);
            }
        }
        if (count)
            snprintf(b, sizeof(b), "A%d P%d", sum / count, peak);
        else
            strcpy(b, "A-- P--");
        view.text(8 + i, 10 + i * 104, 165, b, pal[2]);
        view.graph(10 + i * 104, 180, 96, 29, false, i);
    }
}

void drawNetwork(PartialPage &view, bool ok) {
    char b[80];
    snprintf(b, sizeof(b), "NETWORK / %s", ok ? iface : "--");
    view.text(0, 10, 39, b, pal[3]);
    const char *names[] = {"RX", "TX"};
    const float rates[] = {rxRate, txRate};
    for (int i = 0; i < 2; i++) {
        if (ok && rates[i] >= 0)
            snprintf(b, sizeof(b), "%s %.2f MB/s", names[i], rates[i]);
        else
            snprintf(b, sizeof(b), "%s --", names[i]);
        view.text(1 + i, 10, 58 + i * 82, b, pal[3]);
        view.graph(10, 75 + i * 82, 300, 48, true, i);
    }
}

void drawProcesses(PartialPage &view, bool ok) {
    if (view.force) {
        textAt(10, 39, "TOP / SORT: CPU");
        textAt(10, 58, "PID    PROCESS             CPU%  MEM%", 1, 2);
    }
    const int rows = ok ? topCount : 0;
    for (int i = 0; i < 6; i++) {
        char b[80] = "";
        if (i < rows)
            snprintf(b, sizeof(b), "%-7d%-18.18s%6.1f%6.1f", topPid[i], topName[i], topCpu[i], topMem[i]);
        view.text(i, 10, 78 + i * 21, b, pal[3]);
    }
    view.text(6, 115, 110, rows ? "" : "NO PROCESS DATA", pal[2]);
}

void other(uint32_t now, bool force = false) {
    char b[80];
    bool ok = online(now);
    static PartialPage view;
    view.force = force;
    if (page == SYSTEM) {
        drawSystem(view, ok);
    } else if (page == NETWORK) {
        drawNetwork(view, ok);
    } else if (page == PROCESSES) {
        drawProcesses(view, ok);
    } else if (page == LOGS) {
        if (force)
            textAt(10, 39, "SYSTEM LOG / RECENT");
        for (int i = 0; i < int(sizeof(logRows) / sizeof(logRows[0])); ++i)
            view.text(i, 10, 58 + i * 17, i < logCount ? logRows[i] : "",
                      logColors[i] == 2 ? red : logColors[i] == 1 ? yellow : green);
    } else if (page == POWER) {
        if (force)
            textAt(10, 40, "FANS / POWER");
        const float values[] = {cpuW, gpuW, float(cpuFan), float(gpuFan)};
        constexpr const char *names[] = {"CPU W", "GPU W", "CPU RPM", "GPU FAN %"};
        for (int i = 0; i < 4; ++i) {
            if (ok && values[i] >= 0 && isfinite(values[i]))
                snprintf(b, sizeof(b), "%s: %.1f", names[i], values[i]);
            else
                snprintf(b, sizeof(b), "%s: --", names[i]);
            view.text(i, 10, 65 + i * 30, b, pal[3]);
        }
    } else if (page == SETTINGS) {
        constexpr const char *names[SETTINGS_ROWS] = {"BRIGHTNESS", "WARN %", "HIGH %", "NIGHT MODE", "ORIENTATION", "REBOOT"};
        const int values[] = {brightness, warnAt, highAt};
        for (int i = 0; i < SETTINGS_ROWS; ++i) {
            const int y = SETTINGS_TOP + 4 + i * SETTINGS_PITCH;
            snprintf(b, sizeof(b), "> %s", names[i]);
            textAt(10, y, b);
            if (i < NIGHT_ROW)
                snprintf(b, sizeof(b), i == BRIGHTNESS_ROW ? "%d%%" : "%d", values[i]);
            else if (i == ORIENTATION_ROW)
                strcpy(b, rotation == 3 ? "NORMAL" : "FLIPPED");
            else
                strcpy(b, "[ ENTER ]");
            textAt(310 - strlen(b) * 6, y, b);
        }
    }
}

void redraw(uint32_t now) {
    tft.fillScreen(pal[0]);
    header(now);
    footer();
    shownFace[0] = 0;
    shownStatus = nullptr;
    talking = false;
    if (night) {
        center(86, "( -.- ) zZ", 3);
        center(132, "[ IDLE MODE ]", 1, 2);
        center(155, "Touch to wake", 1, 2);
    } else if (page == HOME) {
        musicTicker(now, true);
        tft.drawFastHLine(8, 38, 304, pal[1]);
        tft.drawFastVLine(MASCOT_W, 46, 137, pal[1]);
        tft.drawFastHLine(8, 187, 304, pal[1]);
        const char *labels[] = {"CPU", "GPU", "RAM"};
        for (int i = 0; i < 3; ++i)
            textAt(METRIC_X, 50 + i * 45, labels[i]);
        renderFace(now);
        homeHud.draw(now, true);
    } else
        other(now, true);
    dirty = false;
}
void change(int p) {
    page = (p + PAGE_COUNT) % PAGE_COUNT;
    lastNav = millis();
    dirty = true;
}
void gestures(uint32_t now) {
    static bool down = false;
    static int sx, sy, ex;
    static uint32_t at, lastTap = 0, secretStarted = 0;
    static int secretTaps = 0;
    if (touch.touched()) {
        TS_Point p = touch.getPoint();
        int x = constrain(map(p.x, SYSBOY_TOUCH_XMIN, SYSBOY_TOUCH_XMAX, 0, 319), 0, 319);
        // Keep the touch controller in the calibrated orientation. Flip the mapped coordinates
        // together with the display so the original calibration remains valid.
        if (rotation == 1)
            x = 319 - x;
        if (!down) {
            down = true;
            sx = x;
            sy = constrain(map(p.y, SYSBOY_TOUCH_YMIN, SYSBOY_TOUCH_YMAX, 0, 239), 0, 239);
            if (rotation == 1)
                sy = 239 - sy;
            at = now;
        }
        ex = x;
        return;
    }
    if (!down)
        return;
    down = false;
    lastTouch = lastNav = now;
    if (night) {
        night = manualNight = false;
        light();
        dirty = true;
        return;
    }
    if (abs(ex - sx) > 55) {
        change(page + (ex < sx ? 1 : -1));
        return;
    }
    if (now - at > 700) {
        change(SETTINGS);
        return;
    }
    if (page == SETTINGS) {
        if (sy < SETTINGS_TOP)
            return;
        switch ((sy - SETTINGS_TOP) / SETTINGS_PITCH) {
        case BRIGHTNESS_ROW:
            brightness = brightness >= 100 ? 20 : min(100, brightness + 20);
            prefs.putInt("bright", brightness);
            light();
            break;
        case WARN_ROW:
            warnAt = warnAt + 5 >= highAt ? 40 : warnAt + 5;
            prefs.putInt("warn", warnAt);
            break;
        case HIGH_ROW:
            highAt = highAt >= 100 ? max(70, warnAt + 5) : highAt + 5;
            prefs.putInt("high", highAt);
            break;
        case NIGHT_ROW:
            manualNight = night = true;
            light();
            break;
        case ORIENTATION_ROW:
            rotation = rotation == 3 ? 1 : 3;
            prefs.putInt("rotation", rotation);
            tft.setRotation(rotation);
            break;
        case REBOOT_ROW:
            ESP.restart();
            return;
        default:
            return;
        }
        dirty = true;
        return;
    }
    if (lastTap && now - lastTap < 350) {
        change(HOME);
        lastTap = 0;
        return;
    }
    lastTap = now;
    if (page == HOME && sx < MASCOT_W && sy >= 46 && sy < 165 && online(now) &&
        state != HOT && state != FAILED && m.temp < 85) {
        if (!secretTaps || now - secretStarted > 2200) {
            secretStarted = now;
            secretTaps = 0;
        }
        secretTouch = ++secretTaps == 4;
        if (secretTouch)
            secretTaps = 0;
        startEvent(TOUCH, now);
        if (desired(now) == TOUCH)
            talk(now, TOUCH, secretTouch ? "Secret mode unlocked!" : nullptr);
    }
}
void setup() {
    // At 115200 baud a full-screen TFT transfer can span hundreds of bytes.
    Serial.setRxBufferSize(2048);
    Serial.begin(115200);
    tft.init();
    pinMode(21, OUTPUT);
    prefs.begin("sysboy", false);
    rotation = prefs.getInt("rotation", SYSBOY_ROTATION);
    if (rotation != 1 && rotation != 3)
        rotation = SYSBOY_ROTATION;
    tft.setRotation(rotation);
    brightness = constrain(prefs.getInt("bright", 80), 10, 100);
    light();
    touchSPI.begin(25, 39, 32, 33);
    touch.begin(touchSPI);
    touch.setRotation(3);
    pal[0] = TFT_BLACK;
    pal[1] = tft.color565(51, 51, 51);
    pal[2] = tft.color565(119, 119, 119);
    pal[3] = TFT_WHITE;
    green = TFT_GREEN;
    yellow = TFT_YELLOW;
    red = TFT_RED;
    warnAt = constrain(prefs.getInt("warn", 60), 40, 95);
    highAt = constrain(prefs.getInt("high", 85), warnAt + 5, 100);
    tft.fillScreen(pal[0]);
    randomSeed(esp_random());
    memset(lastMsg, -1, sizeof(lastMsg));
    bootAt = stateAt = millis();
    nextTalk = bootAt + interval(15000, 60000);
    nextIdle = bootAt + interval(5000, 15000);
    nextCoffee = bootAt + interval(30000, 90000);
    textAt(10, 10, "CYD SYSBOY", 2);
    rule(32);
}
void loop() {
    serialRead();
    uint32_t now = millis();
    static int bootLine = 0;
    static bool bootDone = false;
    if (!bootDone) {
        const char *logs[] = {"Display initialized", "Terminal font loaded", "Mascot loaded",
                              "USB telemetry pending"};
        if (bootLine < 4 && now - bootAt >= uint32_t(bootLine) * 500) {
            colored(10, 48 + bootLine * 20, bootLine == 3 ? "[ .. ]" : "[ OK ]",
                    bootLine == 3 ? pal[2] : green);
            textAt(58, 48 + bootLine * 20, logs[bootLine]);
            bootLine++;
        }
        if (now - bootAt < 3000) {
            delay(10);
            return;
        }
        bootDone = true;
        dirty = true;
    }
    gestures(now);
    bool autoNight = online(now) && m.idle && now - lastTouch > 60000;
    bool want = manualNight || autoNight;
    if (want != night) {
        night = want;
        light();
        dirty = true;
    }
    if (eventActive && due(now, eventEnd))
        eventActive = false;
    State s = desired(now);
    bool announceState = false;
    if (s != candidate) {
        candidate = s;
        candidateAt = now;
    }
    if (s != state && (s == HOT || s == OFFLINE || s == TOUCH || s == COFFEE || s == SUCCESS || s == FAILED ||
                       ((state == TOUCH || state == COFFEE) && calm(s)) || now - candidateAt >= 2000)) {
        const bool waking = state == SLEEP && calm(s);
        state = s;
        const uint16_t bit = uint16_t(1) << s;
        alternatePose = (visitedMoods & bit) != 0;
        visitedMoods ^= bit;
        if (s != TOUCH)
            secretTouch = false;
        stateAt = now;
        idleClip = nullptr;
        if (waking) {
            idleClip = &wakeClip;
            idleAt = now;
            nextIdle = now + interval(5000, 15000);
        }
        if (!dirty && page == HOME && !night && talking && s != TOUCH)
            clearTalk();
        announceState = s == HOT || s == OFFLINE || s == FAILED || s == SUCCESS || s == COFFEE;
    }
    if (page != HOME && page != SETTINGS && now - lastNav > 60000 && !night)
        change(HOME);
    if (dirty)
        redraw(now);
    else
        headerIndicators(now);
    if (talking && due(now, talkEnd))
        clearTalk();
    const char *situation = situationalLine(now);
    if (page == HOME && !night) {
        musicTicker(now);
        if (announceState)
            talk(now, state);
        else if (situation)
            talk(now, state, situation);
        else if (const char *line = hostLine(now))
            talk(now, state, line);
        updateIdleAnimation(now);
        if (!talking && due(now, nextTalk))
            talk(now, visualState());
        renderFace(now);
    }
    bool ok = online(now);
    int vals[] = {m.cpu, m.gpu, m.ram, vram, disk};
    for (int i = 0; i < 5; i++)
        updateBand(i, ok ? vals[i] : -1, now);
    int sev = 0;
    if (ok) {
        for (int i = 0; i < 4; i++)
            sev = max(sev, bands[i]);
        sev = max(sev, m.temp >= 85 ? 2 : m.temp >= 70 ? 1 : 0);
    }
    static int prev = -1;
    int key = ok ? sev : 3;
    if (key != prev) {
        for (int i = min(logCount, 8); i > 0; i--) {
            strcpy(logRows[i], logRows[i - 1]);
            logColors[i] = logColors[i - 1];
        }
        logCount = min(logCount + 1, 9);
        snprintf(logRows[0], 48, "%s %s", logTime,
                 key == 3   ? "USB LOST"
                 : key == 2 ? "HIGH LOAD / HOT"
                 : key == 1 ? "MODERATE LOAD"
                            : "SYSTEM OK");
        logColors[0] = min(key, 2);
        if (sev > severity && page == HOME && !night && !announceState)
            talk(now, m.temp >= 85      ? HOT
                      : m.cpu >= highAt ? CPU_HIGH
                      : m.gpu >= highAt ? GPU_HIGH
                      : m.ram >= highAt ? RAM_HIGH
                                        : NORMAL);
        prev = key;
    }
    severity = sev;
    if (now - lastHud >= 1000) {
        for (int i = 0; i < 3; i++) {
            // Peak of the preceding samples; the current value is not part of it yet.
            previousPeaks[i] = -1;
            for (int j = 0; j < histCount; j++)
                previousPeaks[i] = max(previousPeaks[i], history[i][j]);
            history[i][histPos] = ok ? vals[i] : -1;
        }
        netHistory[0][histPos] = ok ? rxRate : -1;
        netHistory[1][histPos] = ok ? txRate : -1;
        histPos = (histPos + 1) % HISTORY_POINTS;
        histCount = min(HISTORY_POINTS, histCount + 1);
        if (!night) {
            if (page == HOME)
                homeHud.draw(now, false);
            else if (page != SETTINGS)
                other(now);
        }
        lastHud = now;
    }
    delay(10);
}
