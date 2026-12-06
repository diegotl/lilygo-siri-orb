// Host-side preview harness.
//
// Compiles the real device launcher and renderer against fake Arduino
// headers and a fake display driver (co5300_host.h), runs one full cycle of
// the animation, and writes half-resolution PPM frames at 15 fps
// (frame_*.ppm) and a few full-resolution ones (full_<ms>.ppm) to the
// directory given as the first argument (default /tmp/siri-host-<version>/).

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "Arduino.h"
#include "co5300_host.h"

extern void setup();
extern void loop();

namespace {

// The run steps 30 loop iterations per second; every second one is saved
// (15 fps).
constexpr int kStepsPerSecond = 30;
#if SIRI_VERSION == 26
// The orb never stops; 10 s show plenty of its motion.
constexpr int kSeconds = 10;
constexpr int kFullFrameMs[] = {1000, 3000, 5000, 8000};
#else
// One full cycle: 10 s waves, 7 s dots, 1 s pause. Full-resolution frames:
// waves opening, waves, dots, dots scatter.
constexpr int kSeconds = 18;
constexpr int kFullFrameMs[] = {1000, 5000, 12000, 13000};
#endif
constexpr int kSteps = kSeconds * kStepsPerSecond;

#define SIRI_STR2(x) #x
#define SIRI_STR(x) SIRI_STR2(x)
std::string outputDir() {
    return std::string("/tmp/siri-host-") + SIRI_STR(SIRI_VERSION);
}

void writePpm(const std::string &path, int scale) {
    FILE *file = std::fopen(path.c_str(), "wb");
    if (file == nullptr) {
        std::perror(path.c_str());
        std::exit(1);
    }

    const int width = kCaptureWidth / scale;
    const int height = kCaptureHeight / scale;

    std::fprintf(file, "P6\n%d %d\n255\n", width, height);

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t offset =
                static_cast<size_t>(y * scale) * kCaptureWidth + x * scale;
            const uint8_t *pixel = g_capture + offset * 3;
            std::fwrite(pixel, 1, 3, file);
        }
    }

    std::fclose(file);
}

}  // namespace

int main(int argc, char **argv) {
    const std::string dir = argc > 1 ? argv[1] : outputDir();
    std::filesystem::create_directories(dir);

    setup();
    writePpm(dir + "/frame_0000.ppm", 2);

    int frame_index = 1;
    for (int step = 1; step <= kSteps; ++step) {
        g_fake_millis = static_cast<uint32_t>(step * 1000 / kStepsPerSecond);
        loop();

        if ((step % 2) == 0) {
            char path[256];
            std::snprintf(path, sizeof(path), "%s/frame_%04d.ppm", dir.c_str(),
                          frame_index++);
            writePpm(path, 2);
        }

        for (const int ms : kFullFrameMs) {
            if (step == ms * kStepsPerSecond / 1000) {
                char path[256];
                std::snprintf(path, sizeof(path), "%s/full_%05d.ppm",
                              dir.c_str(), ms);
                writePpm(path, 1);
            }
        }
    }

    std::printf("wrote %d frames to %s\n", frame_index, dir.c_str());
    return 0;
}
