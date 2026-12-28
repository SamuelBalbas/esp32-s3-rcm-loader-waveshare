#pragma once
#include <stdint.h>
#include "../display.h"

struct Device {
    bool lcd;
    bool rgb;
    int batteryMv;
};

int readCharge(int &mv);

struct App {
    const char *name;
    virtual void enter(const Device &device) = 0;
    virtual void press() {}
    virtual void tick() {}
    virtual void leave() {}
    // Return false to tell the launcher to ignore a `-` press and stay in
    // the app. Used by the RCM jig while USB MSC is active, because that
    // mode owns the USB OTG controller and cannot be torn down in-place.
    virtual bool canLeave() const { return true; }

protected:
    explicit App(const char *title) : name(title) {}
};

extern App &lights;
extern App &systemInfo;
extern App &rcmJig;

// True on soft-reset when the RCM jig left a token asking to be re-entered,
// either in USB MSC mode (after `+` in the waiting screen) or back in normal
// mode (after Windows ejected the disk).
bool rcmShouldAutoStart();
