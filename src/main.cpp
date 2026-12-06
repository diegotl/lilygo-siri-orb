// T-Display-S3-AMOLED 1.75" "Arc" - Siri orb launcher.
//
// The display setup, buffer allocation, heartbeat and serial dump live here;
// the Siri 27 renderer (the iOS 27 Siri animations) is in siri_27.cpp.

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "co5300.h"
#include "pin_config.h"
#include "siri_scene.h"

// Name in the serial log.
#define SIRI_LABEL "Siri 27"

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
uint32_t total_frames = 0;
int scene_band_top = 0;
int scene_band_height = 0;

siri::Scene &activeScene() { return siri::siri27Scene(); }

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

void dumpFramePpm() {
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
    scene_band_top = scene.bandTop();
    scene_band_height = scene.bandHeight();

    background_buffer = static_cast<uint16_t *>(
        heap_caps_malloc(kBufferBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    dump_frame_buffer = static_cast<uint16_t *>(
        heap_caps_malloc(kBufferBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));

    const size_t band_bytes = static_cast<size_t>(scene_band_height) * W * kBpp;
    band_buffer = static_cast<uint16_t *>(
        heap_caps_malloc(band_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    band_buffer_internal = band_buffer != nullptr;

    if (band_buffer == nullptr) {
        band_buffer = static_cast<uint16_t *>(
            heap_caps_malloc(band_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }

    if (background_buffer == nullptr || dump_frame_buffer == nullptr
        || band_buffer == nullptr) {
        Serial.println("Allocation for Siri framebuffers failed");
        while (true) {
            delay(1000);
        }
    }

    const uint32_t seed = esp_random();
    scene.build(background_buffer, band_buffer, seed);
    scene.render(0.0f, 0);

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
    pushSceneBuffer(scene_band_top, band_buffer, scene_band_height);
    pushPatches(scene);

    Serial.printf("Display: %u x %u, %s, seed=%lu, rgb888, band=%s, %d..%d\n",
                  static_cast<unsigned>(W), static_cast<unsigned>(H),
                  SIRI_LABEL, static_cast<unsigned long>(seed),
                  band_buffer_internal ? "SRAM" : "PSRAM", scene_band_top,
                  scene_band_top + scene_band_height - 1);
    Serial.println("Siri orb running");
}

void loop() {
    const uint32_t now = millis();

    if (Serial.available()) {
        const int command = Serial.read();
        if (command == 'd') {
            dumpFramePpm();
        }
    }

    const float time = static_cast<float>(now - start_ms) / 1000.0f;

    siri::Scene &scene = activeScene();
    scene.render(time, total_frames);
    pushSceneBuffer(scene_band_top, band_buffer, scene_band_height);
    if (scene.patchesChanged()) {
        pushPatches(scene);
    }

    ++total_frames;
    ++heartbeat_frames;

    if (now - last_heartbeat_ms >= kHeartbeatMs
        && Serial.availableForWrite() >= 128) {
        const uint32_t elapsed = now - last_heartbeat_ms;
        const float fps = static_cast<float>(heartbeat_frames) * 1000.0f
                          / static_cast<float>(elapsed);

        Serial.printf(
            "Heartbeat: %s frames=%lu fps=%.1f heap=%u psram=%u cpu=%u MHz\n",
            SIRI_LABEL, static_cast<unsigned long>(total_frames), fps,
            ESP.getFreeHeap(), ESP.getFreePsram(), ESP.getCpuFreqMHz());

        last_heartbeat_ms = now;
        heartbeat_frames = 0;
    }
}
