#undef NDEBUG
#include <assert.h>
#include "nv2a_vk_epoch.h"

int main(void)
{
    NvkEpochQueue q = {0};
    int first = nvk_epoch_begin(&q, -1);
    assert(first == 0);
    assert(nvk_epoch_tag(&q, first, 0x80000100));
    assert(nvk_epoch_tag(&q, first, 0x80000100));
    assert(q.refs[first] == 2);
    /* CPU may start many frames before the renderer consumes the first. */
    int current = first;
    for (unsigned i = 1; i < NVK_EPOCH_SLOTS; ++i) {
        current = nvk_epoch_begin(&q, current);
        assert(current == (int)i);
        assert(nvk_epoch_tag(&q, current, 0x80000100 + 4*i));
    }
    assert(nvk_epoch_begin(&q, current) == -1); /* fail before any title write */
    assert(nvk_epoch_take(&q, 0x100) == first);
    assert(nvk_epoch_take(&q, 0x100) == -1);
    current = nvk_epoch_begin(&q, -1);
    assert(current == first);
    /* No arbitrary per-frame tag count: multiple flips share one snapshot. */
    for (unsigned i=0;i<1024;++i) assert(nvk_epoch_tag(&q,current,0x2000+4*i));
    for (unsigned i=0;i<1024;++i) assert(nvk_epoch_take(&q,0x2000+4*i)==current);
    assert(q.refs[current] == 1);
    assert(!nvk_epoch_tag(&q,current,0x4000000));
    assert(!nvk_epoch_tag(&q,current,3));
    assert(nvk_epoch_take(&q,0x4000000)==-1);
    for (unsigned i=1;i<NVK_EPOCH_SLOTS;++i) assert(nvk_epoch_take(&q,0x100+4*i)==(int)i);
    free(q.tags);
    return 0;
}
