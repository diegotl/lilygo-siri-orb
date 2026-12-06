// Minimal CO5300 AMOLED driver over QSPI, written against ESP-IDF's
// spi_master.
//
// Protocol (CO5300 QSPI interface):
// - Register write: opcode 0x02 on one line, 24-bit address 0x00 <reg> 0x00,
//   then the parameter bytes, all on one line.
// - Pixel write: opcode 0x32 on one line, address 0x00 0x2C 0x00 (RAMWR) or
//   0x00 0x3C 0x00 (memory write continue), then the pixel bytes on four
//   lines.
// Chip select is driven by hand so one pixel write can span several SPI
// transactions.

#include "co5300.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "pin_config.h"

namespace co5300 {
namespace {

// Commands.
constexpr uint8_t kSleepOut = 0x11;
constexpr uint8_t kInversionOff = 0x20;
constexpr uint8_t kDisplayOn = 0x29;
constexpr uint8_t kColumnSet = 0x2A;
constexpr uint8_t kRowSet = 0x2B;
constexpr uint8_t kMemoryWrite = 0x2C;
constexpr uint8_t kAccessControl = 0x36;  // MADCTL
constexpr uint8_t kPixelFormat = 0x3A;
constexpr uint8_t kBrightness = 0x51;
constexpr uint8_t kDisplayControl = 0x53;
constexpr uint8_t kSunlightEnhance = 0x58;
constexpr uint8_t kHbmBrightness = 0x63;
constexpr uint8_t kSpiModeControl = 0xC4;
constexpr uint8_t kCommandPage = 0xFE;

constexpr uint8_t kOpRegister = 0x02;
constexpr uint8_t kOpPixels = 0x32;

constexpr spi_host_device_t kHost = SPI2_HOST;
// Bytes per SPI transaction of a pixel write. Buffers outside DMA-capable
// RAM (PSRAM) are copied through a temporary internal buffer of this size.
constexpr uint32_t kChunkBytes = 32768;

spi_device_handle_t device = nullptr;
int16_t window_x = -1;
int16_t window_y = -1;
int16_t window_w = -1;
int16_t window_h = -1;

inline void select() { gpio_set_level(static_cast<gpio_num_t>(LCD_CS), 0); }
inline void deselect() { gpio_set_level(static_cast<gpio_num_t>(LCD_CS), 1); }

// The pixel transfer pushAsync() leaves running, if any.
spi_transaction_ext_t async_transaction;
bool async_busy = false;

void waitAsync() {
    if (async_busy) {
        spi_transaction_t *done = nullptr;
        spi_device_get_trans_result(device, &done, portMAX_DELAY);
        deselect();
        async_busy = false;
    }
}

// Callers wait for a running pushAsync() (waitAsync) before they lower chip
// select.
void transmit(spi_transaction_ext_t &t) {
    spi_device_polling_transmit(device, &t.base);
}

// Register write with up to four parameter bytes.
void writeRegister(uint8_t reg, const uint8_t *data, size_t len) {
    waitAsync();
    spi_transaction_ext_t t;
    memset(&t, 0, sizeof(t));
    t.base.flags = len > 0 ? SPI_TRANS_USE_TXDATA : 0;
    t.base.cmd = kOpRegister;
    t.base.addr = static_cast<uint32_t>(reg) << 8;
    if (len > 0) {
        memcpy(t.base.tx_data, data, len);
    }
    t.base.length = len * 8;
    select();
    transmit(t);
    deselect();
}

void writeRegister(uint8_t reg) { writeRegister(reg, nullptr, 0); }

void writeRegister8(uint8_t reg, uint8_t value) {
    writeRegister(reg, &value, 1);
}

void writeRange(uint8_t reg, uint16_t first, uint16_t last) {
    const uint8_t data[4] = {
        static_cast<uint8_t>(first >> 8), static_cast<uint8_t>(first),
        static_cast<uint8_t>(last >> 8), static_cast<uint8_t>(last)};
    writeRegister(reg, data, sizeof(data));
}

void setWindow(int16_t x, int16_t y, int16_t w, int16_t h) {
    if (x != window_x || y != window_y || w != window_w || h != window_h) {
        writeRange(kColumnSet, x + LCD_COL_OFFSET, x + w - 1 + LCD_COL_OFFSET);
        writeRange(kRowSet, y, y + h - 1);
        window_x = x;
        window_y = y;
        window_w = w;
        window_h = h;
    }
}

// Pixel bytes into the current window, starting at its top-left corner.
void writePixels(const uint8_t *data, uint32_t len) {
    waitAsync();
    spi_transaction_ext_t t;
    memset(&t, 0, sizeof(t));
    bool first = true;
    select();
    while (len > 0) {
        const uint32_t chunk = len < kChunkBytes ? len : kChunkBytes;
        if (first) {
            t.base.flags = SPI_TRANS_MODE_QIO;
            t.base.cmd = kOpPixels;
            t.base.addr = static_cast<uint32_t>(kMemoryWrite) << 8;
            first = false;
        } else {
            // Continuation: data only, chip select still low.
            t.base.flags = SPI_TRANS_MODE_QIO | SPI_TRANS_VARIABLE_CMD
                           | SPI_TRANS_VARIABLE_ADDR | SPI_TRANS_VARIABLE_DUMMY;
            t.command_bits = 0;
            t.address_bits = 0;
            t.dummy_bits = 0;
        }
        t.base.tx_buffer = data;
        t.base.length = chunk * 8;
        transmit(t);
        data += chunk;
        len -= chunk;
    }
    deselect();
}

}  // namespace

bool begin(uint32_t clock_hz) {
    gpio_config_t cs = {};
    cs.pin_bit_mask = 1ULL << LCD_CS;
    cs.mode = GPIO_MODE_OUTPUT;
    gpio_config(&cs);
    deselect();

    spi_bus_config_t bus = {};
    bus.data0_io_num = LCD_SDIO0;
    bus.data1_io_num = LCD_SDIO1;
    bus.sclk_io_num = LCD_SCLK;
    bus.data2_io_num = LCD_SDIO2;
    bus.data3_io_num = LCD_SDIO3;
    bus.data4_io_num = -1;
    bus.data5_io_num = -1;
    bus.data6_io_num = -1;
    bus.data7_io_num = -1;
    bus.max_transfer_sz = kChunkBytes;
    bus.flags = SPICOMMON_BUSFLAG_MASTER | SPICOMMON_BUSFLAG_GPIO_PINS;
    if (spi_bus_initialize(kHost, &bus, SPI_DMA_CH_AUTO) != ESP_OK) {
        return false;
    }

    spi_device_interface_config_t dev = {};
    dev.command_bits = 8;
    dev.address_bits = 24;
    dev.mode = 0;
    dev.clock_speed_hz = static_cast<int>(clock_hz);
    dev.spics_io_num = -1;  // chip select by hand
    dev.flags = SPI_DEVICE_HALFDUPLEX;
    dev.queue_size = 1;
    if (spi_bus_add_device(kHost, &dev, &device) != ESP_OK) {
        return false;
    }
    // The panel is the only device on this bus.
    spi_device_acquire_bus(device, portMAX_DELAY);

    // Hardware reset.
    pinMode(LCD_RST, OUTPUT);
    digitalWrite(LCD_RST, HIGH);
    delay(10);
    digitalWrite(LCD_RST, LOW);
    delay(200);
    digitalWrite(LCD_RST, HIGH);
    delay(200);

    writeRegister(kSleepOut);
    delay(120);
    writeRegister8(kCommandPage, 0x00);     // user command page
    writeRegister8(kSpiModeControl, 0x80);  // QSPI pixel writes
    writeRegister8(kPixelFormat, 0x77);     // 24 bit/pixel (RGB888)
    writeRegister8(kDisplayControl, 0x20);  // brightness control on
    writeRegister8(kHbmBrightness, 0xFF);
    writeRegister8(kBrightness, 0x00);       // dark until the caller ramps up
    writeRegister8(kSunlightEnhance, 0x00);  // off
    writeRegister8(kAccessControl, 0x00);    // RGB order, no flips
    writeRegister(kInversionOff);

    // Clear to black before the panel turns on.
    constexpr size_t kRowPairBytes = LCD_WIDTH * 2 * 3;
    uint8_t *black = static_cast<uint8_t *>(
        heap_caps_calloc(1, kRowPairBytes, MALLOC_CAP_DMA));
    if (black != nullptr) {
        for (int y = 0; y < LCD_HEIGHT; y += 2) {
            push(0, y, LCD_WIDTH, 2, black);
        }
        heap_caps_free(black);
    }
    writeRegister(kDisplayOn);
    delay(10);
    return true;
}

void setBrightness(uint8_t level) { writeRegister8(kBrightness, level); }

void push(int16_t x, int16_t y, int16_t w, int16_t h, const void *pixels) {
    waitAsync();
    setWindow(x, y, w, h);
    writePixels(static_cast<const uint8_t *>(pixels),
                static_cast<uint32_t>(w) * h * 3);
}

void pushAsync(int16_t x, int16_t y, int16_t w, int16_t h, const void *pixels) {
    waitAsync();
    setWindow(x, y, w, h);
    const uint32_t len = static_cast<uint32_t>(w) * h * 3;
    if (len > kChunkBytes) {
        writePixels(static_cast<const uint8_t *>(pixels), len);
        return;
    }
    spi_transaction_ext_t &t = async_transaction;
    memset(&t, 0, sizeof(t));
    t.base.flags = SPI_TRANS_MODE_QIO;
    t.base.cmd = kOpPixels;
    t.base.addr = static_cast<uint32_t>(kMemoryWrite) << 8;
    t.base.tx_buffer = pixels;
    t.base.length = len * 8;
    select();
    spi_device_queue_trans(device, &t.base, portMAX_DELAY);
    async_busy = true;
}

void finishPush() { waitAsync(); }

}  // namespace co5300
