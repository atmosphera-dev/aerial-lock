#pragma once

#include <limits.h>
#include <stdint.h>
#include <security/_pam_types.h>

/* Includes the trailing NUL. Never redefine the system PAM header's macro. */
#ifdef AERIAL_AUTH_MAX_RESP_SIZE_OVERRIDE
#define AERIAL_AUTH_MAX_RESP_SIZE AERIAL_AUTH_MAX_RESP_SIZE_OVERRIDE
#else
#define AERIAL_AUTH_MAX_RESP_SIZE PAM_MAX_RESP_SIZE
#endif

/* Hex frames and their overhead must fit both buffer sizes and the int
 * lengths used by decoding/XKB. Check before evaluating 2*N+16 anywhere. */
#if AERIAL_AUTH_MAX_RESP_SIZE <= 0 || AERIAL_AUTH_MAX_RESP_SIZE > (INT_MAX - 16) / 2 || AERIAL_AUTH_MAX_RESP_SIZE > (SIZE_MAX - 16) / 2
#error "AERIAL_AUTH_MAX_RESP_SIZE must be positive and 2*N+16 must fit int and size_t"
#endif

#ifdef AERIAL_AUTH_MAX_RESP_SIZE_OVERRIDE
/* Build frontends accept only canonical decimal literals. Also reject literals
 * longer than int's range: some compilers merely warn and wrap an excessively
 * large literal before the preprocessor's numeric comparison above. */
#define AERIAL_AUTH_LIMIT_TEXT_IMPL(value) #value
#define AERIAL_AUTH_LIMIT_TEXT(value) AERIAL_AUTH_LIMIT_TEXT_IMPL(value)
typedef char aerial_auth_response_literal_fits_int[
    sizeof(AERIAL_AUTH_LIMIT_TEXT(AERIAL_AUTH_MAX_RESP_SIZE_OVERRIDE)) <=
    sizeof(AERIAL_AUTH_LIMIT_TEXT(INT_MAX)) ? 1 : -1];
#undef AERIAL_AUTH_LIMIT_TEXT
#undef AERIAL_AUTH_LIMIT_TEXT_IMPL
#endif
