#include "ac97.h"

enum {
    AC97_RESET_CONTROL_FIRST = 0x10B,
    AC97_RESET_CONTROL_END = 0x180,
    AC97_CHANNEL_STRIDE = 0x10,
    AC97_RESET_REGISTERS = 0x02,
};

static int valid_access(const BlackAc97Model *model, uint32_t offset,
                        unsigned size)
{
    if (!model || !model->backing || model->backing_size < BLACK_AC97_PAGE_SIZE)
        return 0;
    if (size != 1 && size != 2 && size != 4)
        return 0;
    return offset <= BLACK_AC97_PAGE_SIZE - size;
}

static int is_channel_control(uint32_t offset)
{
    return offset >= AC97_RESET_CONTROL_FIRST
        && offset < AC97_RESET_CONTROL_END
        && (offset - AC97_RESET_CONTROL_FIRST) % AC97_CHANNEL_STRIDE == 0;
}

int black_ac97_init(BlackAc97Model *model, uint8_t *backing, size_t size)
{
    if (!model)
        return 0;
    model->backing = NULL;
    model->backing_size = 0;
    if (!backing || size < BLACK_AC97_PAGE_SIZE)
        return 0;

    model->backing = backing;
    model->backing_size = BLACK_AC97_PAGE_SIZE;
    return 1;
}

uint32_t black_ac97_mmio_read(void *opaque, uint32_t offset, unsigned size)
{
    const BlackAc97Model *model = (const BlackAc97Model *)opaque;
    uint32_t value = 0;
    unsigned i;

    if (!valid_access(model, offset, size))
        return 0;
    for (i = 0; i < size; i++)
        value |= (uint32_t)model->backing[offset + i] << (i * 8);
    return value;
}

void black_ac97_mmio_write(void *opaque, uint32_t offset, uint32_t value,
                           unsigned size)
{
    BlackAc97Model *model = (BlackAc97Model *)opaque;
    unsigned i;

    if (!valid_access(model, offset, size))
        return;
    for (i = 0; i < size; i++) {
        uint32_t byte_offset = offset + i;
        uint8_t byte_value = (uint8_t)(value >> (i * 8));
        if (is_channel_control(byte_offset))
            byte_value &= (uint8_t)~AC97_RESET_REGISTERS;
        model->backing[byte_offset] = byte_value;
    }
}
