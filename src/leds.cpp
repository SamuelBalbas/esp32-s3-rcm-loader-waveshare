// 8-LED WS2812 status ring via RMT. Direct port of the sibling project
// (status_rgb.c, Apache-2.0 / compatible), adapted for Arduino-ESP32.

#include "leds.h"

#include <cstddef>
#include <cstdint>

#include "driver/rmt_tx.h"

static constexpr int      LED_COUNT         = 8;
static constexpr uint8_t  BRIGHTNESS        = 12;
static constexpr uint32_t RMT_RESOLUTION_HZ = 20000000;
static constexpr uint32_t RESET_HALF_TICKS  = RMT_RESOLUTION_HZ / 1000000 * 160;
static constexpr uint32_t TX_TIMEOUT_MS     = 20;
static constexpr int      LED_GPIO          = 48;

// Byte order R, G, B verified on the Waveshare board (GRB showed magenta as cyan).
static const uint8_t colors_rgb[][3] = {
    [RGB_OFF]     = {0, 0, 0},
    [RGB_WHITE]   = {BRIGHTNESS, BRIGHTNESS, BRIGHTNESS},
    [RGB_YELLOW]  = {BRIGHTNESS, BRIGHTNESS, 0},
    [RGB_GREEN]   = {0, BRIGHTNESS, 0},
    [RGB_BLUE]    = {0, 0, BRIGHTNESS},
    [RGB_RED]     = {BRIGHTNESS, 0, 0},
    [RGB_MAGENTA] = {BRIGHTNESS, 0, BRIGHTNESS},
};

static const rmt_symbol_word_t bits[] = {
    {.duration0 = 7,  .level0 = 1, .duration1 = 18, .level1 = 0},
    {.duration0 = 14, .level0 = 1, .duration1 = 12, .level1 = 0},
};
static const rmt_symbol_word_t reset = {
    .duration0 = (uint16_t)RESET_HALF_TICKS, .level0 = 0,
    .duration1 = (uint16_t)RESET_HALF_TICKS, .level1 = 0,
};

static rmt_channel_handle_t tx_channel = nullptr;
static rmt_encoder_handle_t copy_encoder = nullptr;
static rmt_symbol_word_t frame[1 + LED_COUNT * sizeof(colors_rgb[0]) * 8 + 1];

bool rgbInit() {
    if (tx_channel != nullptr) return true;

    rmt_tx_channel_config_t tx_config = {};
    tx_config.gpio_num          = (gpio_num_t)LED_GPIO;
    tx_config.clk_src           = RMT_CLK_SRC_DEFAULT;
    tx_config.resolution_hz     = RMT_RESOLUTION_HZ;
    tx_config.mem_block_symbols = 96;
    tx_config.trans_queue_depth = 1;
    tx_config.flags.init_level  = 0;

    if (rmt_new_tx_channel(&tx_config, &tx_channel) != ESP_OK) return false;

    rmt_copy_encoder_config_t enc_config = {};
    if (rmt_new_copy_encoder(&enc_config, &copy_encoder) != ESP_OK) {
        rmt_del_channel(tx_channel);
        tx_channel = nullptr;
        return false;
    }

    if (rmt_enable(tx_channel) != ESP_OK) {
        rmt_del_encoder(copy_encoder);
        rmt_del_channel(tx_channel);
        copy_encoder = nullptr;
        tx_channel   = nullptr;
        return false;
    }

    return true;
}

bool rgbSet(RgbState state) {
    if ((unsigned)state >= sizeof(colors_rgb) / sizeof(colors_rgb[0])) return false;
    if (tx_channel == nullptr) return false;

    // RMT can still be reading the frame after a previous wait timed out.
    if (rmt_tx_wait_all_done(tx_channel, 0) != ESP_OK) return false;

    size_t index = 0;
    frame[index++] = reset;
    for (unsigned led = 0; led < LED_COUNT; ++led) {
        for (size_t byte = 0; byte < sizeof(colors_rgb[0]); ++byte) {
            for (unsigned mask = 0x80; mask != 0; mask >>= 1) {
                frame[index++] = bits[(colors_rgb[state][byte] & mask) != 0];
            }
        }
    }
    frame[index] = reset;

    rmt_transmit_config_t tx_config = {};
    tx_config.loop_count              = 0;
    tx_config.flags.eot_level         = 0;
    tx_config.flags.queue_nonblocking = 1;

    if (rmt_transmit(tx_channel, copy_encoder, frame, sizeof(frame), &tx_config) != ESP_OK) {
        return false;
    }
    return rmt_tx_wait_all_done(tx_channel, TX_TIMEOUT_MS) == ESP_OK;
}
