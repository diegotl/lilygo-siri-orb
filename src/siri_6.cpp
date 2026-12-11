// Native-resolution (466 x 466) Siri 6 microphone scene.
//
// The atlas keeps one base layer, a small set of microphone fill keyframes,
// compact polar profiles for the thinking ring, and the completion flash.
// Each frame only the capsule and the ring annulus are recomposited.
// The static base is painted at startup, and strip windows bound the updates.

#include "siri_scene.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <new>

#include <esp_heap_caps.h>

#if defined(__XTENSA__)
#include <esp_attr.h>
#define SIRI6_HOT IRAM_ATTR
#else
#define SIRI6_HOT
#endif

#include "pin_config.h"

#if !__has_include("../assets/siri6/atlas.h")
#error "Missing the bundled Siri 6 atlas header at assets/siri6/atlas.h"
#endif
#include "../assets/siri6/atlas.h"

#if defined(__XTENSA__)
#pragma GCC optimize("O3")
extern const uint8_t siri6_atlas_begin[] asm("_binary_assets_siri6_atlas_bin_start");
extern const uint8_t siri6_atlas_end[] asm("_binary_assets_siri6_atlas_bin_end");
#endif

namespace siri {
namespace {

using siri6_assets::kFillCount;
using siri6_assets::kFillH;
using siri6_assets::kFillW;
using siri6_assets::kFillX;
using siri6_assets::kFillY;
using siri6_assets::kRingAngles;
using siri6_assets::kRingCount;
using siri6_assets::kRingMaxRadius;
using siri6_assets::kRingMinRadius;
using siri6_assets::kRingRadii;
using siri6_assets::kSide;

constexpr int kIdleMs = 1000;
constexpr int kActivationLegMs = 70;
constexpr int kActivationMs = 4 * kActivationLegMs;
constexpr int kListenBeginMs = 150;
constexpr int kMinListeningMs = 2000;
constexpr int kMaxListeningMs = 4000;
constexpr int kListeningStepMs = 50;
constexpr float kListeningBaseline = 0.18f;
constexpr int kListenEndMs = 100;
constexpr int kMinThinkingMs = 2000;
constexpr int kMaxThinkingMs = 6000;
constexpr int kThinkingStepMs = 250;
constexpr int kThinkingFillMs = 350;
constexpr int kRingIntroMs = 1000;
constexpr int kRingTurnMs = 840;
constexpr int kFlashTailStartMs = 200;
constexpr int kCompletionMs = 290;
constexpr int kFinishTurnMs = 90;
constexpr int kFlashHoldEndMs = 115;
constexpr float kFlashTailLevel = 0.31f;
constexpr int kPauseMs = 1000;
constexpr int kListeningStartMs = kIdleMs + kActivationMs + kListenBeginMs;
constexpr int kFixedCycleMs = kListeningStartMs + kListenEndMs + kCompletionMs + kPauseMs;
constexpr int kHz = 60;
constexpr int kMaxListeningTicks = kMaxListeningMs * kHz / 1000;
#ifndef SIRI6_CONTENT_CROSSFADE_SECONDS
#define SIRI6_CONTENT_CROSSFADE_SECONDS 0.0f
#endif
constexpr float kContentCrossfadeSeconds = SIRI6_CONTENT_CROSSFADE_SECONDS;
static_assert(kContentCrossfadeSeconds >= 0.0f, "Enter a nonnegative smoothing duration");
constexpr float kPi = 3.14159265358979f;
constexpr float kTau = 2.0f * kPi;
constexpr int kFullStart = 99;
constexpr int kRingStart = 120;
constexpr int kLastRing = 179;
constexpr float kCenter = (kSide - 1) * 0.5f;
constexpr int kStripRows = 22;
constexpr int kStripCount = (kSide + kStripRows - 1) / kStripRows;
constexpr int kStripBytes = kSide * kStripRows * 3;
constexpr int kRingPeriod = kRingAngles * 16;
static_assert(kStripBytes <= 65536, "Ring offsets must fit in 16 bits");

// The 21 activation/full levels of the original 200 px atlas.
constexpr int kFullFrames[] = {1, 3, 6, 10, 15, 21, 25, 28, 35, 42, 50,
                               58, 65, 72, 75, 79, 85, 90, 94, 97, 99};

constexpr int kPixels = kSide * kSide;
constexpr int kCropPixels = kFillW * kFillH;
constexpr int kHeaderSize = 68;

// Rotation (siri_scene.h). The scene works in panel orientation: at startup
// the colour frame, the fill crop and mask, the flash and the ring geometry
// are laid out the way the panel shows them, so each frame composes panel
// rows with the same contiguous copies whatever the rotation, and its strips
// go out already turned. kSide is also the panel's side.
static_assert(kSide == kTurnSide, "Siri 6 fills the whole panel");

// The fill crop on the panel.
constexpr TurnRect kCrop = panelRect(kFillX, kFillY, kFillW, kFillH);
constexpr int kCropX = kCrop.x;
constexpr int kCropY = kCrop.y;
constexpr int kCropW = kCrop.w;
constexpr int kCropH = kCrop.h;

// The scene rectangle shown in panel rectangle (x, y, w, h): the inverse of
// panelRect().
constexpr TurnRect sceneRect(int x, int y, int w, int h) {
    return kRotation == 90    ? TurnRect{y, kSide - x - w, h, w}
           : kRotation == 180 ? TurnRect{kSide - x - w, kSide - y - h, w, h}
           : kRotation == 270 ? TurnRect{kSide - y - h, x, h, w}
                              : TurnRect{x, y, w, h};
}

// Lays out the upright scene rectangle (x, y, w, h), w x h items of
// `upright`, as the panel shows it: panel row by panel row into `turned`.
template <typename T>
void turnRect(const T *upright, T *turned, int x, int y, int w, int h) {
    const TurnRect panel = panelRect(x, y, w, h);
    for (int row = 0; row < panel.h; ++row) {
        for (int column = 0; column < panel.w; ++column) {
            const TurnPoint scene = scenePoint(panel.x + column, panel.y + row);
            turned[row * panel.w + column] = upright[(scene.y - y) * w + scene.x - x];
        }
    }
}

struct Rgb888 {
    uint8_t channel[3];
};

uint16_t read16(const uint8_t *p) {
    return p[0] | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t read32(const uint8_t *p) {
    return read16(p) | (static_cast<uint32_t>(read16(p + 2)) << 16);
}

inline void rgb565(uint16_t pixel, uint8_t *rgb) {
    const unsigned r = pixel >> 11;
    const unsigned g = (pixel >> 5) & 63;
    const unsigned b = pixel & 31;
    rgb[0] = (r << 3) | (r >> 2);
    rgb[1] = (g << 2) | (g >> 4);
    rgb[2] = (b << 3) | (b >> 2);
}

struct Speech {
    int durationMs;
    int ticks;
    float power[kMaxListeningTicks];
};

struct Frame {
    int mic = 0;
    int ring = -1;
    float angle = 0.0f;
    unsigned flash = 0;  // 0..256
};

struct StripWindow {
    int x;
    int width;
};

struct PixelSpan {
    int first = kSide;
    int end = 0;

    void include(int x0, int x1) {
        first = std::min(first, x0);
        end = std::max(end, x1);
    }

    StripWindow window() const {
        if (first >= end) return {};
        const int x = first & ~1;
        return {x, ((end + 1) & ~1) - x};
    }
};

struct RingPixel {
    uint16_t offset;
    uint16_t flashOffset;
    uint16_t angle;  // 0 .. kRingAngles*16-1
    uint8_t radius;
    uint8_t frac;
};

class Atlas {
public:
    bool open(const uint8_t *bytes, size_t size) {
        if (size < kHeaderSize || std::memcmp(bytes, "SIR6", 4) != 0) return false;
        const uint32_t baseSize = read32(bytes + 24);
        const uint32_t maskSize = read32(bytes + 28);
        const uint32_t flashSize = read32(bytes + 32);
        const uint32_t fillTable = read32(bytes + 36);
        const uint32_t ringTable = read32(bytes + 40);
        const uint32_t baseRel = read32(bytes + 44);
        const uint32_t maskRel = read32(bytes + 48);
        const uint32_t fillRel = read32(bytes + 52);
        const uint32_t ringRel = read32(bytes + 56);
        const uint32_t flashRel = read32(bytes + 60);
        const uint32_t total = read32(bytes + 64);
        if (read16(bytes + 4) != kSide || read16(bytes + 6) != kFillCount
            || read16(bytes + 8) != kRingCount || read16(bytes + 10) != kRingAngles
            || read16(bytes + 12) != kRingRadii || read16(bytes + 14) != kFillX
            || read16(bytes + 16) != kFillY || read16(bytes + 18) != kFillW
            || read16(bytes + 20) != kFillH
            || baseSize != static_cast<uint32_t>(kPixels) * 2
            || maskSize != static_cast<uint32_t>(kCropPixels)
            || fillTable + kFillCount * 10 > size
            || ringTable + kRingCount * 8 > size
            || baseRel + baseSize > size || maskRel + maskSize > size
            || fillRel > size || ringRel < fillRel || flashRel < ringRel
            || flashRel + flashSize > size || total > size) {
            return false;
        }
        fillTable_ = bytes + fillTable;
        ringTable_ = bytes + ringTable;
        const uint32_t fillBytes = ringRel - fillRel;
        const uint32_t ringBytes = flashRel - ringRel;
        for (int i = 0; i < kFillCount; ++i) {
            const uint32_t offset = read32(fillTable_ + i * 10 + 6);
            const uint32_t length = read32(fillTable_ + i * 10 + 2);
            if (offset > fillBytes || length > fillBytes - offset) return false;
        }
        for (int i = 0; i < kRingCount; ++i) {
            const uint32_t offset = read32(ringTable_ + i * 8 + 4);
            const uint32_t length = read16(ringTable_ + i * 8 + 2);
            if (offset > ringBytes || length * kRingRadii * 2 > ringBytes - offset) return false;
        }
        base_ = bytes + baseRel;
        mask_ = bytes + maskRel;
        fillData_ = bytes + fillRel;
        ringData_ = bytes + ringRel;
        flash_ = bytes + flashRel;
        flashSize_ = flashSize;
        return true;
    }

    const uint8_t *base() const { return base_; }
    const uint8_t *mask() const { return mask_; }
    const uint8_t *flash() const { return flash_; }
    uint32_t flashSize() const { return flashSize_; }

    int fillLevel(int index) const { return read16(fillTable_ + index * 10); }
    uint32_t fillSize(int index) const { return read32(fillTable_ + index * 10 + 2); }
    const uint8_t *fillData(int index) const {
        return fillData_ + read32(fillTable_ + index * 10 + 6);
    }
    int ringStart(int index) const { return read16(ringTable_ + index * 8); }
    int ringLength(int index) const { return read16(ringTable_ + index * 8 + 2); }
    const uint8_t *ringData(int index) const {
        return ringData_ + read32(ringTable_ + index * 8 + 4);
    }

    bool decode(const uint8_t *blob, uint32_t size, const uint16_t *base,
                uint16_t *out, int count) const {
        if (base != nullptr) {
            std::memcpy(out, base, count * sizeof(uint16_t));
        } else {
            std::fill_n(out, count, 0);
        }
        const uint8_t *p = blob;
        const uint8_t *end = blob + size;
        int written = 0;
        while (p + 2 <= end && written < count) {
            const uint16_t command = read16(p);
            p += 2;
            const int length = (command & 0x3fff) + 1;
            if (length > count - written) return false;
            switch (command >> 14) {
                case 0:
                    break;
                case 1:
                    if (p + 2 > end) return false;
                    std::fill_n(out + written, length, read16(p));
                    p += 2;
                    break;
                case 2:
                    if (p + length * 2 > end) return false;
                    std::memcpy(out + written, p, length * 2);
                    p += length * 2;
                    break;
                default:
                    return false;
            }
            written += length;
        }
        return written == count;
    }

private:
    const uint8_t *base_ = nullptr;
    const uint8_t *mask_ = nullptr;
    const uint8_t *fillTable_ = nullptr;
    const uint8_t *ringTable_ = nullptr;
    const uint8_t *fillData_ = nullptr;
    const uint8_t *ringData_ = nullptr;
    const uint8_t *flash_ = nullptr;
    uint32_t flashSize_ = 0;
};

uint32_t nextRandom(uint32_t &seed) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

float randomLevel(uint32_t &seed, float low, float high) {
    const float unit = static_cast<float>(nextRandom(seed) >> 8) * (1.0f / 16777216.0f);
    return low + (high - low) * unit;
}

void ramp(float *output, int ticks, float from, float to) {
    for (int i = 0; i < ticks; ++i) {
        const float u = static_cast<float>(i + 1) / ticks;
        output[i] = from + (to - from) * (u * u * (3.0f - 2.0f * u));
    }
}

void generateSpeech(Speech &speech, uint32_t &seed) {
    constexpr int kDurations = (kMaxListeningMs - kMinListeningMs) / kListeningStepMs + 1;
    speech.durationMs = kMinListeningMs + (nextRandom(seed) % kDurations) * kListeningStepMs;
    speech.ticks = speech.durationMs * kHz / 1000;
    const int pauseTicks = 9 + nextRandom(seed) % 13;
    const int voicedTicks = speech.ticks - pauseTicks - 1;
    const int syllables = (voicedTicks + 8) / 16;
    const int pauseAfter = syllables / 3 + nextRandom(seed) % (syllables / 3 + 1);
    const int accent = nextRandom(seed) % 4 == 0 ? nextRandom(seed) % syllables : -1;
    const float pauseLevel = nextRandom(seed) % 4 == 0 ? 0.0f : randomLevel(seed, 0.12f, 0.27f);

    constexpr int kMaxSyllables = (kMaxListeningTicks + 8) / 16;
    int weights[kMaxSyllables];
    int totalWeight = 0;
    for (int i = 0; i < syllables; ++i) {
        weights[i] = 4 + nextRandom(seed) % 3;
        totalWeight += weights[i];
    }
    int usedWeight = 0;
    int voicedEnd = 0;
    float level = kListeningBaseline;
    speech.power[0] = level;
    float *output = speech.power + 1;
    for (int i = 0; i < syllables; ++i) {
        usedWeight += weights[i];
        const int nextEnd = voicedTicks * usedWeight / totalWeight;
        const int length = nextEnd - voicedEnd;
        const int attack = length / 4;
        const int release = length / 4;
        const int hold = length - attack - release;
        const float peak = i == accent ? 1.0f : randomLevel(seed, 0.46f, 0.60f);
        const float valley = i + 1 == syllables
            ? kListeningBaseline : randomLevel(seed, 0.33f, 0.45f);
        ramp(output, attack, level, peak);
        std::fill_n(output + attack, hold, peak);
        ramp(output + attack + hold, release, peak, valley);
        output += length;
        voicedEnd = nextEnd;
        level = valley;
        if (i == pauseAfter) {
            const int fall = pauseTicks / 3;
            ramp(output, fall, level, pauseLevel);
            std::fill_n(output + fall, pauseTicks - fall, pauseLevel);
            output += pauseTicks;
            level = pauseLevel;
        }
    }

    if constexpr (kContentCrossfadeSeconds > 0.0f) {
        const float mix = 1.0f - std::exp(-1.0f / (kHz * kContentCrossfadeSeconds));
        for (int i = 1; i < speech.ticks; ++i) {
            const float previous = speech.power[i - 1];
            speech.power[i] = previous + mix * (speech.power[i] - previous);
        }
    }
}

int listeningIndex(float power) {
    return std::clamp(static_cast<int>(99.0f * power), 0, 98);
}

float cosineRamp(int step, int steps) {
    return 0.5f - 0.5f * std::cos(kPi * step / (steps - 1));
}

int fullIndex(int step, int steps) {
    const int number = listeningIndex(cosineRamp(step, steps)) + 1;
    const auto *begin = std::begin(kFullFrames);
    const auto *end = std::end(kFullFrames);
    return kFullStart + (std::lower_bound(begin, end, number) - begin);
}

float ringAngle(int thinkingMs) {
    return kTau * ((thinkingMs - kRingIntroMs) % kRingTurnMs) / kRingTurnMs;
}

float smoothstep(float value) {
    const float clamped = std::clamp(value, 0.0f, 1.0f);
    return clamped * clamped * (3.0f - 2.0f * clamped);
}

unsigned flashStrength(int ms) {
    if (ms < kFinishTurnMs) {
        return std::lround(256.0f * smoothstep(static_cast<float>(ms) / kFinishTurnMs));
    }
    if (ms < kFlashTailStartMs) {
        const float fade = static_cast<float>(ms - kFlashHoldEndMs)
            / (kFlashTailStartMs - kFlashHoldEndMs);
        const float remaining = 1.0f - std::clamp(fade, 0.0f, 1.0f);
        return std::lround(256.0f * (kFlashTailLevel
                                   + (1.0f - kFlashTailLevel) * remaining * remaining));
    }
    const float tail = static_cast<float>(ms - kFlashTailStartMs)
        / (kCompletionMs - kFlashTailStartMs);
    return std::lround(256.0f * kFlashTailLevel * (1.0f - smoothstep(tail)));
}

Frame frameAt(int ms, const Speech &speech, int thinkingMs) {
    if ((ms -= kIdleMs) < 0) return {};
    if (ms < kActivationMs) {
        const int step = (ms % kActivationLegMs) * 4 / kActivationLegMs;
        return {fullIndex((ms / kActivationLegMs) % 2 == 0 ? step : 3 - step, 4)};
    }
    if ((ms -= kActivationMs) < kListenBeginMs) {
        const int step = ms * 9 / kListenBeginMs;
        return {listeningIndex(2.0f * speech.power[0] * cosineRamp(step, 9))};
    }
    if ((ms -= kListenBeginMs) < speech.durationMs) {
        return {listeningIndex(speech.power[ms * kHz / 1000])};
    }
    if ((ms -= speech.durationMs) < kListenEndMs) {
        const int step = ms * 6 / kListenEndMs;
        const float last = speech.power[speech.ticks - 1];
        return {listeningIndex(last + (1.0f - last) * cosineRamp(step, 6))};
    }
    if ((ms -= kListenEndMs) < thinkingMs) {
        const int step = ms * 22 / kThinkingFillMs;
        const int mic = step < 21 ? fullIndex(step, 21) : 0;
        if (ms < kRingIntroMs) {
            return {mic, kRingStart + ms * kHz / 1000};
        }
        return {mic, kLastRing, ringAngle(ms)};
    }
    if ((ms -= thinkingMs) < kCompletionMs) {
        const float t = static_cast<float>(ms) / kFinishTurnMs;
        const bool turning = ms < kFinishTurnMs;
        return {0, turning ? kLastRing : -1,
                ringAngle(thinkingMs) + kTau / 10.0f * std::min(t, 1.0f),
                flashStrength(ms)};
    }
    return {};
}

#if !defined(__XTENSA__)
const uint8_t *atlasBytes = nullptr;
size_t atlasSize = 0;
#endif

class Siri6Scene final : public Scene {
public:
    int bandTop() const override { return 0; }
    int bandHeight() const override { return 0; }
    bool streams() const override { return true; }
    bool ready() const override { return initialized; }
    void render(float, uint32_t) override {}

    void build(uint16_t *background, uint16_t *, uint32_t seed) override {
#if defined(__XTENSA__)
        if (!atlas.open(siri6_atlas_begin, siri6_atlas_end - siri6_atlas_begin)) return;
#else
        if (!atlas.open(atlasBytes, atlasSize)) return;
#endif
        // The launcher keeps the upright background; the fill blends over
        // a panel-oriented copy of it.
        uprightFb = reinterpret_cast<uint8_t *>(background);
        baseFb = kRotation == 0 ? uprightFb
                                : static_cast<uint8_t *>(heap_caps_malloc(
                                      kPixels * 3, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        sceneFb = static_cast<uint8_t *>(heap_caps_malloc(kPixels * 3, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        fillKeyframes = static_cast<uint16_t *>(heap_caps_malloc(
            kFillCount * kCropPixels * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        maskCopy = static_cast<uint8_t *>(heap_caps_malloc(kCropPixels, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        flashBuf = static_cast<uint16_t *>(heap_caps_malloc(kPixels * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        ringProfile = static_cast<uint8_t *>(heap_caps_malloc(kRingAngles * kRingRadii * 3,
                                                              MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        for (auto &strip : strips) {
            strip = static_cast<uint8_t *>(heap_caps_malloc(kStripBytes, MALLOC_CAP_DMA));
        }
        if (!baseFb || !sceneFb || !fillKeyframes || !flashBuf || !ringProfile
            || !maskCopy || !strips[0] || !strips[1]) return;
        // The flash plane is still unused. Borrow it while decoding
        // the delta-compressed fill keyframes.
        uint16_t *const fillBase = flashBuf;
        decodeBase(fillBase);
        turnRect(atlas.mask(), maskCopy, kFillX, kFillY, kFillW, kFillH);
        for (int y = 0; y < kCropH; ++y) {
            int first = kCropW;
            int last = 0;
            for (int x = 0; x < kCropW; ++x) {
                if (maskCopy[y * kCropW + x] != 0) {
                    if (x < first) first = x;
                    if (x > last) last = x;
                }
            }
            maskX0[y] = static_cast<uint16_t>(first);
            maskX1[y] = static_cast<uint16_t>(last + 1);
        }
        // The keyframes are deltas on the upright crop: decode, then turn.
        uint16_t *upright = nullptr;
        if (kRotation != 0) {
            upright = static_cast<uint16_t *>(heap_caps_malloc(
                kCropPixels * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (!upright) return;
        }
        bool decoded = true;
        for (int i = 0; i < kFillCount && decoded; ++i) {
            uint16_t *keyframe = fillKeyframes + i * kCropPixels;
            decoded = atlas.decode(atlas.fillData(i), atlas.fillSize(i), fillBase,
                                   kRotation == 0 ? keyframe : upright, kCropPixels);
            if (decoded && kRotation != 0) {
                turnRect(upright, keyframe, kFillX, kFillY, kFillW, kFillH);
            }
        }
        heap_caps_free(upright);
        if (!decoded) return;
        if (!decodeFlash()) return;
        if (!buildRingPixels()) return;
        buildLevelMap();
        randomState = seed != 0 ? seed : 1;
        cycleStartMs = 0;
        generateCycle();
        initialized = true;
    }

#if !defined(__XTENSA__)
    Siri6Timing timing() const {
        const int thinkingStart = kListeningStartMs + speech.durationMs + kListenEndMs;
        return {cycleStartMs, cycleDurationMs(), kListeningStartMs,
                speech.durationMs, thinkingStart, completionStartMs()};
    }
#endif

    void renderStreamed(float time, uint32_t, Panel &panel) override {
        const int64_t elapsedMs = std::llround(static_cast<double>(time) * 1000.0);
        if (elapsedMs < cycleStartMs) cycleStartMs = 0;
        while (elapsedMs - cycleStartMs >= cycleDurationMs()) {
            cycleStartMs += cycleDurationMs();
            generateCycle();
        }
        const int ms = static_cast<int>(elapsedMs - cycleStartMs);
        Frame frame = frameAt(ms, speech, thinkingMs);
        const int flashMs = ms - completionStartMs();
        // A slow frame can skip the timed peak. Present it once before
        // continuing the fade on the original timeline.
        if (!flashPeakPresented && flashMs >= kFinishTurnMs && flashMs < kCompletionMs) {
            frame.flash = 256;
            flashPeakPresented = true;
        }
        const int level = frame.mic < kFullStart
            ? frame.mic + 1 : kFullFrames[frame.mic - kFullStart];
        const int fillIndex = levelToFill[std::clamp(level, 0, 99)];

        const bool flashActive = frame.flash != 0;
        const bool ringVisible = frame.ring >= kRingStart;
        const int profile = ringVisible ? frame.ring - kRingStart : -1;
        if (profile >= 0 && profile != lastProfile) {
            copyProfile(profile);
            lastProfile = profile;
        }
        if (!ringVisible) lastProfile = -1;
        const bool fillChanged = fillIndex != fillCurrent;
        if (fillChanged) selectFill(fillIndex);
        const int origin = ringOrigin(frame.angle, profileStart);
        // Pixels outside the ordinary window need restoring after a flash.
        const bool wide = flashActive || flashWasActive;
        const unsigned flashAmount = flashActive ? std::min(frame.flash, 256u) : 0;

        for (int strip = 0; strip < kStripCount; ++strip) {
            const int y0 = strip * kStripRows;
            const int rows = std::min(kStripRows, kSide - y0);
            if (fillChanged) applyFillRows(y0, y0 + rows);
            const StripWindow window = wide ? flashWindows[strip] : windows[strip];
            if (window.width == 0) continue;
            uint8_t *buffer = strips[strip & 1];
            const int stride = window.width * 3;
            const uint8_t *source = sceneFb + (y0 * kSide + window.x) * 3;
            for (int row = 0; row < rows; ++row) {
                std::memcpy(buffer + row * stride, source + row * kSide * 3, stride);
            }
            if (ringVisible) {
                const int begin = ringStripFirst[strip];
                const int end = ringStripFirst[strip + 1];
                if (wide) drawRingRange<true>(buffer, begin, end, profileLength, origin);
                else drawRingRange<false>(buffer, begin, end, profileLength, origin);
            }
            if (flashActive) addFlashRows(buffer, window, y0, rows, flashAmount);
            // Panel rows; the launcher takes the scene rectangle they show.
            const TurnRect shown = sceneRect(window.x, y0, window.width, rows);
            panel.push(shown.x, shown.y, shown.w, shown.h, buffer);
        }
        panel.finish();
        flashWasActive = flashActive;
        if (fillChanged) fillCurrent = fillIndex;
    }

private:
    int cycleDurationMs() const {
        return kFixedCycleMs + speech.durationMs + thinkingMs;
    }

    int completionStartMs() const {
        return kListeningStartMs + speech.durationMs + kListenEndMs + thinkingMs;
    }

    void generateCycle() {
        flashPeakPresented = false;
        generateSpeech(speech, randomState);
        constexpr int count = (kMaxThinkingMs - kMinThinkingMs) / kThinkingStepMs + 1;
        thinkingMs = kMinThinkingMs + (nextRandom(randomState) % count) * kThinkingStepMs;
    }

    void decodeBase(uint16_t *fillBase) {
        for (int i = 0; i < kPixels; ++i) {
            rgb565(read16(atlas.base() + i * 2), uprightFb + i * 3);
        }
        if (kRotation != 0) {
            turnRect(reinterpret_cast<const Rgb888 *>(uprightFb),
                     reinterpret_cast<Rgb888 *>(baseFb), 0, 0, kSide, kSide);
        }
        std::memcpy(sceneFb, baseFb, kPixels * 3);
        for (int y = 0; y < kFillH; ++y) {
            for (int x = 0; x < kFillW; ++x) {
                const int source = ((kFillY + y) * kSide + kFillX + x) * 2;
                fillBase[y * kFillW + x] = read16(atlas.base() + source);
            }
        }
    }

    bool decodeFlash() {
        if (!atlas.decode(atlas.flash(), atlas.flashSize(), nullptr, flashBuf, kPixels)) {
            return false;
        }
        // The reference has a soft white shoulder on the metal and a
        // violet halo strongest below the mic. Bake that into the flash.
        for (int y = 0; y < kSide; ++y) {
            const float dy = y - kCenter;
            const float neutralMix = 0.92f - 0.75f * smoothstep((dy + 18.0f) / 108.0f);
            for (int x = 0; x < kSide; ++x) {
                const float dx = x - kCenter;
                const float radius = std::sqrt(dx * dx + dy * dy);
                const float shoulder = smoothstep((radius - 148.0f) / 27.0f)
                    * (1.0f - smoothstep((radius - 182.0f) / 27.0f));
                uint16_t &pixel = flashBuf[y * kSide + x];
                uint8_t rgb[3];
                rgb565(pixel, rgb);
                const int neutral = std::max({rgb[0], rgb[1], rgb[2]});
                const float white = 42.0f * shoulder;
                for (uint8_t &channel : rgb) {
                    const float light = 0.86f * (channel + (neutral - channel) * neutralMix + white);
                    channel = static_cast<uint8_t>(std::min(255.0f, light + 0.5f));
                }
                pixel = static_cast<uint16_t>((rgb[0] >> 3) << 11
                                              | (rgb[1] >> 2) << 5 | (rgb[2] >> 3));
            }
        }
        if (kRotation != 0) {
            uint16_t *upright = static_cast<uint16_t *>(
                heap_caps_malloc(kPixels * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (!upright) return false;
            std::memcpy(upright, flashBuf, kPixels * 2);
            turnRect(upright, flashBuf, 0, 0, kSide, kSide);
            heap_caps_free(upright);
        }
        // The lit span of each panel row.
        for (int y = 0; y < kSide; ++y) {
            int first = kSide;
            int end = 0;
            for (int x = 0; x < kSide; ++x) {
                if (flashBuf[y * kSide + x] != 0) {
                    first = std::min(first, x);
                    end = x + 1;
                }
            }
            flashX0[y] = first;
            flashX1[y] = end;
        }
        return true;
    }

    static bool inRing(float radiusSquared) {
        return radiusSquared >= kRingMinRadius * kRingMinRadius
            && radiusSquared <= kRingMaxRadius * kRingMaxRadius;
    }

    bool buildRingPixels() {
        int count = 0;
        for (int strip = 0; strip < kStripCount; ++strip) {
            PixelSpan span;
            PixelSpan flashSpan;
            const int y0 = strip * kStripRows;
            const int y1 = std::min(y0 + kStripRows, kSide);
            for (int y = y0; y < y1; ++y) {
                const int local = y - kCropY;
                if (local >= 0 && local < kCropH && maskX0[local] < maskX1[local]) {
                    span.include(kCropX + maskX0[local], kCropX + maskX1[local]);
                }
                for (int x = 0; x < kSide; ++x) {
                    const TurnPoint scene = scenePoint(x, y);
                    const float dx = scene.x - kCenter;
                    const float dy = scene.y - kCenter;
                    if (inRing(dx * dx + dy * dy)) {
                        span.include(x, x + 1);
                        ++count;
                    }
                }
                if (flashX0[y] < flashX1[y]) flashSpan.include(flashX0[y], flashX1[y]);
            }
            windows[strip] = span.window();
            if (span.first < span.end) flashSpan.include(span.first, span.end);
            flashWindows[strip] = flashSpan.window();
        }

        if (count == 0) return false;
        ringPixels = static_cast<RingPixel *>(heap_caps_malloc(
            count * sizeof(RingPixel), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!ringPixels) return false;
        int index = 0;
        constexpr float kAngleScale = kRingPeriod / kTau;
        for (int strip = 0; strip < kStripCount; ++strip) {
            ringStripFirst[strip] = index;
            const StripWindow window = windows[strip];
            const StripWindow flashWindow = flashWindows[strip];
            const int y0 = strip * kStripRows;
            const int y1 = std::min(y0 + kStripRows, kSide);
            for (int y = y0; y < y1; ++y) {
                for (int x = window.x; x < window.x + window.width; ++x) {
                    // Angle and radius are the scene's.
                    const TurnPoint scene = scenePoint(x, y);
                    const float dx = scene.x - kCenter;
                    const float dy = scene.y - kCenter;
                    const float squared = dx * dx + dy * dy;
                    if (!inRing(squared)) continue;
                    const float radius = std::sqrt(squared);
                    float angle = std::atan2(dy, dx);
                    if (angle < 0.0f) angle += kTau;
                    const int fixed = static_cast<int>(std::lround(angle * kAngleScale)) % kRingPeriod;
                    const float radial = (radius - kRingMinRadius)
                        / (kRingMaxRadius - kRingMinRadius) * (kRingRadii - 1);
                    const int cell = std::min(static_cast<int>(radial), kRingRadii - 1);
                    const int frac = std::clamp(
                        static_cast<int>((radial - cell) * 255.0f + 0.5f), 0, 255);
                    const int row = y - y0;
                    ringPixels[index++] = {
                        static_cast<uint16_t>((row * window.width + x - window.x) * 3),
                        static_cast<uint16_t>((row * flashWindow.width + x - flashWindow.x) * 3),
                        static_cast<uint16_t>(fixed), static_cast<uint8_t>(cell),
                        static_cast<uint8_t>(frac)};
                }
            }
        }
        ringStripFirst[kStripCount] = index;
        return true;
    }

    void buildLevelMap() {
        for (int level = 0; level <= 99; ++level) {
            int best = 0;
            int bestDistance = 1000;
            for (int i = 0; i < kFillCount; ++i) {
                const int distance = std::abs(atlas.fillLevel(i) - level);
                if (distance < bestDistance) {
                    bestDistance = distance;
                    best = i;
                }
            }
            levelToFill[level] = best;
        }
    }

    void selectFill(int index) {
        fillBuf = fillKeyframes + index * kCropPixels;
    }

    SIRI6_HOT void applyFillRows(int y0, int y1) {
        const int local0 = std::max(0, y0 - kCropY);
        const int local1 = std::min(kCropH, y1 - kCropY);
        if (local0 >= local1) return;
        for (int y = local0; y < local1; ++y) {
            for (int x = maskX0[y]; x < maskX1[y]; ++x) {
                const int i = y * kCropW + x;
                const int alpha = maskCopy[i];
                if (alpha == 0) continue;
                uint8_t fill[3];
                rgb565(fillBuf[i], fill);
                const int target = ((kCropY + y) * kSide + kCropX + x) * 3;
                if (alpha == 255) {
                    std::memcpy(sceneFb + target, fill, 3);
                } else {
                    for (int c = 0; c < 3; ++c) {
                        sceneFb[target + c] = static_cast<uint8_t>(
                            (baseFb[target + c] * (255 - alpha) + fill[c] * alpha + 127) >> 8);
                    }
                }
            }
        }
    }

    void copyProfile(int index) {
        profileStart = atlas.ringStart(index);
        profileLength = atlas.ringLength(index);
        const uint8_t *source = atlas.ringData(index);
        uint8_t *target = ringProfile;
        const int count = profileLength * kRingRadii;
        for (int i = 0; i < count; ++i) {
            rgb565(read16(source + i * 2), target + i * 3);
        }
    }

    static int ringOrigin(float angle, int profileStart) {
        constexpr float kAngleScale = kRingPeriod / kTau;
        const int fixed = static_cast<int>(std::lround(angle * kAngleScale));
        return ((fixed + profileStart * 16) % kRingPeriod + kRingPeriod) % kRingPeriod;
    }

    template <bool Wide>
    SIRI6_HOT void drawRingRange(uint8_t *buffer, int begin, int end, int length, int origin) {
        for (int i = begin; i < end; ++i) {
            const RingPixel &pixel = ringPixels[i];
            int relative = pixel.angle - origin;
            if (relative < 0) relative += kRingPeriod;
            const int slot = relative >> 4;
            if (slot >= length) continue;
            const uint8_t *column = ringProfile + slot * kRingRadii * 3;
            const int r0 = pixel.radius;
            const int r1 = std::min(r0 + 1, kRingRadii - 1);
            const int frac = pixel.frac;
            const uint8_t *a = column + r0 * 3;
            const uint8_t *b = column + r1 * 3;
            const int target = Wide ? pixel.flashOffset : pixel.offset;
            for (int c = 0; c < 3; ++c) {
                const int ringValue = (a[c] * (255 - frac) + b[c] * frac + 127) >> 8;
                const int value = buffer[target + c] + ringValue;
                buffer[target + c] = static_cast<uint8_t>(std::min(value, 255));
            }
        }
    }

    SIRI6_HOT void addFlashRows(uint8_t *buffer, StripWindow window,
                                    int y0, int rows, unsigned amount) {
        uint8_t fiveBit[32];
        uint8_t sixBit[64];
        for (unsigned i = 0; i < 32; ++i) {
            fiveBit[i] = (((i << 3) | (i >> 2)) * amount + 128) >> 8;
        }
        for (unsigned i = 0; i < 64; ++i) {
            sixBit[i] = (((i << 2) | (i >> 4)) * amount + 128) >> 8;
        }
        for (int row = 0; row < rows; ++row) {
            const int y = y0 + row;
            const int first = flashX0[y];
            const int end = flashX1[y];
            if (first >= end) continue;
            const uint16_t *flash = flashBuf + y * kSide + first;
            uint8_t *pixel = buffer + (row * window.width + first - window.x) * 3;
            for (int x = first; x < end; ++x, ++flash, pixel += 3) {
                const unsigned value = *flash;
                if (value == 0) continue;
                pixel[0] = std::min(255, pixel[0] + fiveBit[value >> 11]);
                pixel[1] = std::min(255, pixel[1] + sixBit[(value >> 5) & 63]);
                pixel[2] = std::min(255, pixel[2] + fiveBit[value & 31]);
            }
        }
    }

    Atlas atlas;
    bool initialized = false;
    uint8_t *uprightFb = nullptr;  // the launcher's background
    uint8_t *baseFb = nullptr;     // panel orientation
    uint8_t *sceneFb = nullptr;    // panel orientation
    uint8_t *strips[2]{};
    uint16_t *fillKeyframes = nullptr;
    uint16_t *fillBuf = nullptr;
    uint8_t *maskCopy = nullptr;
    uint16_t maskX0[kCropH]{};
    uint16_t maskX1[kCropH]{};
    uint16_t *flashBuf = nullptr;
    uint16_t flashX0[kSide]{};
    uint16_t flashX1[kSide]{};
    bool flashPeakPresented = false;
    uint8_t *ringProfile = nullptr;
    RingPixel *ringPixels = nullptr;
    StripWindow windows[kStripCount]{};
    StripWindow flashWindows[kStripCount]{};
    bool flashWasActive = false;
    int ringStripFirst[kStripCount + 1]{};
    int levelToFill[100]{};
    int fillCurrent = -1;
    int lastProfile = -1;
    int profileStart = 0;
    int profileLength = 0;
    Speech speech{};
    int thinkingMs = kMinThinkingMs;
    uint32_t randomState = 1;
    int64_t cycleStartMs = 0;
};

}  // namespace

#if !defined(__XTENSA__)
Siri6Timing siri6Timing() {
    Scene &scene = siri6Scene();
    return scene.ready() ? static_cast<Siri6Scene &>(scene).timing() : Siri6Timing{};
}

void setSiri6Atlas(const uint8_t *bytes, size_t size) {
    atlasBytes = bytes;
    atlasSize = size;
}
#endif

Scene &siri6Scene() {
    static Scene *scene = []() -> Scene * {
        void *storage = heap_caps_malloc(sizeof(Siri6Scene), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (storage) return new (storage) Siri6Scene;
        static class UnavailableScene final : public Scene {
        public:
            bool ready() const override { return false; }
            bool streams() const override { return true; }
            int bandTop() const override { return 0; }
            int bandHeight() const override { return 0; }
            void build(uint16_t *, uint16_t *, uint32_t) override {}
            void render(float, uint32_t) override {}
        } unavailable;
        return &unavailable;
    }();
    return *scene;
}

}  // namespace siri
