#include <Arduino.h>
#include <vector>
#include <usb_msc_disk.h>
#include <EspUsbHost.h>

#include <esp_attr.h>
#include <esp_system.h>
#include <esp_flash.h>
#include <esp_psram.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "RCM.h"
#include "display.h"
#include "leds.h"


// --- Waveshare ESP32-S3-LCD-0.85 pinout ---
// GPIO0  : KEY_MINUS  "-" button (hardware BOOT strap only; firmware ignores it)
// GPIO2  : BAT_EN     drive HIGH to stay on; LOW to power off the battery latch
// GPIO4  : KEY_PLUS   "+" button -> USB MSC mode (boot & runtime, exclusive)
// GPIO5  : KEY_PWR    PWR button -> short press powers off
// GPIO48 : WS2812 data in (8-LED chain)
// GPIO43/44 : UART0 TX/RX (ESP_TXD / ESP_RXD) for Serial0 debug output
// GPIO19/20 : native USB D-/D+ (USB Host + USB MSC)
// GPIO21/38/39/40/45/46 : LCD GC9107 (CS / SCK / MOSI / RST / DC / BL)

static constexpr uint8_t  BAT_EN_PIN           = 2;
static constexpr uint8_t  PLUS_BUTTON_PIN      = 4;
static constexpr uint8_t  PWR_BUTTON_PIN       = 5;

static constexpr uint32_t PLUS_BOOT_WINDOW_MS  = 3000;
static constexpr uint32_t PLUS_DEBOUNCE_MS     = 20;
static constexpr uint32_t PWR_BOOT_GRACE_MS    = 2000;
static constexpr uint32_t PWR_PRESS_MS         = 50;
static constexpr uint32_t BUTTON_TICK_MS       = 20;

// RTC retained token that survives esp_restart() but is undefined on a cold
// power-on. Only trusted after a software reset.
RTC_NOINIT_ATTR static uint32_t next_mode;
static constexpr uint32_t NEXT_MODE_DISK = 0x44534B31u;  // 'DSK1'

static int brightness = 20;   // (kept for RCM module compat, not used by LEDs)
std::vector<uint8_t> payload;

// true while the firmware is exposing the FAT partition as USB MSC. PLUS then
// does the opposite of normal: reboot into the regular RCM / payload flow.
static volatile bool in_msc_mode = false;

// Shared status panel. Updated by the main thread; rendered through drawPanel().
static StatusPanel panel = {};

static void setState(const char *message, RgbState color, const char *hint) {
    panel.message = message;
    panel.color   = color;
    panel.hint    = hint;
    drawPanel(panel);
}

// ---------------------------------------------------------------------------
// Power handling
// ---------------------------------------------------------------------------

static void powerLatchOn() {
    pinMode(BAT_EN_PIN, OUTPUT);
    digitalWrite(BAT_EN_PIN, HIGH);
}

static void powerOff() {
    Serial0.println("Power off (PWR press)");
    setState("APAGANDO", RGB_OFF, "HASTA PRONTO");
    delay(80);
    rgbSet(RGB_OFF);
    digitalWrite(BAT_EN_PIN, LOW);
    while (true) delay(1000);
}

// ---------------------------------------------------------------------------
// Independent button task. Runs in parallel with the main thread, so PWR
// and PLUS always react even while the USB Host stack is blocked.
// ---------------------------------------------------------------------------

static void buttonTask(void *) {
    pinMode(PWR_BUTTON_PIN,  INPUT_PULLUP);
    pinMode(PLUS_BUTTON_PIN, INPUT_PULLUP);

    const TickType_t pwrArmAt  = xTaskGetTickCount() + pdMS_TO_TICKS(PWR_BOOT_GRACE_MS);
    const TickType_t plusArmAt = xTaskGetTickCount() + pdMS_TO_TICKS(PWR_BOOT_GRACE_MS + 1000);

    const unsigned pwrTicks  = PWR_PRESS_MS / BUTTON_TICK_MS;   // >= 2 samples
    const unsigned plusTicks = 3;                                // ~60 ms debounce

    unsigned pwrHeld  = 0;
    unsigned plusHeld = 0;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(BUTTON_TICK_MS));

        // --- PWR: short press (>= PWR_PRESS_MS) -> power off ---
        // Grace period at boot so the press that turned the board on does
        // not immediately power it off again.
        if (xTaskGetTickCount() >= pwrArmAt) {
            if (digitalRead(PWR_BUTTON_PIN) == LOW) {
                pwrHeld++;
                if (pwrHeld >= pwrTicks) powerOff();   // never returns
            } else {
                pwrHeld = 0;
            }
        }

        // --- PLUS: short press -> toggle between MSC and normal mode ---
        // Out of MSC mode: reboot into USB MSC.
        // Inside MSC mode : reboot into the regular RCM / payload flow.
        if (xTaskGetTickCount() >= plusArmAt) {
            if (digitalRead(PLUS_BUTTON_PIN) == LOW) {
                plusHeld++;
                if (plusHeld == plusTicks) {
                    if (in_msc_mode) {
                        Serial0.println("PLUS -> leave USB MSC, back to normal");
                        next_mode = 0;
                    } else {
                        Serial0.println("PLUS -> restart into USB MSC mode");
                        next_mode = NEXT_MODE_DISK;
                    }
                    vTaskDelay(pdMS_TO_TICKS(50));
                    esp_restart();
                }
            } else {
                plusHeld = 0;
            }
        }
    }
}

// ---------------------------------------------------------------------------
// RCM injection
// ---------------------------------------------------------------------------

static void rcm() {
    setState("ESPERANDO", RGB_WHITE, "CONECTA SWITCH");

    Serial0.println("Detecting Device...");
    RCM.detect_device();

    setState("APX RCM", RGB_YELLOW, "INYECTANDO");
    Serial0.println("Patching Payload");
    std::vector<uint8_t> patched_payload = RCM.create_rcm_message(payload);
    if (patched_payload.size() == 0) {
        Serial0.println("Failed to create RCM message");
        setState("FALLO RCM", RGB_RED, "PATCH");
        return;
    }

    Serial0.println("Uploading RCM message...");
    if (!RCM.write(patched_payload)) {
        Serial0.println("Failed to upload RCM message");
        setState("FALLO RCM", RGB_RED, "WRITE");
        return;
    }

    Serial0.println("Switching to high buffer...");
    if (!RCM.switch_to_highbuf()) {
        Serial0.println("Failed to switch to high buffer");
        setState("FALLO RCM", RGB_RED, "HIGHBUF");
        return;
    }

    // The controlled memcpy is the final trigger. On SUCCESS the Switch
    // disconnects as it jumps to the payload, so the USB control transfer
    // never returns normally. The exploit is launched either way, so from
    // here on we treat completion as success and show the green state.
    Serial0.println("Triggering controlled memcpy...");
    RCM.trigger_controlled_memcpy();

    Serial0.println("Payload launched on Switch");
    setState("EXITO", RGB_GREEN, "PAYLOAD OK");
    delay(3000);
    Serial0.println("Restarting device...");
    ESP.restart();
}

// ---------------------------------------------------------------------------
// USB MSC disk
// ---------------------------------------------------------------------------

static void initUsbMscDisk() {
    USBMscDisk.clearEjectRequest();
    if (USBMscDisk.begin()) {
        in_msc_mode = true;
        setState("DISCO USB", RGB_BLUE, "COPIA PAYLOAD");
    } else {
        Serial0.println("USB MSC initialization failed");
        setState("ERROR USB", RGB_RED, "MSC INIT");
    }
}

// ---------------------------------------------------------------------------
// Startup PLUS detection (only at boot, debounced)
// ---------------------------------------------------------------------------

static bool plusPressedAtStartup() {
    pinMode(PLUS_BUTTON_PIN, INPUT_PULLUP);
    const uint32_t start = millis();
    uint32_t lowSince = 0;

    while (millis() - start < PLUS_BOOT_WINDOW_MS) {
        if (digitalRead(PLUS_BUTTON_PIN) == LOW) {
            if (lowSince == 0) lowSince = millis();
            else if (millis() - lowSince >= PLUS_DEBOUNCE_MS) return true;
        } else {
            lowSince = 0;
        }
        delay(10);
    }
    return false;
}

// ---------------------------------------------------------------------------
// Setup / loop
// ---------------------------------------------------------------------------

void setup() {
    // Keep the battery latch on BEFORE anything else, so a user tap on PWR
    // to turn the board on does not drop power when they let go.
    powerLatchOn();

    Serial.setTxBufferSize(4096);
    Serial0.begin(115200);

    // Bring up UI first so every status change is visible on both outputs.
    panel.rgb_ok  = rgbInit();
    panel.lcd_ok  = lcdInit();
    panel.leds_on = true;

    uint32_t flash_size = 0;
    esp_flash_get_physical_size(nullptr, &flash_size);
    panel.flash_ok = (flash_size == 8u * 1024u * 1024u);
    panel.ram_ok   = esp_psram_is_initialized() &&
                     esp_psram_get_size() == 8u * 1024u * 1024u;

    setState("INICIANDO", RGB_GREEN, "ARRANCANDO");

    // From here on, PWR and PLUS are handled by their own task; they work
    // even while USB Host or MSC are blocking the main thread.
    xTaskCreate(buttonTask, "buttons", 2048, nullptr, 10, nullptr);

    // Priority 1: a previous run asked us to come up in USB MSC mode.
    const bool software_reset = (esp_reset_reason() == ESP_RST_SW);
    const bool force_disk = software_reset && next_mode == NEXT_MODE_DISK;
    next_mode = 0;    // consume the token

    if (force_disk) {
        Serial0.println("Boot token: USB MSC mode");
        initUsbMscDisk();
        return;
    }

    // Priority 2: PLUS held at startup -> USB MSC mode (exclusive).
    if (plusPressedAtStartup()) {
        Serial0.println("PLUS held at boot -> USB MSC mode");
        initUsbMscDisk();
        return;
    }

    // Normal flow: try to inject PAYLOAD.BIN from the FAT partition.
    setState("CARGANDO", RGB_WHITE, "LEYENDO PAYLOAD");
    if (USBMscDisk.readRootFile("PAYLOAD.BIN", payload)) {
        Serial0.printf("Loaded PAYLOAD.BIN: %u bytes\n", (unsigned)payload.size());
        if (RCM.begin()) {
            Serial0.println("USB Host mode started");
            rcm();
        } else {
            Serial0.println("USB Host mode failed to start");
            setState("ERROR USB", RGB_RED, "HOST INIT");
        }
    } else {
        Serial0.println("PAYLOAD.BIN not found; falling back to USB MSC");
        initUsbMscDisk();
    }
}

void loop() {
    // PWR + PLUS live in buttonTask; the main loop watches for a host-side
    // eject so "Safely Remove" on Windows brings us back to the normal flow.
    if (in_msc_mode && USBMscDisk.ejectRequested()) {
        Serial0.println("Host ejected the disk -> back to normal mode");
        setState("CARGANDO", RGB_WHITE, "EJECTADO OK");
        next_mode = 0;
        delay(300);
        esp_restart();
    }
    delay(100);
}
