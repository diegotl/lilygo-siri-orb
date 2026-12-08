// T-Display-S3-AMOLED 1.75" "Arc" - Siri orb launcher.
//
// The display setup, buffer allocation, heartbeat and serial dump live here;
// the build links one renderer, picked by SIRI_VERSION (see platformio.ini).

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <string.h>

#if !defined(__XTENSA__)
#include <cstdlib>
#endif

#include "co5300.h"
#include "pin_config.h"
#include "siri_scene.h"

#ifndef SIRI_VERSION
#define SIRI_VERSION 27
#endif

#if SIRI_VERSION == 6
#define SIRI_LABEL "Siri 6"
#define SIRI_SCENE siri6Scene
#elif SIRI_VERSION == 26
#define SIRI_LABEL "Siri 26"  // name in the serial log
#define SIRI_SCENE siri26Scene
#elif SIRI_VERSION == 27
#define SIRI_LABEL "Siri 27"
#define SIRI_SCENE siri27Scene
#else
#error "SIRI_VERSION must be 6, 26 or 27"
#endif

namespace {

constexpr int W = LCD_WIDTH;
constexpr int H = LCD_HEIGHT;
constexpr uint32_t kHeartbeatMs = 30000;

uint16_t *background_buffer = nullptr;
uint16_t *band_buffer = nullptr;
uint16_t *dump_frame_buffer = nullptr;
bool band_buffer_internal = false;
constexpr int kBpp = 3;  // RGB888 scene buffers
constexpr size_t kBufferBytes = static_cast<size_t>(W) * H * kBpp;

uint32_t start_ms = 0;
uint32_t last_heartbeat_ms = 0;
uint32_t heartbeat_frames = 0;
// Time spent rendering and pushing to the panel since the last heartbeat.
uint64_t heartbeat_render_us = 0;
uint64_t heartbeat_push_us = 0;
uint32_t total_frames = 0;
int scene_band_top = 0;
int scene_band_height = 0;
bool streaming = false;  // the scene sends its own strips (Scene::streams)

siri::Scene &activeScene() { return siri::SIRI_SCENE(); }

// Streaming scenes send their strips here; while a frame dump is being
// captured, the strips are copied into the dump frame too.
class LauncherPanel final : public siri::Panel {
public:
    bool capture = false;

    void push(int16_t x, int16_t y, int16_t w, int16_t h,
              const uint8_t *pixels) override {
#if SIRI_VERSION == 6
        const uint32_t start = micros();
#endif
        co5300::pushAsync(x, y, w, h, pixels);
#if SIRI_VERSION == 6
        heartbeat_push_us += micros() - start;
#endif
        if (capture) {
            uint8_t *frame = reinterpret_cast<uint8_t *>(dump_frame_buffer);
            for (int row = 0; row < h; ++row) {
                memcpy(frame + (static_cast<size_t>(y + row) * W + x) * kBpp,
                       pixels + static_cast<size_t>(row) * w * kBpp,
                       static_cast<size_t>(w) * kBpp);
            }
        }
    }

    void finish() override {
#if SIRI_VERSION == 6
        const uint32_t start = micros();
#endif
        co5300::finishPush();
#if SIRI_VERSION == 6
        heartbeat_push_us += micros() - start;
#endif
    }
};

LauncherPanel panel;

// Pushes full-width rows of the scene (background or band).
void pushSceneBuffer(int16_t y, uint16_t *buffer, int16_t height) {
    co5300::push(0, y, W, height, buffer);
}

void pushPatches(siri::Scene &scene) {
    const siri::Patch *list = nullptr;
    const int count = scene.patches(list);
    for (int i = 0; i < count; ++i) {
        co5300::push(list[i].x, list[i].y, list[i].w, list[i].h,
                     list[i].pixels);
    }
}

// Assembles the frame on screen from the background, band and patches.
void assembleDumpFrame() {
    constexpr size_t bpp = kBpp;
    uint8_t *frame = reinterpret_cast<uint8_t *>(dump_frame_buffer);
    memcpy(frame, background_buffer, kBufferBytes);
    memcpy(frame + static_cast<size_t>(scene_band_top) * W * bpp, band_buffer,
           static_cast<size_t>(scene_band_height) * W * bpp);

    const siri::Patch *list = nullptr;
    const int count = activeScene().patches(list);
    for (int i = 0; i < count; ++i) {
        const uint8_t *pixels =
            reinterpret_cast<const uint8_t *>(list[i].pixels);
        for (int row = 0; row < list[i].h; ++row) {
            memcpy(frame
                       + (static_cast<size_t>(list[i].y + row) * W + list[i].x)
                             * bpp,
                   pixels + static_cast<size_t>(row) * list[i].w * bpp,
                   static_cast<size_t>(list[i].w) * bpp);
        }
    }
}

void writeDumpFrame() {
    constexpr size_t bpp = kBpp;
    const uint8_t *frame = reinterpret_cast<const uint8_t *>(dump_frame_buffer);
    constexpr int out_w = W / 2;
    constexpr int out_h = H / 2;

    Serial.printf("P6\n%d %d\n255\n", out_w, out_h);
    for (int y = 0; y < H; y += 2) {
        for (int x = 0; x < W; x += 2) {
            Serial.write(frame + (static_cast<size_t>(y) * W + x) * bpp, bpp);
        }
    }
}

}  // namespace

void setup() {
    Serial.begin(115200);
    delay(400);
    Serial.println();
    Serial.println("T-Display-S3-AMOLED 1.75 Arc - " SIRI_LABEL);

    siri::Scene &scene = activeScene();
    streaming = scene.streams();
    scene_band_top = streaming ? 0 : scene.bandTop();
    scene_band_height = streaming ? 0 : scene.bandHeight();

    background_buffer = static_cast<uint16_t *>(
        heap_caps_malloc(kBufferBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    dump_frame_buffer = static_cast<uint16_t *>(
        heap_caps_malloc(kBufferBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));

    if (!streaming) {
        const size_t band_bytes =
            static_cast<size_t>(scene_band_height) * W * kBpp;
        band_buffer = static_cast<uint16_t *>(heap_caps_malloc(
            band_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        band_buffer_internal = band_buffer != nullptr;

        if (band_buffer == nullptr) {
            band_buffer = static_cast<uint16_t *>(heap_caps_malloc(
                band_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        }
    }

    if (background_buffer == nullptr || dump_frame_buffer == nullptr
        || (!streaming && band_buffer == nullptr)) {
        Serial.println("Allocation for Siri framebuffers failed");
        while (true) {
            delay(1000);
        }
    }

    const uint32_t seed = esp_random();
    scene.build(background_buffer, band_buffer, seed);
#if SIRI_VERSION == 6
    if (!scene.ready()) {
        Serial.println("Siri 6 atlas or scene buffers could not be initialized");
#ifdef __XTENSA__
        while (true) delay(1000);
#else
        std::exit(1);
#endif
    }
#endif
    if (!streaming) {
        scene.render(0.0f, 0);
    }

    pinMode(LCD_EN, OUTPUT);
    digitalWrite(LCD_EN, HIGH);
    delay(20);

    // 80 MHz QSPI; the panel comes up black, in RGB888, at brightness 0.
    if (!co5300::begin(80000000)) {
        Serial.println("Display bus initialization failed");
        while (true) {
            delay(1000);
        }
    }

    // Ramp up to the scene's panel brightness.
    const int target_brightness = scene.brightness();
    for (int brightness = 0; brightness <= target_brightness; ++brightness) {
        co5300::setBrightness(static_cast<uint8_t>(brightness));
        delay(2);
    }

    start_ms = millis();
    last_heartbeat_ms = start_ms;

    pushSceneBuffer(0, background_buffer, H);
    if (streaming) {
        scene.renderStreamed(0.0f, 0, panel);
        panel.finish();
    } else {
        pushSceneBuffer(scene_band_top, band_buffer, scene_band_height);
        pushPatches(scene);
    }

    Serial.printf("Display: %u x %u, %s, seed=%lu, rgb888, band=",
                  static_cast<unsigned>(W), static_cast<unsigned>(H),
                  SIRI_LABEL, static_cast<unsigned long>(seed));
    if (streaming) {
        Serial.println("streamed");
    } else {
        Serial.printf("%s, %d..%d\n", band_buffer_internal ? "SRAM" : "PSRAM",
                      scene_band_top, scene_band_top + scene_band_height - 1);
    }
    heartbeat_push_us = 0;
    Serial.println("Siri orb running");
}

void loop() {
    const uint32_t now = millis();

    bool dump = false;
    if (Serial.available()) {
        const int command = Serial.read();
        dump = command == 'd';
    }

    const float time = static_cast<float>(now - start_ms) / 1000.0f;

    siri::Scene &scene = activeScene();
    if (streaming) {
        // A dump captures the strips of this frame as they are sent.
        if (dump) {
            memcpy(dump_frame_buffer, background_buffer, kBufferBytes);
            panel.capture = true;
        }
        // Streaming lets DMA overlap rendering with transfers.
#if SIRI_VERSION == 6
        const uint64_t push_before = heartbeat_push_us;
#endif
        const uint32_t render_start = micros();
        scene.renderStreamed(time, total_frames, panel);
        uint32_t render_elapsed = micros() - render_start;
#if SIRI_VERSION == 6
        render_elapsed -= heartbeat_push_us - push_before;
#endif
        heartbeat_render_us += render_elapsed;
        if (dump) {
            panel.capture = false;
            panel.finish();
            writeDumpFrame();
        }
    } else {
        if (dump) {
            assembleDumpFrame();
            writeDumpFrame();
        }
        const uint32_t render_start = micros();
        scene.render(time, total_frames);
        const uint32_t push_start = micros();
        pushSceneBuffer(scene_band_top, band_buffer, scene_band_height);
        if (scene.patchesChanged()) {
            pushPatches(scene);
        }
        const uint32_t push_end = micros();
        heartbeat_render_us += push_start - render_start;
        heartbeat_push_us += push_end - push_start;
    }

    ++total_frames;
    ++heartbeat_frames;

    if (now - last_heartbeat_ms >= kHeartbeatMs
        && Serial.availableForWrite() >= 128) {
        const uint32_t elapsed = now - last_heartbeat_ms;
        const float fps = static_cast<float>(heartbeat_frames) * 1000.0f
                          / static_cast<float>(elapsed);

        const float frames = heartbeat_frames > 0 ? heartbeat_frames : 1;
        Serial.printf(
            "Heartbeat: %s frames=%lu fps=%.1f render=%.2fms push=%.2fms "
            "heap=%u psram=%u cpu=%u MHz\n",
            SIRI_LABEL, static_cast<unsigned long>(total_frames), fps,
            heartbeat_render_us / 1000.0f / frames,
            heartbeat_push_us / 1000.0f / frames, ESP.getFreeHeap(),
            ESP.getFreePsram(), ESP.getCpuFreqMHz());
        heartbeat_render_us = 0;
        heartbeat_push_us = 0;

        last_heartbeat_ms = now;
        heartbeat_frames = 0;
    }
}
