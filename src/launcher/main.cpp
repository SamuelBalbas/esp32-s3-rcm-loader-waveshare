#include <Arduino.h>
#include "app.h"

namespace {
constexpr int minusPin = 0, battery = 2, plus = 4, power = 5;
Device device{};
App *apps[] = {&rcmJig, &lights, &systemInfo};
constexpr size_t count = sizeof apps / sizeof apps[0];
size_t selected = 0;
App *active = nullptr;

enum class Event { None, Press, Short, Long };

class Button {
    bool raw = true, down = true, handled = true; // Ignore boot presses until release.
    uint32_t changed = 0, started = 0;
public:
    Event poll(int pin) {
        uint32_t now = millis();
        bool pressed = digitalRead(pin) == LOW;
        if (raw != pressed) {
            raw = pressed;
            changed = now;
        }
        if (raw != down && now - changed >= 30) {
            down = raw;
            if (!down) return handled ? Event::None : Event::Short;
            started = now;
            // Only PWR needs to distinguish a tap from a hold.
            handled = pin != power;
            if (handled) return Event::Press;
        }
        if (raw && down && !handled && now - started >= 1500) {
            handled = true;
            return Event::Long;
        }
        return Event::None;
    }
} actionKey, backKey, powerKey;

int charge = -1;
uint32_t lastSample = 0;

void menu() {
    size_t first = selected > 1 ? selected - 1 : 0;
    if (count >= 3 && first + 3 > count) first = count - 3;
    auto row = [first](size_t i) { return first + i < count ? apps[first + i]->name : ""; };
    char title[17] = "MENU    BAT N.D.";
    if (charge >= 0 && charge <= 100) snprintf(title, sizeof title, "MENU    BAT %3d%%", charge);
    drawPage(title, row(0), row(1), row(2), "- +   PWR ABRIR", selected - first);
}
}

void setup() {
    pinMode(battery, OUTPUT);
    digitalWrite(battery, HIGH);
    pinMode(power, INPUT_PULLUP);
    pinMode(plus, INPUT_PULLUP);
    pinMode(minusPin, INPUT_PULLUP);
    device.rgb = rgbInit();
    if (device.rgb) rgbSet(RGB_OFF);
    device.lcd = lcdInit();
    // Use the same attenuation for channel setup and millivolt calibration.
    analogSetAttenuation(ADC_11db);
    charge = readCharge(device.batteryMv);
    lastSample = millis();

    // Soft-reset with a token set by the RCM app (entering MSC or returning
    // from it) skips the menu and re-enters the app directly.
    if (rcmShouldAutoStart()) {
        for (size_t i = 0; i < count; ++i) {
            if (apps[i] == &rcmJig) {
                selected = i;
                break;
            }
        }
        active = &rcmJig;
        active->enter(device);
        return;
    }

    if (device.lcd) menu();
}

void loop() {
    const Event pwr = powerKey.poll(power);
    if (pwr == Event::Long) {
        if (active) active->leave();
        if (device.rgb) rgbSet(RGB_OFF);
        if (device.lcd) drawPage("", "", "APAGANDO", "", "");
        digitalWrite(battery, LOW);
        while (true) delay(1000);
    }
    const bool next = actionKey.poll(plus) == Event::Press;
    const bool back = backKey.poll(minusPin) == Event::Press;
    if (device.lcd) {
        if (millis() - lastSample >= 5000) {
            lastSample = millis();
            int previous = charge;
            charge = readCharge(device.batteryMv);
            if (!active && charge != previous) menu();
        }
        if (active && back && active->canLeave()) {
            active->leave();
            active = nullptr;
            menu();
        } else if (active) {
            if (next) active->press();
        } else if (back || next) {
            selected = back ? (selected + count - 1) % count : (selected + 1) % count;
            menu();
        } else if (pwr == Event::Short) {
            active = apps[selected];
            active->enter(device);
        }
        if (active) active->tick();
    }
    delay(5);
}
