#ifndef BLACK_FRAME_AC97_H
#define BLACK_FRAME_AC97_H

#include <stddef.h>
#include <stdint.h>

#define BLACK_AC97_MMIO_BASE UINT32_C(0xFEC00000)
#define BLACK_AC97_PAGE_SIZE 0x1000u

typedef struct BlackAc97Model {
    volatile uint8_t *backing;
    size_t backing_size;
} BlackAc97Model;

/* Initialize a plain-memory-backed AC97 page without changing its contents. */
int black_ac97_init(BlackAc97Model *model, uint8_t *backing, size_t size);

/* Signatures match xbox_MmioRegister's routed read/write callbacks. */
uint32_t black_ac97_mmio_read(void *opaque, uint32_t offset, unsigned size);
void black_ac97_mmio_write(void *opaque, uint32_t offset, uint32_t value,
                           unsigned size);

#endif
