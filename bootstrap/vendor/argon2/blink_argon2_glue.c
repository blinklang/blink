/* Blink's side of the vendored Argon2 core: the one entry point that bootstrap/runtime_argon2.h
 * declares. Built with the engine, with no runtime.h and no GC. */

#include <stddef.h>
#include <stdint.h>

#include "argon2.h"

int64_t blink_argon2id_raw(const uint8_t* pwd, int64_t pwd_len, const uint8_t* salt, int64_t salt_len,
                           int64_t t, int64_t m_kib, int64_t p, uint8_t* out, int64_t out_len) {
    if (pwd_len < 0 || salt_len < 0 || out_len < 0 || t < 0 || m_kib < 0 || p < 0) return ARGON2_INCORRECT_PARAMETER;
    if (t > UINT32_MAX || m_kib > UINT32_MAX || p > UINT32_MAX) return ARGON2_INCORRECT_PARAMETER;
    if ((uint64_t)pwd_len > UINT32_MAX || (uint64_t)salt_len > UINT32_MAX || (uint64_t)out_len > UINT32_MAX) {
        return ARGON2_INCORRECT_PARAMETER;
    }
    return argon2id_hash_raw((uint32_t)t, (uint32_t)m_kib, (uint32_t)p, pwd, (size_t)pwd_len, salt,
                             (size_t)salt_len, out, (size_t)out_len);
}
