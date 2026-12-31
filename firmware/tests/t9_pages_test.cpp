#include "t9_pages.h"
#include <cassert>
#include <initializer_list>
int main() {
    for (uint32_t start : {0u, 0xfffff800u}) {
        T9Pages u;
        u.entered = start;
        auto t = start + 1500;
        auto press = [&] { u.tick(t, true); t += 31; u.tick(t, true); };
        auto release = [&] { t += 50; u.tick(t, false); t += 31; u.tick(t, false); };
        auto tap = [&] { press(); release(); };
        u.tick(t-1, false); assert(u.page == u.Splash);
        u.tick(t, false); assert(u.page == u.Status);
        u.tick(t, true); u.tick(t+8, false); t+=50; u.tick(t,false);
        assert(u.page == u.Status);
        tap(); assert(u.page == u.Radio);
        tap(); assert(u.page == u.Confirm);
        tap(); assert(u.page == u.Status);
        tap(); tap(); t+=10000; u.tick(t,false); assert(u.page == u.Status);
        tap(); tap(); press(); t+=999; u.tick(t,true); assert(u.page == u.Confirm);
        u.tick(++t,true); assert(u.page == u.Off);
        release(); t+=60000; u.tick(t,false); assert(u.page == u.Off);
        press(); assert(u.page == u.Status);
        t+=2000; u.tick(t,true); release(); assert(u.page == u.Status);
    }
}
