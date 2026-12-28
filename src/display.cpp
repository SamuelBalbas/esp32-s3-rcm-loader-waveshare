// LCD GC9107 driver + 3x5 font + status panel renderer.
// Direct port of lcd.c and the draw/label code from the sibling project.

#include "display.h"
#include "leds.h"

#include <cstring>
#include <cstdint>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define LCD_SPI_HOST SPI3_HOST
#define LCD_SCLK GPIO_NUM_38
#define LCD_MOSI GPIO_NUM_39
#define LCD_RST  GPIO_NUM_40
#define LCD_DC   GPIO_NUM_45
#define LCD_CS   GPIO_NUM_21
#define LCD_BL   GPIO_NUM_46

enum {
    LCD_X_OFFSET   = 2,
    LCD_Y_OFFSET   = 1,
    LCD_STRIP_ROWS = 8,
    LCD_COL_ADDR   = 0x2A,
    LCD_ROW_ADDR   = 0x2B,
    LCD_RAM_WRITE  = 0x2C,
};

// GC9107 init sequence copied verbatim from the sibling's lcd.c
// (taken from Waveshare's 05_lvgl_example, uses the esp_lcd_gc9107 defaults
// with MADCTL=0xC8: MX+MY, BGR, no axis transpose).
static const struct {
    uint8_t command;
    uint8_t size;
    uint8_t delay_ms;
    uint8_t data[14];
} init_commands[] = {
    {0x11, 0, 120, {0}},
    {0x36, 1, 0, {0xC8}},
    {0x3A, 1, 0, {0x55}},
    {0xB0, 1, 0, {0xC0}},
    {0xB2, 1, 0, {0x2F}},
    {0xB3, 1, 0, {0x03}},
    {0xB6, 1, 0, {0x19}},
    {0xB7, 1, 0, {0x01}},
    {0xAC, 1, 0, {0xCB}},
    {0xAB, 1, 0, {0x0E}},
    {0xB4, 1, 0, {0x04}},
    {0xA8, 1, 0, {0x19}},
    {0xB8, 1, 0, {0x08}},
    {0xE8, 1, 0, {0x24}},
    {0xE9, 1, 0, {0x48}},
    {0xEA, 1, 0, {0x22}},
    {0xC6, 1, 0, {0x30}},
    {0xC7, 1, 0, {0x18}},
    {0xF0, 14, 0, {0x1F, 0x28, 0x04, 0x3E, 0x2A, 0x2E, 0x20, 0x00,
                   0x0C, 0x06, 0x00, 0x1C, 0x1F, 0x0F}},
    {0xF1, 14, 0, {0x00, 0x2D, 0x2F, 0x3C, 0x6F, 0x1C, 0x0B, 0x00,
                   0x00, 0x00, 0x07, 0x0D, 0x11, 0x0F}},
    {0x21, 0, 0, {0}},
    {0x11, 0, 120, {0}},
    {0x29, 0, 20, {0}},
};

static spi_device_handle_t lcd_spi = nullptr;
DMA_ATTR static uint8_t strip[LCD_STRIP_ROWS * LCD_WIDTH * sizeof(uint16_t)];

// Backing framebuffer used by drawPanel()
static uint16_t screen[LCD_HEIGHT][LCD_WIDTH];

static esp_err_t spi_write(spi_device_handle_t device, const void *data, size_t size) {
    spi_transaction_t transaction = {};
    transaction.length = size * 8;
    if (size <= sizeof(transaction.tx_data)) {
        transaction.flags = SPI_TRANS_USE_TXDATA;
        memcpy(transaction.tx_data, data, size);
    } else {
        transaction.tx_buffer = data;
    }
    return spi_device_polling_transmit(device, &transaction);
}

static esp_err_t lcd_command(spi_device_handle_t device, uint8_t command,
                             const uint8_t *data, size_t size) {
    gpio_set_level(LCD_DC, 0);
    gpio_set_level(LCD_CS, 0);
    esp_err_t err = spi_write(device, &command, sizeof(command));
    if (err == ESP_OK && size != 0) {
        gpio_set_level(LCD_DC, 1);
        err = spi_write(device, data, size);
    }
    gpio_set_level(LCD_CS, 1);
    return err;
}

bool lcdInit() {
    if (lcd_spi != nullptr) return true;

    gpio_set_level(LCD_CS, 1);
    gpio_set_level(LCD_RST, 1);
    gpio_set_level(LCD_BL, 0);
    gpio_config_t io = {};
    io.pin_bit_mask = (1ULL << LCD_CS) | (1ULL << LCD_DC) |
                      (1ULL << LCD_RST) | (1ULL << LCD_BL);
    io.mode = GPIO_MODE_OUTPUT;
    if (gpio_config(&io) != ESP_OK) return false;

    spi_bus_config_t bus_config = {};
    bus_config.sclk_io_num     = LCD_SCLK;
    bus_config.mosi_io_num     = LCD_MOSI;
    bus_config.miso_io_num     = -1;
    bus_config.quadwp_io_num   = -1;
    bus_config.quadhd_io_num   = -1;
    bus_config.max_transfer_sz = sizeof(strip);
    if (spi_bus_initialize(LCD_SPI_HOST, &bus_config, SPI_DMA_CH_AUTO) != ESP_OK) return false;

    spi_device_interface_config_t dev_config = {};
    dev_config.mode            = 0;
    dev_config.clock_speed_hz  = 40000000;
    dev_config.spics_io_num    = -1;
    dev_config.queue_size      = 1;
    dev_config.flags           = SPI_DEVICE_HALFDUPLEX;

    spi_device_handle_t device;
    if (spi_bus_add_device(LCD_SPI_HOST, &dev_config, &device) != ESP_OK) {
        spi_bus_free(LCD_SPI_HOST);
        return false;
    }

    vTaskDelay(pdMS_TO_TICKS(50) + 1);
    gpio_set_level(LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(50) + 1);
    gpio_set_level(LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120) + 1);

    for (size_t i = 0; i < sizeof(init_commands) / sizeof(init_commands[0]); ++i) {
        if (lcd_command(device, init_commands[i].command,
                        init_commands[i].data, init_commands[i].size) != ESP_OK) {
            spi_bus_remove_device(device);
            spi_bus_free(LCD_SPI_HOST);
            return false;
        }
        if (init_commands[i].delay_ms != 0) {
            vTaskDelay(pdMS_TO_TICKS(init_commands[i].delay_ms) + 1);
        }
    }

    gpio_set_level(LCD_BL, 1);
    lcd_spi = device;
    return true;
}

static esp_err_t lcdPresent(const uint16_t *pixels) {
    if (lcd_spi == nullptr) return ESP_ERR_INVALID_STATE;

    esp_err_t err = spi_device_acquire_bus(lcd_spi, portMAX_DELAY);
    if (err != ESP_OK) return err;

    const uint8_t cols[] = {0, LCD_X_OFFSET, 0, LCD_X_OFFSET + LCD_WIDTH - 1};
    const uint8_t rows[] = {0, LCD_Y_OFFSET, 0, LCD_Y_OFFSET + LCD_HEIGHT - 1};
    err = lcd_command(lcd_spi, LCD_COL_ADDR, cols, sizeof(cols));
    if (err == ESP_OK) err = lcd_command(lcd_spi, LCD_ROW_ADDR, rows, sizeof(rows));
    if (err == ESP_OK) {
        const uint8_t command = LCD_RAM_WRITE;
        gpio_set_level(LCD_DC, 0);
        gpio_set_level(LCD_CS, 0);
        err = spi_write(lcd_spi, &command, sizeof(command));
        gpio_set_level(LCD_DC, 1);

        for (size_t row = 0; err == ESP_OK && row < LCD_HEIGHT; row += LCD_STRIP_ROWS) {
            for (size_t i = 0; i < LCD_STRIP_ROWS * LCD_WIDTH; ++i) {
                uint16_t pixel = pixels[row * LCD_WIDTH + i];
                strip[2 * i]     = (uint8_t)(pixel >> 8);
                strip[2 * i + 1] = (uint8_t)pixel;
            }
            err = spi_write(lcd_spi, strip, sizeof(strip));
        }
        gpio_set_level(LCD_CS, 1);
    }

    spi_device_release_bus(lcd_spi);
    return err;
}

// -----------------------------------------------------------------------
// 3x5 bitmap font. Each glyph is 15 bits (5 rows x 3 cols), packed in
// octal so each digit codes one row (MSB = top row, LSB = bottom row).
// Characters beyond this subset render as blank.
// -----------------------------------------------------------------------
static uint16_t glyphOf(char c) {
    switch (c) {
        case 'A': return 025755;
        case 'B': return 065656;
        case 'C': return 034443;
        case 'D': return 065556;
        case 'E': return 074647;
        case 'F': return 074644;
        case 'G': return 034553;
        case 'H': return 055755;
        case 'I': return 072227;
        case 'J': return 011152;
        case 'K': return 055655;
        case 'L': return 044447;
        case 'M': return 057755;
        case 'N': return 057775;
        case 'O': return 025552;
        case 'P': return 065644;
        case 'Q': return 025573;
        case 'R': return 065655;
        case 'S': return 034216;
        case 'T': return 072222;
        case 'U': return 055557;
        case 'V': return 055552;
        case 'W': return 055775;
        case 'X': return 055255;
        case 'Y': return 055222;
        case 'Z': return 071247;
        case '0': return 075557;
        case '1': return 026227;
        case '4': return 055711;
        case '6': return 074757;
        case '7': return 071222;
        case '9': return 075717;
        case '8': return 075757;
        case '5': return 074617;
        case '3': return 071317;
        case '2': return 071747;
        case '+': return 002720;
        case '%': return 051245;
        case '-': return 000700;
        case '.': return 000002;
        default:  return 0;
    }
}

static void label(int y, int scale, uint16_t color, const char *s) {
    int width = ((int)strlen(s) * 4 - 1) * scale;
    if (width > LCD_WIDTH || y + 5 * scale > LCD_HEIGHT) return;
    int x = (LCD_WIDTH - width) / 2;
    for (; *s; ++s, x += 4 * scale) {
        uint16_t bits = glyphOf(*s);
        for (int i = 0; i < 15; ++i) {
            if (!(bits & (1 << (14 - i)))) continue;
            for (int dy = 0; dy < scale; ++dy)
                for (int dx = 0; dx < scale; ++dx)
                    screen[y + i/3*scale + dy][x + i%3*scale + dx] = color;
        }
    }
}

void drawPanel(const StatusPanel &p) {
    // Push color to the 8-LED ring first (always, even if LCD is dead).
    if (p.rgb_ok) {
        rgbSet(p.leds_on ? p.color : RGB_OFF);
    }
    if (!p.lcd_ok) return;

    memset(screen, 0, sizeof screen);
    uint16_t accent = (p.color == RGB_RED) ? 0xfaa8 : 0x47fb;

    label(7,  2, 0xffff, "WAVESHARE 0.85");
    for (int x = 7; x < 121; x++) screen[23][x] = accent;
    label(33, 3, accent, p.message);
    label(60, 2, p.flash_ok ? 0xffff : 0xfaa8, p.flash_ok ? "FLASH  8 MB" : "FLASH ERROR");
    label(77, 2, p.ram_ok   ? 0xffff : 0xfaa8, p.ram_ok   ? "PSRAM  8 MB" : "PSRAM ERROR");
    label(106, 2, accent, p.rgb_ok ? p.hint : "ERROR LED");

    lcdPresent(&screen[0][0]);
}

void drawPage(const char *title, const char *top, const char *middle,
              const char *bottom, const char *hint, int selected) {
    constexpr uint16_t accent = 0x47fb;
    memset(screen, 0, sizeof screen);
    label(7, 2, accent, title);
    const char *rows[] = {top, middle, bottom};
    for (int i = 0; i < 3; ++i) {
        int y = 28 + i * 25;
        if (i == selected) {
            for (int r = y - 5; r < y + 15; ++r)
                for (int x = 2; x < 126; ++x) screen[r][x] = accent;
        }
        label(y, 2, i == selected ? 0 : 0xffff, rows[i]);
    }
    label(107, 2, accent, hint);
    lcdPresent(&screen[0][0]);
}
