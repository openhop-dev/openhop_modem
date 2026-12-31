#pragma once
#include <stdint.h>

struct T9Pages {
    enum Page { Splash, Status, Radio, Confirm, Off } page = Splash;
    bool raw = false, down = false, consumed = false;
    uint32_t edge = 0, pressed = 0, entered = 0;

    void tick(uint32_t now, bool button) {
        if (page == Splash && now - entered >= 1500) page = Status;
        if (raw != button) { raw = button; edge = now; }
        if (raw != down && now - edge >= 30) {
            down = raw;
            if (down) {
                pressed = now;
                consumed = page == Off || page == Splash;
                if (page == Off) page = Status;
            } else if (!consumed) {
                page = page == Status ? Radio : page == Radio ? Confirm : Status;
                entered = now;
            }
        }
        if (page == Confirm && down && raw && !consumed && now - pressed >= 1000) {
            page = Off;
            consumed = true;
        }
        if (page == Confirm && !down && !raw && now - entered >= 10000) page = Status;
    }
};
