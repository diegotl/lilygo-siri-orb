// Host-side preview harness.
//
// Compiles the real device launcher and renderer against fake Arduino
// headers and a fake display driver (co5300_host.h). It records two Siri 6
// cycles or one run of Siri 26 or 27 and writes PPM frames (frame_*.ppm) at
// 30 fps for Siri 26 or 60 fps for Siri 6 and 27, plus full-resolution
// frames (full_<ms>.ppm), to the
// directory given as the first argument (default /tmp/siri-host-<version>/).

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>
#include <string>

#include "Arduino.h"
#include "co5300_host.h"
#include "siri_scene.h"

extern void setup();
extern void loop();

namespace {

#if SIRI_VERSION == 6
constexpr int kStepsPerSecond = 60;

#elif SIRI_VERSION == 26
constexpr int kStepsPerSecond = 30;
// The orb never stops; 10 s show plenty of its motion.
constexpr int kSeconds = 10;
constexpr int kFullFrameMs[] = {1000, 3000, 5000, 8000};
#else
constexpr int kStepsPerSecond = 60;
// One full cycle: 10 s waves, 7 s dots, 1 s pause. Full-resolution frames:
// waves opening, waves, dots, dots scatter.
constexpr int kSeconds = 18;
constexpr int kFullFrameMs[] = {1000, 5000, 12000, 13000};
#endif
#if SIRI_VERSION != 6
constexpr int kSteps = kSeconds * kStepsPerSecond;
#endif

#if SIRI_VERSION == 6
int firstStepAt(int64_t ms) {
    return static_cast<int>((ms * kStepsPerSecond + 999) / 1000);
}
#endif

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

#if SIRI_VERSION == 6
    const char *atlasPath = std::getenv("SIRI6_ATLAS");
    std::ifstream input(atlasPath ? atlasPath : "assets/siri6/atlas.bin", std::ios::binary);
    if (!input) {
        std::fprintf(stderr, "Cannot read the bundled Siri 6 atlas.\n");
        return 1;
    }
    const std::vector<uint8_t> atlas((std::istreambuf_iterator<char>(input)),
                                     std::istreambuf_iterator<char>());
    siri::setSiri6Atlas(atlas.data(), atlas.size());
#endif

    setup();
#if SIRI_VERSION == 6
    const auto first = siri::siri6Timing();
    const int listening = first.listeningStartMs;
    const int thinking = first.thinkingStartMs;
    const int fullFrame = first.completionStartMs - 500;
    const int kFullFrameMs[] = {listening - 377, listening + first.listeningMs / 3,
                               thinking + 250, thinking + 500, thinking + 1000,
                               fullFrame, first.completionStartMs + 100};
    const int sheetTimes[] = {200, listening - 380, listening - 260, listening - 50,
                              listening + first.listeningMs / 3,
                              listening + first.listeningMs * 3 / 5,
                              thinking - 30, thinking + 250, thinking + 500,
                              thinking + 1000, fullFrame, first.completionStartMs + 100};
    const int secondStartStep = firstStepAt(first.durationMs);
    int kSteps = secondStartStep;
#endif
    writePpm(dir + "/frame_0000.ppm", 2);

    for (int step = 1; step <= kSteps; ++step) {
#if SIRI_VERSION == 6
        g_fake_millis = (step * 1000 + kStepsPerSecond - 1) / kStepsPerSecond;
#else
        g_fake_millis = step * 1000 / kStepsPerSecond;
#endif
        loop();
#if SIRI_VERSION == 6
        if (step == secondStartStep) {
            const auto second = siri::siri6Timing();
            if (second.startMs != first.durationMs) {
                std::fprintf(stderr, "Siri 6 did not advance to the second cycle.\n");
                return 1;
            }
            kSteps = firstStepAt(second.startMs + second.durationMs);
            const int secondMs = second.listeningMs;
            std::ofstream metadata(dir + "/timing.txt");
            metadata << fullFrame << ' ' << first.listeningMs << ' ' << secondMs << '\n';
            for (const int ms : sheetTimes) metadata << firstStepAt(ms) << ' ';
            metadata << '\n';
            if (!metadata) {
                std::fprintf(stderr, "Could not write Siri 6 timing metadata.\n");
                return 1;
            }
        }
#endif

        char path[256];
        std::snprintf(path, sizeof(path), "%s/frame_%04d.ppm", dir.c_str(), step);
        writePpm(path, 2);

        for (const int ms : kFullFrameMs) {
#if SIRI_VERSION == 6
            const int sample = firstStepAt(ms);
#else
            const int sample = ms * kStepsPerSecond / 1000;
#endif
            if (step == sample) {
                std::snprintf(path, sizeof(path), "%s/full_%05d.ppm",
                              dir.c_str(), ms);
                writePpm(path, 1);
            }
        }
    }

    std::printf("wrote %d frames to %s\n", kSteps + 1, dir.c_str());
    return 0;
}
