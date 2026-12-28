#include <Arduino.h>
#include <SD_MMC.h>
#include <esp_vfs_fat.h>
#include "app.h"

namespace {
class Lights : public App {
    unsigned index = 0;
    bool ready = false;
public:
    Lights() : App("LUCES RGB") {}
    void enter(const Device &device) override {
        ready = device.rgb;
        index = 0;
        show();
    }
    void press() override {
        index = (index + 1) % (RGB_MAGENTA + 1);
        show();
    }
    void show() {
        static const char *names[] = {"APAGADO", "BLANCO", "AMARILLO",
                                      "VERDE", "AZUL", "ROJO", "MAGENTA"};
        bool ok = ready && rgbSet(static_cast<RgbState>(index));
        drawPage(name, "", ok ? names[index] : "ERROR LED", "+ COLOR", "- VOLVER");
    }
    void leave() override {
        if (ready) rgbSet(RGB_OFF);
    }
} lightApp;

class Info : public App {
    const Device *board = nullptr;
    unsigned page = 0;
    int displayedMv = -1;
    static constexpr const char *hint = "+ MAS   - VOLVER";

    void storage() {
        drawPage("MICROSD 2-3", "", "LEYENDO", "", hint);
        constexpr const char *path = "/sdcard";
        // Waveshare SDMMC CLK, CMD, D0-D3. Never format on mount failure.
        if (!SD_MMC.setPins(16, 15, 17, 18, 13, 14) ||
            !SD_MMC.begin(path, false, false)) {
            drawPage("MICROSD 2-3", "SIN TARJETA", "O NO LEGIBLE", "", hint);
            return;
        }
        uint64_t total = 0, available = 0;
        esp_err_t result = esp_vfs_fat_info(path, &total, &available);
        SD_MMC.end();
        if (result != ESP_OK || total == 0 || available > total) {
            drawPage("MICROSD 2-3", "", "ERROR LECTURA", "", hint);
            return;
        }
        char used[24], capacity[24];
        snprintf(used, sizeof used, "USO %.2f GB", (total - available) / 1e9);
        snprintf(capacity, sizeof capacity, "TOTAL %.2f GB", total / 1e9);
        drawPage("MICROSD 2-3", used, capacity, "VOLUMEN FAT", hint);
    }

    void show() {
        if (page == 1) return storage();
        if (page == 2) {
            displayedMv = board->batteryMv;
            char voltage[20];
            snprintf(voltage, sizeof voltage, "%d MV", displayedMv);
            bool valid = displayedMv >= 2500 && displayedMv <= 4350;
            drawPage("BATERIA 3-3", "VOLTAJE", voltage, valid ? "" : "FUERA DE RANGO", hint);
            return;
        }
        char flash[17], ram[17];
        snprintf(flash, sizeof flash, "FLASH %u MB", unsigned(ESP.getFlashChipSize() >> 20));
        snprintf(ram, sizeof ram, "PSRAM %u MB", unsigned(ESP.getPsramSize() >> 20));
        drawPage("SISTEMA 1-3", flash, ram, board->rgb ? "RGB INICIADO" : "ERROR RGB", hint);
    }
public:
    Info() : App("SISTEMA") {}
    void enter(const Device &device) override {
        board = &device;
        page = 0;
        show();
    }
    void press() override {
        page = (page + 1) % 3;
        show();
    }
    void tick() override {
        if (page == 2 && displayedMv != board->batteryMv) show();
    }
} infoApp;

}

App &lights = lightApp;
App &systemInfo = infoApp;
