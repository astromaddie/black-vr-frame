#ifndef BLACK_FRAME_MOVIE_SKIP_H
#define BLACK_FRAME_MOVIE_SKIP_H

/* Standard generated-function wrapper recognized by tools.recomp. */
void sub_000C4570(void);

#ifdef BLACK_MOVIE_SKIP_TESTING
#include <stdint.h>
void black_movie_skip_test_reset(void);
void black_movie_skip_test_set_before_commit_hook(void (*hook)(void));
void black_movie_skip_test_set_now_ns(uint64_t now_ns);
#endif

#endif
