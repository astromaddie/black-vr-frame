#ifndef BLACK_FRAME_XMV_CONVERT_H
#define BLACK_FRAME_XMV_CONVERT_H

typedef enum BlackXmvConvertMode {
    BLACK_XMV_CONVERT_OFF = 0,
    BLACK_XMV_CONVERT_VERIFY = 1,
    BLACK_XMV_CONVERT_NEON = 2,
} BlackXmvConvertMode;

void black_xmv_convert_set_mode(BlackXmvConvertMode mode);
void black_xmv_convert_dispatch(void);
#ifdef BLACK_XMV_CONVERT_TESTING
void black_xmv_convert_test_corrupt_next_candidate(void);
#endif

/* Standard generated-function wrapper recognized by tools.recomp. */
void sub_002401D2(void);

#endif
