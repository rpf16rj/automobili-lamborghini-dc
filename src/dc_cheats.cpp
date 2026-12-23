/* Automobili Lamborghini: start menu options. Everything is applied where the game reads its data
 * (addresses from the PC port's docs/cheats.md), so the saved progress stays as it was. */
#include "recomp.h"
#include "dc_menu.h"
#include <stdio.h>

enum { CH_TIME = 1, CH_FUEL = 2, CH_TURBO = 4, CH_SLOW = 8 };

static uint32_t s_cheats = 0;
static int      s_unlocked = 0;

extern "C" void dc_cheats_menu(void) {
    static const dc_menu_item items[] = {
        { "Tempo infinito",       CH_TIME },
        { "Combust\xEDvel infinito", CH_FUEL },
        { "Turbo",                CH_TURBO },
        { "Rivais lentos",        CH_SLOW },
    };
    s_unlocked = dc_menu_run("AUTOMOBILI LAMBORGHINI", items, 4, &s_cheats);
}

extern "C" {

int dc_cheat_unlocked(void) { return s_unlocked; }
int dc_cheat_time(void)     { return (s_cheats & CH_TIME) != 0; }
int dc_cheat_fuel(void)     { return (s_cheats & CH_FUEL) != 0; }

/* End of the setup initializer: the availability of the 8 car categories, rebuilt each time from
 * the progress. */
void dc_cheat_cars(uint8_t* rdram) {
    if (!s_unlocked) return;
    for (int i = 0; i < 8; i++) MEM_H(2 * i, (gpr)(int32_t)0x800985C0) = 1;
}

/* The position of a car moves by its speed once per update; this scales that step. The halfword at
 * +0x0E of the car is the controller that drives it (1 to 4), or another value for a rival. */
float dc_cheat_step(uint8_t* rdram, gpr car, float step) {
    if (!(s_cheats & (CH_TURBO | CH_SLOW))) return step;
    int pad = MEM_H(0x0E, car);
    if (pad >= 1 && pad <= 4) return (s_cheats & CH_TURBO) ? step * 1.25f : step;
    return (s_cheats & CH_SLOW) ? step * 0.75f : step;
}

} // extern "C"
