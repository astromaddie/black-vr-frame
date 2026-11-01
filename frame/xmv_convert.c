/* Localized ARM64 replacement for BLACK's XMV conversion routine 0x002401D2.
 * Verify against the generated reference before using the fast path by default.
 */
#include "xmv_convert.h"

#include <fenv.h>
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <arm_neon.h>

#include "recomp_types.h"

extern void sub_002401D2_gen(void);

enum {
    XMV_LOOP_COUNT = 16,
    XMV_STORES_PER_LOOP = 8,
    XMV_WRITE_COUNT = 4 + XMV_LOOP_COUNT * XMV_STORES_PER_LOOP,
    XMV_WRITE_BYTES = 16 + XMV_LOOP_COUNT * XMV_STORES_PER_LOOP * 8,
    XMV_VERIFY_LIMIT = 3000,
};

typedef struct XmvStore {
    uint32_t address;
    uint8_t size;
} XmvStore;

typedef struct XmvCall {
    uint32_t sp;
    uint32_t args[7];
    XmvStore stores[XMV_WRITE_COUNT];
    size_t store_count;
} XmvCall;

typedef struct XmvSnapshot {
    RecompRegs regs;
    uint8_t bytes[XMV_WRITE_BYTES];
} XmvSnapshot;

static atomic_int s_mode = ATOMIC_VAR_INIT(-1);
static atomic_uint s_verified = ATOMIC_VAR_INIT(0);
static atomic_uint s_mismatches = ATOMIC_VAR_INIT(0);
#ifdef BLACK_XMV_CONVERT_TESTING
static atomic_int s_corrupt_next_candidate = ATOMIC_VAR_INIT(0);
#endif

static uint64x1_t mmx_vector(RecompMmx value)
{
    return vcreate_u64(value.q);
}

static RecompMmx mmx_value(uint64x1_t value)
{
    RecompMmx result;
    result.q = vget_lane_u64(value, 0);
    return result;
}

static RecompMmx mmx_from32(uint32_t value)
{
    return mmx_value(vcreate_u64(value));
}

static RecompMmx mmx_unpack_low_bytes(RecompMmx a, RecompMmx b)
{
    uint8x8_t value = vzip1_u8(vreinterpret_u8_u64(mmx_vector(a)),
                               vreinterpret_u8_u64(mmx_vector(b)));
    return mmx_value(vreinterpret_u64_u8(value));
}

static RecompMmx mmx_unpack_low_words(RecompMmx a, RecompMmx b)
{
    uint16x4_t value = vzip1_u16(vreinterpret_u16_u64(mmx_vector(a)),
                                 vreinterpret_u16_u64(mmx_vector(b)));
    return mmx_value(vreinterpret_u64_u16(value));
}

static RecompMmx mmx_unpack_high_words(RecompMmx a, RecompMmx b)
{
    uint16x4_t value = vzip2_u16(vreinterpret_u16_u64(mmx_vector(a)),
                                 vreinterpret_u16_u64(mmx_vector(b)));
    return mmx_value(vreinterpret_u64_u16(value));
}

static RecompMmx mmx_add_words(RecompMmx a, RecompMmx b)
{
    return mmx_value(vreinterpret_u64_u16(vadd_u16(
        vreinterpret_u16_u64(mmx_vector(a)),
        vreinterpret_u16_u64(mmx_vector(b)))));
}

static RecompMmx mmx_add_dwords(RecompMmx a, RecompMmx b)
{
    return mmx_value(vreinterpret_u64_u32(vadd_u32(
        vreinterpret_u32_u64(mmx_vector(a)),
        vreinterpret_u32_u64(mmx_vector(b)))));
}

static RecompMmx mmx_shuffle_words(RecompMmx a, unsigned immediate)
{
    uint64_t indices = 0;
    uint8x8_t table = vreinterpret_u8_u64(mmx_vector(a));
    uint8x8_t index_vector;
    uint8x8_t shuffled;
    unsigned lane;

    for (lane = 0; lane < 4; lane++) {
        uint8_t source = (uint8_t)((immediate >> (lane * 2)) & 3u);
        indices |= (uint64_t)(source * 2u) << (lane * 16);
        indices |= (uint64_t)(source * 2u + 1u) << (lane * 16 + 8);
    }
    index_vector = vcreate_u8(indices);
    shuffled = vtbl1_u8(table, index_vector);
    return mmx_value(vreinterpret_u64_u8(shuffled));
}

static RecompMmx mmx_madd_words(RecompMmx a, RecompMmx b)
{
    int32x4_t products = vmull_s16(vreinterpret_s16_u64(mmx_vector(a)),
                                   vreinterpret_s16_u64(mmx_vector(b)));
    int32x2_t sums = vpadd_s32(vget_low_s32(products),
                               vget_high_s32(products));
    return mmx_value(vreinterpret_u64_s32(sums));
}

static RecompMmx mmx_shift_left_dwords(RecompMmx a, unsigned amount)
{
    int32x2_t shift = vdup_n_s32((int32_t)amount);
    return mmx_value(vreinterpret_u64_u32(vshl_u32(
        vreinterpret_u32_u64(mmx_vector(a)), shift)));
}

static RecompMmx mmx_shift_right_dwords(RecompMmx a, unsigned amount)
{
    int32x2_t shift = vdup_n_s32(-(int32_t)amount);
    return mmx_value(vreinterpret_u64_u32(vshl_u32(
        vreinterpret_u32_u64(mmx_vector(a)), shift)));
}

static RecompMmx mmx_shift_arithmetic_dwords(RecompMmx a, unsigned amount)
{
    int32x2_t shift = vdup_n_s32(-(int32_t)amount);
    return mmx_value(vreinterpret_u64_s32(vshl_s32(
        vreinterpret_s32_u64(mmx_vector(a)), shift)));
}

static RecompMmx mmx_shift_left_qword(RecompMmx a, unsigned amount)
{
    int64x1_t shift = vdup_n_s64((int64_t)amount);
    return mmx_value(vshl_u64(mmx_vector(a), shift));
}

static RecompMmx mmx_pack_signed_dwords(RecompMmx a, RecompMmx b)
{
    int32x4_t lanes = vcombine_s32(vreinterpret_s32_u64(mmx_vector(a)),
                                   vreinterpret_s32_u64(mmx_vector(b)));
    int16x4_t packed = vqmovn_s32(lanes);
    return mmx_value(vreinterpret_u64_s16(packed));
}

static RecompMmx mmx_pack_unsigned_bytes(RecompMmx a, RecompMmx b)
{
    int16x8_t lanes = vcombine_s16(vreinterpret_s16_u64(mmx_vector(a)),
                                   vreinterpret_s16_u64(mmx_vector(b)));
    uint8x8_t packed = vqmovun_s16(lanes);
    return mmx_value(vreinterpret_u64_u8(packed));
}

static RecompMmx mmx_or(RecompMmx a, RecompMmx b)
{
    return mmx_value(vorr_u64(mmx_vector(a), mmx_vector(b)));
}

static int32x2_t cvtps2pi(float32x2_t values)
{
    int32x2_t converted = vcvtn_s32_f32(values);
    uint32x2_t is_nan = vmvn_u32(vceq_f32(values, values));
    uint32x2_t too_high = vcge_f32(values, vdup_n_f32(2147483648.0f));
    uint32x2_t too_low = vclt_f32(values, vdup_n_f32(-2147483648.0f));
    uint32x2_t invalid = vorr_u32(is_nan, vorr_u32(too_high, too_low));
    return vbsl_s32(invalid, vdup_n_s32(INT32_MIN), converted);
}

static float32x4_t xmm_from_pi(float32x4_t destination, RecompMmx source)
{
    int32x2_t integers = vreinterpret_s32_u64(mmx_vector(source));
    float32x2_t low = vcvt_f32_s32(integers);
    return vcombine_f32(low, vget_high_f32(destination));
}

static RecompMmx mmx_from_ps(float32x4_t source)
{
    return mmx_value(vreinterpret_u64_s32(cvtps2pi(vget_low_f32(source))));
}

static float32x4_t xmm_shuffle_50(float32x4_t source)
{
    float first = vgetq_lane_f32(source, 0);
    float second = vgetq_lane_f32(source, 1);
    return vcombine_f32(vdup_n_f32(first), vdup_n_f32(second));
}

static float32x4_t xmm_shuffle_44(float32x4_t a, float32x4_t b)
{
    return vcombine_f32(vget_low_f32(a), vget_low_f32(b));
}

static float32x4_t xmm_shuffle_2e(float32x4_t source)
{
    float32x2_t high = vdup_n_f32(vgetq_lane_f32(source, 2));
    high = vset_lane_f32(vgetq_lane_f32(source, 0), high, 1);
    return vcombine_f32(vget_high_f32(source), high);
}

static int is_plain_guest_span(uint32_t address, size_t size)
{
    return size != 0 && address < XBOX_MMIO_BASE
        && (uint64_t)address + size <= XBOX_MMIO_BASE;
}

static uint32_t folded(uint32_t address)
{
    return XBOX_DEV_FOLD(address);
}

static int ranges_overlap(uint32_t left, size_t left_size,
                          uint32_t right, size_t right_size)
{
    uint64_t left_end = (uint64_t)left + left_size;
    uint64_t right_end = (uint64_t)right + right_size;
    return (uint64_t)left < right_end && (uint64_t)right < left_end;
}

static int append_store(XmvCall *call, uint32_t address, uint8_t size)
{
    if (call->store_count >= XMV_WRITE_COUNT
            || !is_plain_guest_span(address, size))
        return 0;
    call->stores[call->store_count].address = address;
    call->stores[call->store_count].size = size;
    call->store_count++;
    return 1;
}

static int append_read(const XmvCall *call, uint32_t address, size_t size)
{
    (void)call;
    return is_plain_guest_span(address, size);
}

static int prepare_call(XmvCall *call)
{
    uint32_t ebp;
    uint32_t esi, ecx, edx, edi, eax;
    uint32_t i;
    uint32_t sp = g_esp;

    call->store_count = 0;
    call->sp = sp;
    if (sp < 16u || !is_plain_guest_span(sp - 16u, 16u)
            || !is_plain_guest_span(sp, 32u))
        return 0;
    /* PUSH32/POP32 use MEM32 and do not fold the tiled aperture. A normal
     * guest stack is ordinary RAM; keep unusual tiled stacks on the reference. */
    if (folded(sp - 16u) != sp - 16u || folded(sp + 31u) != sp + 31u)
        return 0;
    ebp = sp - 4u;
    for (i = 0; i < 7; i++) {
        uint32_t address = ebp + 8u + i * 4u;
        if (!append_read(call, address, 4u))
            return 0;
        call->args[i] = MMIO_RD32(address);
    }

    if (!append_store(call, sp - 4u, 4u)
            || !append_store(call, sp - 8u, 4u)
            || !append_store(call, sp - 12u, 4u)
            || !append_store(call, sp - 16u, 4u))
        return 0;

    esi = call->args[0];
    ecx = call->args[1];
    edx = call->args[2];
    edi = call->args[5];
    eax = XMV_LOOP_COUNT;
    for (i = 0; i < XMV_LOOP_COUNT; i++) {
        uint32_t address[6];
        uint32_t j;
        address[0] = ecx;
        address[1] = edx;
        address[2] = esi;
        address[3] = esi + call->args[3];
        address[4] = esi + 4u;
        address[5] = esi + call->args[3] + 4u;
        for (j = 0; j < 6; j++)
            if (!append_read(call, address[j], 4u))
                return 0;

        if (!append_store(call, edi, 8u)
                || !append_store(call, edi + 8u, 8u)
                || !append_store(call, edi + call->args[6], 8u)
                || !append_store(call, edi + call->args[6] + 8u, 8u)
                || !append_store(call, edi + 0x10u, 8u)
                || !append_store(call, edi + 0x18u, 8u)
                || !append_store(call, edi + call->args[6] + 0x10u, 8u)
                || !append_store(call, edi + call->args[6] + 0x18u, 8u))
            return 0;

        eax--;
        if (eax == 0)
            break;
        if (eax & 1u) {
            edi += 0x20u;
            esi += 8u;
            ecx += 4u;
            edx += 4u;
        } else {
            edi += call->args[6] * 2u - 0x20u;
            esi += call->args[3] * 2u - 8u;
            ecx += call->args[4] - 4u;
            edx += call->args[4] - 4u;
        }
    }

    if (call->store_count != XMV_WRITE_COUNT)
        return 0;

    /* The translated function reloads its stride arguments during each
     * iteration. Output aliasing those slots or the saved-register area could
     * change how its own epilogue runs, so leave those unusual calls to C. */
    for (i = 4u; i < call->store_count; i++) {
        uint32_t address = folded(call->stores[i].address);
        size_t size = call->stores[i].size;
        if (ranges_overlap(address, size, sp - 16u, 16u)
                || ranges_overlap(address, size, sp + 4u, 28u))
            return 0;
    }
    return 1;
}

static uint32_t guest_read32(uint32_t address)
{
    return MMIO_RD32(address);
}

static void guest_store32(const XmvCall *call, size_t *cursor,
                          uint32_t value)
{
    const XmvStore *store = &call->stores[(*cursor)++];
    MMIO_WR32(store->address, value);
}

static void guest_store64(const XmvCall *call, size_t *cursor,
                          RecompMmx value)
{
    const XmvStore *store = &call->stores[(*cursor)++];
    memcpy((void *)XBOX_PTR(folded(store->address)), &value, sizeof(value));
}

typedef struct XmvSimdState {
    RecompMmx mm0, mm1, mm2, mm3, mm4, mm5, mm6, mm7;
    float32x4_t xmm0, xmm1, xmm2, xmm3, xmm4, xmm5, xmm6, xmm7;
} XmvSimdState;

static void convert_pixel(XmvSimdState *state, RecompMmx input)
{
    state->mm0 = mmx_unpack_low_bytes(input, state->mm4);
    state->mm0 = mmx_add_words(state->mm0, state->mm7);
    state->mm1 = mmx_shuffle_words(state->mm0, 250u);
    state->mm0 = mmx_shuffle_words(state->mm0, 80u);
    state->mm0 = mmx_madd_words(state->mm0, state->mm5);
    state->mm1 = mmx_madd_words(state->mm1, state->mm5);
    state->xmm0 = xmm_from_pi(state->xmm0, state->mm0);
    state->xmm3 = xmm_from_pi(state->xmm3, state->mm1);
    state->xmm0 = xmm_shuffle_44(state->xmm0, state->xmm3);
    state->xmm3 = vmulq_f32(state->xmm1, state->xmm4);
    state->xmm3 = vaddq_f32(state->xmm3, state->xmm0);

    state->mm0 = mmx_shift_left_dwords(state->mm7, 20u);
    state->mm2 = mmx_shift_arithmetic_dwords(mmx_from_ps(state->xmm3), 15u);
    state->mm2 = mmx_pack_signed_dwords(state->mm2, state->mm4);
    state->mm2 = mmx_pack_unsigned_bytes(state->mm2, state->mm4);
    state->mm2 = mmx_unpack_low_bytes(state->mm2, state->mm4);
    state->mm2 = mmx_unpack_low_words(state->mm2, state->mm4);
    state->mm0 = mmx_or(state->mm0, state->mm2);

    state->mm1 = mmx_shift_left_dwords(state->mm7, 20u);
    state->xmm3 = xmm_shuffle_2e(state->xmm3);
    state->mm2 = mmx_shift_arithmetic_dwords(mmx_from_ps(state->xmm3), 15u);
    state->mm2 = mmx_pack_signed_dwords(state->mm2, state->mm4);
    state->mm2 = mmx_pack_unsigned_bytes(state->mm2, state->mm4);
    state->mm2 = mmx_unpack_low_bytes(state->mm2, state->mm4);
    state->mm2 = mmx_unpack_low_words(state->mm2, state->mm4);
    state->mm1 = mmx_or(state->mm1, state->mm2);

    state->xmm3 = vmulq_f32(state->xmm2, state->xmm7);
    state->xmm3 = vaddq_f32(state->xmm3, state->xmm0);
    state->mm2 = mmx_shift_arithmetic_dwords(mmx_from_ps(state->xmm3), 15u);
    state->mm2 = mmx_pack_signed_dwords(state->mm2, state->mm4);
    state->mm2 = mmx_pack_unsigned_bytes(state->mm2, state->mm4);
    state->mm2 = mmx_unpack_low_bytes(state->mm2, state->mm4);
    state->mm2 = mmx_unpack_low_words(state->mm2, state->mm4);
    state->mm2 = mmx_shift_left_qword(state->mm2, 16u);
    state->mm0 = mmx_or(state->mm0, state->mm2);

    state->xmm3 = xmm_shuffle_2e(state->xmm3);
    state->mm2 = mmx_shift_arithmetic_dwords(mmx_from_ps(state->xmm3), 15u);
    state->mm2 = mmx_pack_signed_dwords(state->mm2, state->mm4);
    state->mm2 = mmx_pack_unsigned_bytes(state->mm2, state->mm4);
    state->mm2 = mmx_unpack_low_bytes(state->mm2, state->mm4);
    state->mm2 = mmx_unpack_low_words(state->mm2, state->mm4);
    state->mm2 = mmx_shift_left_qword(state->mm2, 16u);
    state->mm1 = mmx_or(state->mm1, state->mm2);

    state->xmm3 = vmulq_f32(state->xmm2, state->xmm5);
    state->xmm0 = vaddq_f32(state->xmm0, state->xmm3);
    state->xmm3 = vmulq_f32(state->xmm1, state->xmm6);
    state->xmm0 = vaddq_f32(state->xmm0, state->xmm3);
    state->mm2 = mmx_shift_arithmetic_dwords(mmx_from_ps(state->xmm0), 15u);
    state->mm2 = mmx_pack_signed_dwords(state->mm2, state->mm4);
    state->mm2 = mmx_pack_unsigned_bytes(state->mm2, state->mm4);
    state->mm2 = mmx_unpack_low_bytes(state->mm2, state->mm4);
    state->mm2 = mmx_unpack_low_words(state->mm2, state->mm4);
    state->mm2 = mmx_shift_left_qword(state->mm2, 8u);
    state->mm0 = mmx_or(state->mm0, state->mm2);

    state->xmm0 = xmm_shuffle_2e(state->xmm0);
    state->mm2 = mmx_shift_arithmetic_dwords(mmx_from_ps(state->xmm0), 15u);
    state->mm2 = mmx_pack_signed_dwords(state->mm2, state->mm4);
    state->mm2 = mmx_pack_unsigned_bytes(state->mm2, state->mm4);
    state->mm2 = mmx_unpack_low_bytes(state->mm2, state->mm4);
    state->mm2 = mmx_unpack_low_words(state->mm2, state->mm4);
    state->mm2 = mmx_shift_left_qword(state->mm2, 8u);
    state->mm1 = mmx_or(state->mm1, state->mm2);
}

static void execute_neon(const XmvCall *call)
{
    RecompRegs *rr = recomp_rr_self();
    XmvSimdState state;
    uint32_t old_ebp = rr->r_ebp;
    uint32_t old_ebx = rr->r_ebx;
    uint32_t old_esi = rr->r_esi;
    uint32_t old_edi = rr->r_edi;
    uint32_t sp = call->sp;
    uint32_t frame = sp - 4u;
    uint32_t esi = call->args[0];
    uint32_t ecx = call->args[1];
    uint32_t edx = call->args[2];
    uint32_t eax = XMV_LOOP_COUNT;
    size_t store_cursor = 0;
    uint32_t iteration;

    state.mm0 = rr->r_mm[0]; state.mm1 = rr->r_mm[1];
    state.mm2 = rr->r_mm[2]; state.mm3 = rr->r_mm[3];
    state.mm4 = rr->r_mm[4]; state.mm5 = rr->r_mm[5];
    state.mm6 = rr->r_mm[6]; state.mm7 = rr->r_mm[7];
    state.xmm0 = vreinterpretq_f32_u32(vld1q_u32(rr->r_xmm[0].u));
    state.xmm1 = vreinterpretq_f32_u32(vld1q_u32(rr->r_xmm[1].u));
    state.xmm2 = vreinterpretq_f32_u32(vld1q_u32(rr->r_xmm[2].u));
    state.xmm3 = vreinterpretq_f32_u32(vld1q_u32(rr->r_xmm[3].u));
    state.xmm4 = vreinterpretq_f32_u32(vld1q_u32(rr->r_xmm[4].u));
    state.xmm5 = vreinterpretq_f32_u32(vld1q_u32(rr->r_xmm[5].u));
    state.xmm6 = vreinterpretq_f32_u32(vld1q_u32(rr->r_xmm[6].u));
    state.xmm7 = vreinterpretq_f32_u32(vld1q_u32(rr->r_xmm[7].u));

    /* x86 prologue: push ebp; mov ebp,esp; push ebx,esi,edi. */
    guest_store32(call, &store_cursor, old_ebp);
    guest_store32(call, &store_cursor, old_ebx);
    guest_store32(call, &store_cursor, old_esi);
    guest_store32(call, &store_cursor, old_edi);
    rr->r_ebp = frame;
    rr->r_seh_ebp = frame;

    for (iteration = 0; iteration < XMV_LOOP_COUNT; iteration++) {
        RecompMmx source0 = mmx_from32(guest_read32(ecx));
        RecompMmx source1 = mmx_from32(guest_read32(edx));
        RecompMmx source2;
        RecompMmx source3;
        RecompMmx source4;
        RecompMmx source5;

        state.mm0 = mmx_unpack_low_bytes(source0, state.mm4);
        state.mm3 = state.mm0;
        state.mm0 = mmx_unpack_low_words(state.mm0, state.mm4);
        state.mm0 = mmx_add_dwords(state.mm0, state.mm6);
        state.xmm1 = xmm_shuffle_50(xmm_from_pi(state.xmm1, state.mm0));

        state.mm0 = mmx_unpack_low_bytes(source1, state.mm4);
        state.mm1 = state.mm0;
        state.mm0 = mmx_unpack_low_words(state.mm0, state.mm4);
        state.mm0 = mmx_add_dwords(state.mm0, state.mm6);
        state.xmm2 = xmm_shuffle_50(xmm_from_pi(state.xmm2, state.mm0));
        state.mm3 = mmx_unpack_high_words(state.mm3, state.mm1);

        source2 = mmx_from32(guest_read32(esi));
        convert_pixel(&state, source2);
        guest_store64(call, &store_cursor, state.mm0);
        guest_store64(call, &store_cursor, state.mm1);

        source3 = mmx_from32(guest_read32(esi + call->args[3]));
        convert_pixel(&state, source3);
        guest_store64(call, &store_cursor, state.mm0);
        guest_store64(call, &store_cursor, state.mm1);

        state.mm0 = mmx_shift_left_dwords(state.mm3, 16u);
        state.mm0 = mmx_shift_right_dwords(state.mm0, 16u);
        state.mm0 = mmx_add_dwords(state.mm0, state.mm6);
        state.xmm1 = xmm_shuffle_50(xmm_from_pi(state.xmm1, state.mm0));
        state.mm3 = mmx_shift_right_dwords(state.mm3, 16u);
        state.mm3 = mmx_add_dwords(state.mm3, state.mm6);
        state.xmm2 = xmm_shuffle_50(xmm_from_pi(state.xmm2, state.mm3));

        source4 = mmx_from32(guest_read32(esi + 4u));
        convert_pixel(&state, source4);
        guest_store64(call, &store_cursor, state.mm0);
        guest_store64(call, &store_cursor, state.mm1);

        source5 = mmx_from32(guest_read32(esi + call->args[3] + 4u));
        convert_pixel(&state, source5);
        guest_store64(call, &store_cursor, state.mm0);
        guest_store64(call, &store_cursor, state.mm1);

        eax--;
        if (eax == 0)
            break;
        if (eax & 1u) {
            esi += 8u;
            ecx += 4u;
            edx += 4u;
        } else {
            esi += call->args[3] * 2u - 8u;
            ecx += call->args[4] - 4u;
            edx += call->args[4] - 4u;
        }
    }

    /* The x86 epilogue restores callee-saved registers and pops 28 bytes of
     * arguments plus the return address. Its current frame remains published
     * in g_ebp/g_seh_ebp just as in the generated routine. */
    rr->r_eax = eax;
    rr->r_ecx = ecx;
    rr->r_edx = edx;
    rr->r_ebx = old_ebx;
    rr->r_esi = old_esi;
    rr->r_edi = old_edi;
    rr->r_esp = sp + 32u;
    rr->r_ebp = frame;
    rr->r_seh_ebp = frame;
    rr->r_mm[0] = state.mm0; rr->r_mm[1] = state.mm1;
    rr->r_mm[2] = state.mm2; rr->r_mm[3] = state.mm3;
    vst1q_u32(rr->r_xmm[0].u, vreinterpretq_u32_f32(state.xmm0));
    vst1q_u32(rr->r_xmm[1].u, vreinterpretq_u32_f32(state.xmm1));
    vst1q_u32(rr->r_xmm[2].u, vreinterpretq_u32_f32(state.xmm2));
    vst1q_u32(rr->r_xmm[3].u, vreinterpretq_u32_f32(state.xmm3));
}

static uint8_t *guest_byte(uint32_t folded_address)
{
    return (uint8_t *)XBOX_PTR(folded_address);
}

static size_t write_byte_count(const XmvCall *call)
{
    size_t i;
    size_t count = 0;
    for (i = 0; i < call->store_count; i++)
        count += call->stores[i].size;
    return count;
}

static void save_guest_bytes(const XmvCall *call, uint8_t *bytes)
{
    size_t i;
    size_t cursor = 0;
    for (i = 0; i < call->store_count; i++) {
        const XmvStore *store = &call->stores[i];
        uint32_t base = folded(store->address);
        unsigned byte;
        for (byte = 0; byte < store->size; byte++)
            bytes[cursor++] = *guest_byte(base + byte);
    }
}

static void restore_guest_bytes(const XmvCall *call, const uint8_t *bytes)
{
    size_t i;
    size_t cursor = 0;
    for (i = 0; i < call->store_count; i++) {
        const XmvStore *store = &call->stores[i];
        uint32_t base = folded(store->address);
        unsigned byte;
        for (byte = 0; byte < store->size; byte++)
            *guest_byte(base + byte) = bytes[cursor++];
    }
}

static int guest_bytes_match(const XmvCall *call, const uint8_t *bytes)
{
    size_t i;
    size_t cursor = 0;
    for (i = 0; i < call->store_count; i++) {
        const XmvStore *store = &call->stores[i];
        uint32_t base = folded(store->address);
        unsigned byte;
        for (byte = 0; byte < store->size; byte++)
            if (*guest_byte(base + byte) != bytes[cursor++])
                return 0;
    }
    return 1;
}

static int native_rounding_is_compatible(void)
{
    return fegetround() == FE_TONEAREST;
}

static BlackXmvConvertMode parse_mode(void)
{
    const char *value = getenv("RECOMP_BLACK_XMV_CONVERT");
    if (!value || !value[0])
        return BLACK_XMV_CONVERT_VERIFY;
    if (strcmp(value, "0") == 0 || strcmp(value, "off") == 0
            || strcmp(value, "generated") == 0)
        return BLACK_XMV_CONVERT_OFF;
    if (strcmp(value, "verify") == 0)
        return BLACK_XMV_CONVERT_VERIFY;
    if (strcmp(value, "1") == 0 || strcmp(value, "neon") == 0
            || strcmp(value, "native") == 0)
        return BLACK_XMV_CONVERT_NEON;
    fprintf(stderr, "[XMV] unknown converter mode '%s'; using generated code\n",
            value);
    return BLACK_XMV_CONVERT_OFF;
}

void black_xmv_convert_set_mode(BlackXmvConvertMode mode)
{
    if (mode < BLACK_XMV_CONVERT_OFF || mode > BLACK_XMV_CONVERT_NEON)
        mode = BLACK_XMV_CONVERT_OFF;
    atomic_store_explicit(&s_mode, (int)mode, memory_order_relaxed);
}


static BlackXmvConvertMode current_mode(void)
{
    int mode = atomic_load_explicit(&s_mode, memory_order_relaxed);
    if (mode < 0) {
        int expected = -1;
        int desired = (int)parse_mode();
        if (!atomic_compare_exchange_strong_explicit(
                    &s_mode, &expected, desired,
                    memory_order_relaxed, memory_order_relaxed))
            mode = expected;
        else
            mode = desired;
    }
    return (BlackXmvConvertMode)mode;
}

void black_xmv_convert_dispatch(void)
{
    BlackXmvConvertMode mode = current_mode();
    XmvCall call;

    if (mode == BLACK_XMV_CONVERT_OFF) {
        sub_002401D2_gen();
        return;
    }

    /* Every lifted function checks contention at entry. Delegate to that
     * generated entry when a guest thread is waiting, so the scheduler runs
     * exactly once before we inspect this thread's register file. */
    if (g_gil_contended) {
        sub_002401D2_gen();
        return;
    }
    if (!prepare_call(&call) || !native_rounding_is_compatible()) {
        sub_002401D2_gen();
        return;
    }

    if (mode == BLACK_XMV_CONVERT_NEON) {
        execute_neon(&call);
        return;
    }

    if (mode == BLACK_XMV_CONVERT_VERIFY) {
        unsigned verified = atomic_load_explicit(&s_verified, memory_order_relaxed);
        if (verified >= XMV_VERIFY_LIMIT) {
            execute_neon(&call);
            return;
        }
        {
            RecompRegs *rr = recomp_rr_self();
            XmvSnapshot original;
            RecompRegs native_regs;
            uint8_t native_bytes[XMV_WRITE_BYTES];
            int matched;

            if (write_byte_count(&call) != XMV_WRITE_BYTES) {
                sub_002401D2_gen();
                return;
            }
            original.regs = *rr;
            save_guest_bytes(&call, original.bytes);
            execute_neon(&call);
#ifdef BLACK_XMV_CONVERT_TESTING
            if (atomic_exchange_explicit(&s_corrupt_next_candidate, 0,
                                         memory_order_relaxed)) {
                uint8_t *first_output = guest_byte(
                    folded(call.stores[4].address));
                *first_output ^= 1u;
                rr->r_eax ^= 1u;
            }
#endif
            native_regs = *rr;
            save_guest_bytes(&call, native_bytes);
            restore_guest_bytes(&call, original.bytes);
            *rr = original.regs;
            sub_002401D2_gen();
            matched = memcmp(&native_regs, rr, sizeof(native_regs)) == 0
                   && guest_bytes_match(&call, native_bytes);
            if (matched) {
                restore_guest_bytes(&call, native_bytes);
                *rr = native_regs;
                verified = atomic_fetch_add_explicit(
                    &s_verified, 1, memory_order_relaxed) + 1u;
                if (verified == 1u || verified == XMV_VERIFY_LIMIT)
                    fprintf(stderr,
                            "[XMV] NEON verified %u/%u converter calls; 0 mismatches\n",
                            verified, XMV_VERIFY_LIMIT);
            } else {
                unsigned mismatches = atomic_fetch_add_explicit(
                    &s_mismatches, 1, memory_order_relaxed) + 1u;
                atomic_store_explicit(&s_mode, BLACK_XMV_CONVERT_OFF,
                                      memory_order_relaxed);
                fprintf(stderr,
                        "[XMV] NEON mismatch on verification call %u; kept generated result and disabled fast path\n",
                        mismatches);
            }
        }
    }
}

void sub_002401D2(void)
{
    black_xmv_convert_dispatch();
}

#ifdef BLACK_XMV_CONVERT_TESTING
void black_xmv_convert_test_corrupt_next_candidate(void)
{
    atomic_store_explicit(&s_corrupt_next_candidate, 1, memory_order_relaxed);
}
#endif
