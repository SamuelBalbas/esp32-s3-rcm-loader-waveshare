#include <Arduino.h>
#include "app.h"

constexpr int batteryAdc = 1;

int readCharge(int &mv) {
    // R27 (200k) and R32 (100k) divide VBAT by three.
    uint32_t sum = 0;
    for (int i = 0; i < 16; ++i) {
        int sample = analogReadMilliVolts(batteryAdc);
        if (sample < 0 || sample > 3300) {
            mv = 0;
            return -1;
        }
        sum += sample;
    }
    mv = (sum * 3 + 8) / 16;
    static int filtered = 0;
    if (mv < 2500 || mv > 4350) {
        filtered = 0;
        return -1;
    }
    filtered = filtered ? (3 * filtered + mv + 2) / 4 : mv;
    // Approximate resting voltage of a single Li-ion cell in 10% steps.
    constexpr int levels[] = {3300, 3600, 3690, 3740, 3770, 3810,
                              3850, 3910, 3980, 4080, 4200};
    if (filtered <= levels[0]) return 0;
    for (int i = 1; i <= 10; ++i) {
        if (filtered <= levels[i]) {
            int span = levels[i] - levels[i - 1];
            return (i - 1) * 10 + ((filtered - levels[i - 1]) * 10 + span / 2) / span;
        }
    }
    return 100;
}
