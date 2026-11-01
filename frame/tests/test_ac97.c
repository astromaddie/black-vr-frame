#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../ac97.h"

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        return EXIT_FAILURE; \
    } \
} while (0)

int main(void)
{
    uint8_t page[BLACK_AC97_PAGE_SIZE];
    uint8_t before_init[BLACK_AC97_PAGE_SIZE];
    BlackAc97Model model = {0};
    uint32_t value;
    unsigned channel;

    memset(page, 0xA5, sizeof(page));
    page[0x130] = 0x55;
    page[0x131] = 0x01; /* Codec-ready is bit 8 of the status dword. */
    page[0x132] = 0x66;
    page[0x133] = 0x77;
    memcpy(before_init, page, sizeof(page));
    CHECK(black_ac97_init(&model, page, sizeof(page)));
    CHECK(memcmp(page, before_init, sizeof(page)) == 0);
    CHECK(black_ac97_mmio_read(&model, 0x130, 4) == 0x77660155u);

    /* This is the title's cached-load pattern: the write has to clear RR
     * before the one later load, not after the guest has started spinning. */
    black_ac97_mmio_write(&model, 0x10B, 0x02, 1);
    value = black_ac97_mmio_read(&model, 0x10B, 1);
    CHECK((value & 0x02u) == 0);

    /* Every modeled channel is covered, including reset writes that span
     * the control byte in a 16-bit or 32-bit little-endian access. */
    for (channel = 0; channel < 8; channel++) {
        uint32_t control = 0x10Bu + channel * 0x10u;
        uint32_t neighbor = control - 1u;

        page[neighbor] = 0xA0u + channel;
        page[control] = 0x5Au;
        page[control + 1u] = 0xB0u + channel;
        page[control + 2u] = 0xC0u + channel;

        switch (channel % 3u) {
        case 0:
            black_ac97_mmio_write(&model, control, 0xFF, 1);
            CHECK(page[control] == 0xFD);
            CHECK(page[neighbor] == (uint8_t)(0xA0u + channel));
            black_ac97_mmio_write(&model, control, 0xA1, 1);
            CHECK(page[control] == 0xA1); /* Other control bits are software-owned. */
            break;
        case 1:
            black_ac97_mmio_write(&model, neighbor, 0xFF31u, 2);
            CHECK(page[neighbor] == 0x31);
            CHECK(page[control] == 0xFD);
            CHECK(black_ac97_mmio_read(&model, neighbor, 2) == 0xFD31u);
            break;
        default:
            black_ac97_mmio_write(&model, neighbor, 0x44330211u, 4);
            CHECK(page[neighbor] == 0x11);
            CHECK(page[control] == 0x00);
            CHECK(page[control + 1u] == 0x33);
            CHECK(page[control + 2u] == 0x44);
            CHECK(black_ac97_mmio_read(&model, neighbor, 4) == 0x44330011u);
            break;
        }
    }

    /* Ordinary bytes and codec status keep normal little-endian RAM behavior. */
    page[0x200] = 0x12;
    page[0x201] = 0x34;
    page[0x202] = 0x56;
    page[0x203] = 0x78;
    CHECK(black_ac97_mmio_read(&model, 0x200, 1) == 0x12u);
    CHECK(black_ac97_mmio_read(&model, 0x200, 2) == 0x3412u);
    CHECK(black_ac97_mmio_read(&model, 0x200, 4) == 0x78563412u);
    black_ac97_mmio_write(&model, 0x201, 0xABCDu, 2);
    CHECK(page[0x201] == 0xCD && page[0x202] == 0xAB);
    black_ac97_mmio_write(&model, 0x204, 0x12345678u, 4);
    CHECK(page[0x204] == 0x78 && page[0x205] == 0x56
          && page[0x206] == 0x34 && page[0x207] == 0x12);
    CHECK(black_ac97_mmio_read(&model, 0x130, 4) == 0x77660155u);

    /* Valid final-byte accesses work; invalid widths and page crossings are
     * rejected without touching the backing page. */
    page[0xFFC] = 0x11;
    page[0xFFD] = 0x22;
    page[0xFFE] = 0x33;
    page[0xFFF] = 0x44;
    CHECK(black_ac97_mmio_read(&model, 0xFFC, 4) == 0x44332211u);
    CHECK(black_ac97_mmio_read(&model, 0xFFF, 2) == 0);
    CHECK(black_ac97_mmio_read(&model, UINT32_MAX, 4) == 0);
    CHECK(black_ac97_mmio_read(&model, 0x200, 0) == 0);
    CHECK(black_ac97_mmio_read(&model, 0x200, 3) == 0);
    CHECK(black_ac97_mmio_read(&model, 0x200, 8) == 0);
    black_ac97_mmio_write(&model, 0xFFF, 0xFFFF, 2);
    black_ac97_mmio_write(&model, UINT32_MAX, 0xFFFFFFFFu, 4);
    black_ac97_mmio_write(&model, 0x200, 0xFFFFFFFFu, 3);
    CHECK(page[0xFFF] == 0x44);
    CHECK(page[0x200] == 0x12);

    /* Invalid construction clears the model handle and never writes memory. */
    CHECK(!black_ac97_init(&model, page, sizeof(page) - 1));
    CHECK(model.backing == NULL && model.backing_size == 0);
    CHECK(black_ac97_mmio_read(&model, 0x130, 4) == 0);
    black_ac97_mmio_write(&model, 0x130, 0xFFFFFFFFu, 4);
    CHECK(page[0x130] == 0x55 && page[0x131] == 0x01);
    CHECK(black_ac97_init(&model, page, sizeof(page)));
    CHECK(black_ac97_mmio_read(NULL, 0, 4) == 0);
    black_ac97_mmio_write(NULL, 0, 0xFFFFFFFFu, 4);

    puts("AC97 MMIO model checks passed");
    return EXIT_SUCCESS;
}
