#include <Arduino.h>
#include <vector>
#include <esp_attr.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "app.h"
#include "../display.h"
#include "../leds.h"

#include <RCM.h>
#include <usb_msc_disk.h>

namespace {

// RTC retained token used to coordinate soft-resets between MSC and normal
// RCM modes. Undefined on cold boot; we only trust it after ESP_RST_SW.
RTC_NOINIT_ATTR uint32_t rcm_boot_token;
constexpr uint32_t BOOT_RCM_DISK = 0x44534B31u;  // 'DSK1'  -> start in USB MSC
constexpr uint32_t BOOT_RCM_APP  = 0x52434D31u;  // 'RCM1'  -> re-enter RCM app

enum class Phase : uint8_t {
    IDLE, NO_PAYLOAD, WAIT, INJECTING, SUCCESS, FAIL, MSC, MSC_ERR
};

class RcmApp : public App {
public:
    RcmApp() : App("RCM JIG") {}

    bool canLeave() const override { return phase != Phase::MSC; }

    void enter(const Device &d) override {
        device = d;
        const bool soft = esp_reset_reason() == ESP_RST_SW;
        const bool force_disk = soft && rcm_boot_token == BOOT_RCM_DISK;
        rcm_boot_token = 0;

        phase = Phase::IDLE;
        last_drawn = Phase::IDLE;
        drawState();

        if (force_disk) {
            USBMscDisk.clearEjectRequest();
            phase = USBMscDisk.begin() ? Phase::MSC : Phase::MSC_ERR;
            return;
        }

        if (worker == nullptr) {
            xTaskCreate(workerTrampoline, "rcm_app", 6144, this, 5, &worker);
        }
    }

    void press() override {
        switch (phase) {
        case Phase::WAIT:
        case Phase::NO_PAYLOAD:
        case Phase::FAIL:
            rebootWith(BOOT_RCM_DISK);
            break;
        case Phase::MSC:
        case Phase::MSC_ERR:
            // Escape hatch: `+` while in MSC also returns to normal mode.
            rebootWith(BOOT_RCM_APP);
            break;
        default:
            break;
        }
    }

    void tick() override {
        if (phase == Phase::MSC && USBMscDisk.ejectRequested()) {
            rebootWith(BOOT_RCM_APP);
        }
        if (phase != last_drawn) {
            drawState();
            last_drawn = phase;
        }
    }

    void leave() override {
        rebootWith(0);
    }

private:
    volatile Phase phase = Phase::IDLE;
    Phase last_drawn = Phase::IDLE;
    std::vector<uint8_t> payload;
    Device device{};
    TaskHandle_t worker = nullptr;

    static void workerTrampoline(void *arg) {
        static_cast<RcmApp *>(arg)->workerMain();
    }

    void workerMain() {
        if (!USBMscDisk.readRootFile("PAYLOAD.BIN", payload)) {
            phase = Phase::NO_PAYLOAD;
            worker = nullptr;
            vTaskDelete(nullptr);
            return;
        }
        if (!RCM.begin()) {
            phase = Phase::FAIL;
            worker = nullptr;
            vTaskDelete(nullptr);
            return;
        }

        phase = Phase::WAIT;
        RCM.detect_device();   // blocks until EspUsbHost signals device_found

        phase = Phase::INJECTING;
        auto msg = RCM.create_rcm_message(payload);
        if (msg.empty() || !RCM.write(msg) || !RCM.switch_to_highbuf()) {
            phase = Phase::FAIL;
            worker = nullptr;
            vTaskDelete(nullptr);
            return;
        }
        // On success the Switch disconnects mid-transfer as hekate boots;
        // the return value of the trigger is unreliable, so we always treat
        // completion as success.
        RCM.trigger_controlled_memcpy();
        phase = Phase::SUCCESS;

        // Clean USB Host teardown is not supported by EspUsbHost; reboot to
        // re-init for the next injection.
        vTaskDelay(pdMS_TO_TICKS(3000));
        rcm_boot_token = BOOT_RCM_APP;
        esp_restart();
    }

    void rebootWith(uint32_t token) {
        rcm_boot_token = token;
        delay(50);
        esp_restart();
    }

    void drawState() {
        if (!device.lcd) return;
        RgbState color = RGB_OFF;
        const char *top = "";
        const char *middle = "";
        const char *bottom = "";
        const char *hint = "+ USB  - MENU";
        switch (phase) {
        case Phase::IDLE:
            middle = "INICIANDO"; hint = "";
            break;
        case Phase::NO_PAYLOAD:
            top = "SIN PAYLOAD"; middle = "COPIA UNO"; color = RGB_YELLOW;
            break;
        case Phase::WAIT:
            middle = "ESPERANDO"; bottom = "CONECTA SWITCH"; color = RGB_WHITE;
            break;
        case Phase::INJECTING:
            middle = "APX RCM"; bottom = "INYECTANDO"; color = RGB_YELLOW;
            hint = "";
            break;
        case Phase::SUCCESS:
            middle = "EXITO"; bottom = "HEKATE OK"; color = RGB_GREEN;
            hint = "";
            break;
        case Phase::FAIL:
            middle = "FALLO RCM"; color = RGB_RED;
            break;
        case Phase::MSC:
            top = "DISCO USB"; middle = "COPIA PAYLOAD";
            bottom = "EXPULSA SEGURO"; color = RGB_BLUE; hint = "+ SALIR";
            break;
        case Phase::MSC_ERR:
            middle = "ERROR MSC"; color = RGB_RED; hint = "+ REINTENTAR";
            break;
        }
        drawPage(name, top, middle, bottom, hint);
        if (device.rgb) rgbSet(color);
    }
} rcmJigInstance;

}  // namespace

App &rcmJig = rcmJigInstance;

bool rcmShouldAutoStart() {
    const bool soft = esp_reset_reason() == ESP_RST_SW;
    return soft && (rcm_boot_token == BOOT_RCM_DISK ||
                    rcm_boot_token == BOOT_RCM_APP);
}
