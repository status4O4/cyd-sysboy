#pragma once
#include <stddef.h>
#include <stdint.h>

// State order also indexes the dialogue table.
enum State { NORMAL, IDLE, SLEEP, CPU_HIGH, GPU_HIGH, RAM_HIGH, HOT, OFFLINE, BOOT, SUCCESS, FAILED, TOUCH, COFFEE };

struct FacePose {
    const char *text;
    int8_t dx, dy;
    char mark;

    constexpr FacePose(const char *text, char mark = 0, int8_t dx = 0, int8_t dy = 0)
        : text(text), dx(dx), dy(dy), mark(mark) {}
};

// Stretch poses without delaying the loop or the start of any reaction.
constexpr uint32_t mascotTiming(uint32_t ms) { return (ms * 3 + 1) / 2; }

struct FaceFrame {
    FacePose pose;
    uint16_t ms;

    constexpr FaceFrame(const char *text, uint16_t ms, char mark = 0, int8_t dx = 0, int8_t dy = 0)
        : pose(text, mark, dx, dy), ms(mascotTiming(ms)) {}
};

struct FaceClip {
    const FaceFrame *frames;
    size_t count;

    template <size_t N> constexpr FaceClip(const FaceFrame (&source)[N]) : frames(source), count(N) {}

    uint32_t duration() const {
        uint32_t total = 0;
        for (size_t i = 0; i < count; ++i)
            total += frames[i].ms;
        return total;
    }

    const FacePose *at(uint32_t elapsed) const {
        for (size_t i = 0; i < count; ++i) {
            if (elapsed < frames[i].ms)
                return &frames[i].pose;
            elapsed -= frames[i].ms;
        }
        return nullptr;
    }
};

// Calm poses have eight cells and stay still so smoke stays aligned with the cigarette.
constexpr FaceFrame glanceFrames[] = {
    {"(<_<)y━･", 320}, {"(._.)y━･", 140}, {"(￣_￣)y━･", 140},
    {"(>_>)y━･", 320}, {"(・_・)y━･", 240},
};
// Every coffee pose keeps the cup glyph so steam follows the hand.
constexpr FaceFrame coffeeFrames[] = {
    {"(・_・) 旦", 320}, {"(￣_￣)っ旦", 260, 0, 3}, {"(・o・)っ旦", 240, 0, 5},
    {"(－_－)っ旦", 420, 0, 4}, {"(－.－) 旦", 300, 0, 2}, {"(＾◡＾)っ旦", 300},
    {"(^_^) 旦", 320, 0, -2}, {"(＾◡＾) 旦", 1050},
};
constexpr FaceFrame touchFrames[] = {
    {"(・_・!)", 280, '!', 0, -3}, {"(>_<)", 340, '?', -3, 2},
    {"(＾◡＾)", 640, '*', 0, -2}, {"(^_^)/", 480, '+', 2, 0}, {"(￣_￣)", 340},
};
constexpr FaceFrame sleepIntroFrames[] = {{"(￣.￣)", 300}, {"(－.－)", 300, 0, 0, 2}};
constexpr FaceFrame sleepFrames[] = {
    {"(－.－) z", 1100, 0, 0, 1}, {"(－.－) zZ", 1100, 0, 0, -1},
    {"(－.－) zZZ", 950, 0, 1, 0}, {"(－.－)  z", 450, 0, 0, 2},
};
constexpr FaceFrame wakeFrames[] = {
    {"(－_・)", 250, '?', 0, 2}, {"(・o・)", 220, 0, 0, -2}, {"(・_・)", 280},
};
constexpr FaceFrame cpuFrames[] = {
    {"(>_<!)", 170, '!', -2, -3}, {"(>_<;)y━･", 300, '+', 0, 1},
    {"(¬_¬;)y━･", 360, 0, 2, 0},
};
constexpr FaceFrame gpuFrames[] = {
    {"(・_・!)", 150, '*', 0, -3}, {"(●_●;)y━･", 400, '+', 0, -1},
    {"(●o●;)", 300, '*', 1, 1},
};
constexpr FaceFrame ramFrames[] = {
    {"(・_・?)", 230, '?', 0, -2}, {"(╥﹏╥)", 440, '!', 0, 2}, {"(>_<;)", 300, '.'},
};
constexpr FaceFrame hotFrames[] = {
    {"(;>_<!)", 180, '!', -2, -2}, {"(;￣Д￣)", 420, '!', 0, 1},
    {"(;>_<;)", 220, '!', 2, -1}, {"(;￣Д￣)", 650, '!'},
};
constexpr FaceFrame offlineFrames[] = {
    {"(・_・?)", 240, '?'}, {"(<_<)", 300, 0, -2, 0}, {"(>_>)", 300, 0, 2, 0},
    {"(－_－)", 520, '.'},
};
constexpr FaceFrame bootFrames[] = {
    {"(－_－)", 220}, {"(－_・)", 200, '.'}, {"(・o・)", 200, '*', 0, -2}, {"(・_・)", 290},
};
constexpr FaceFrame successFrames[] = {
    {"(・_・!)", 130, '!', 0, -3}, {"(＾◡＾)", 200, '*', 0, -4}, {"(＾◡＾)", 240, '+', 0, -4},
    {"(^_^)/", 370, '*'}, {"(＾◡＾)", 900},
};
constexpr FaceFrame failedFrames[] = {
    {"(・_・!)", 150, '!', 0, -3}, {"(>_<)", 230, '!', -3, 1}, {"(╥﹏╥)", 480, '.', 0, 2},
    {"(¬_¬)y━･", 620, '?'},
};

constexpr FaceClip glanceClip(glanceFrames), coffeeClip(coffeeFrames), touchClip(touchFrames),
    sleepIntroClip(sleepIntroFrames), sleepClip(sleepFrames), wakeClip(wakeFrames), cpuClip(cpuFrames),
    gpuClip(gpuFrames), ramClip(ramFrames), hotClip(hotFrames), offlineClip(offlineFrames), bootClip(bootFrames),
    successClip(successFrames), failedClip(failedFrames);

struct Mood {
    const char *name;
    const char *rest;
    const FaceClip *intro;
};
constexpr Mood moods[] = {
    {"NORMAL", "(￣_￣)y━･", nullptr},
    {"IDLE", "(¬_¬)y━･", nullptr},
    {"SLEEP", "(－.－) z", &sleepIntroClip},
    {"CPU HIGH", "(>_<;)y━･", &cpuClip},
    {"GPU HIGH", "(●_●;)y━･", &gpuClip},
    {"RAM HIGH", "(>_<;)", &ramClip},
    {"OVERHEAT", "(;￣Д￣)", &hotClip},
    {"OFFLINE", "(・_・?)", &offlineClip},
    {"BOOT", "(・_・)", &bootClip},
    {"BUILD OK", "(＾◡＾)", &successClip},
    {"BUILD FAILED", "(¬_¬)y━･", &failedClip},
    {"HELLO", "(・_・!)", &touchClip},
    {"COFFEE", "(＾◡＾) 旦", &coffeeClip},
};
static_assert(sizeof(moods) / sizeof(moods[0]) == COFFEE + 1, "One mascot mood per state");
