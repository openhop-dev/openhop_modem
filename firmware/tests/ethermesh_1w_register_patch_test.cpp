#include "radio_layout.h"
#include <cstdio>

#ifndef EXPECTED_REGISTER_PATCH
#error "The test must specify the existing board's expected patch policy"
#endif

static_assert(!BoardConfig{}.sx126x_register_patch,
              "The global register-patch default must remain disabled");

int main() {
    const bool expected = EXPECTED_REGISTER_PATCH;
    if (BOARD.sx126x_register_patch != expected) {
        std::fprintf(stderr, "%s: register patch expected %d, got %d\n",
                     BOARD.name, expected, BOARD.sx126x_register_patch);
        return 1;
    }
    if (!RadioLayout::valid()) return 2;
    for (size_t i = 0; i < RadioLayout::count(); ++i) {
        const auto* hardware = RadioLayout::at(i).hardware;
        if (!hardware || hardware->sx126x_register_patch != expected) {
            std::fprintf(stderr, "%s: radio %zu register-patch policy differs\n",
                         BOARD.name, i);
            return 3;
        }
    }
#if defined(BOARD_ETHERMESH_1W)
    // The normal single-radio adapter must pass the opted-in board to begin().
    if (RadioLayout::count() != 1 || RadioLayout::at(0).hardware != &BOARD)
        return 4;
#endif
    std::printf("PASS %s: board and all radio descriptors patch=%d\n",
                BOARD.name, expected);
}
