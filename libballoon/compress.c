/*
 * Copyright (c) 2015, Henry Corrigan-Gibbs
 * 
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 * 
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH
 * REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND
 * FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT,
 * INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM
 * LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR
 * OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
 * PERFORMANCE OF THIS SOFTWARE.
 */


#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "compress.h"
#include "encode.h"
#include "errors.h"

static inline void
store_le64 (uint8_t p[8], uint64_t v)
{
  p[0] = (uint8_t)(v & 0xff);
  p[1] = (uint8_t)((v >> 8) & 0xff);
  p[2] = (uint8_t)((v >> 16) & 0xff);
  p[3] = (uint8_t)((v >> 24) & 0xff);
  p[4] = (uint8_t)((v >> 32) & 0xff);
  p[5] = (uint8_t)((v >> 40) & 0xff);
  p[6] = (uint8_t)((v >> 48) & 0xff);
  p[7] = (uint8_t)((v >> 56) & 0xff);
}

static inline void
store_be32 (uint8_t p[4], uint32_t v)
{
  p[0] = (uint8_t)((v >> 24) & 0xff);
  p[1] = (uint8_t)((v >> 16) & 0xff);
  p[2] = (uint8_t)((v >> 8) & 0xff);
  p[3] = (uint8_t)(v & 0xff);
}

static inline void
store_be64 (uint8_t p[8], uint64_t v)
{
  p[0] = (uint8_t)((v >> 56) & 0xff);
  p[1] = (uint8_t)((v >> 48) & 0xff);
  p[2] = (uint8_t)((v >> 40) & 0xff);
  p[3] = (uint8_t)((v >> 32) & 0xff);
  p[4] = (uint8_t)((v >> 24) & 0xff);
  p[5] = (uint8_t)((v >> 16) & 0xff);
  p[6] = (uint8_t)((v >> 8) & 0xff);
  p[7] = (uint8_t)(v & 0xff);
}

/*
 * Hash a pre-padded FIPS 180-4 SHA-256 message whose byte length is an exact
 * multiple of SHA256_CBLOCK (64). Because SHA256_Update processes full 64-byte
 * blocks directly into ctx.h[0..7], this runs all blocks in a single OpenSSL
 * compression pass without per-block staging or SHA256_Final.
 */
static inline int
sha256_hash_padded (uint8_t out[BLOCK_SIZE], const uint8_t *padded, size_t padded_len)
{
  SHA256_CTX ctx;
  if (!SHA256_Init (&ctx))
    return ERROR_OPENSSL_HASH;
  if (!SHA256_Update (&ctx, padded, padded_len))
    return ERROR_OPENSSL_HASH;

  for (size_t i = 0; i < 8; i++)
    store_be32 (out + i * 4, ctx.h[i]);

  return ERROR_NONE;
}

int 
compress (uint64_t *counter, uint8_t *out, const uint8_t *blocks[], size_t blocks_to_comp)
{
  // TODO: Insert hash metadata (block index and node index) at
  // each compression function call to prevent state reuse.

  if (blocks_to_comp <= 2 + N_NEIGHBORS) {
    /*
     * Derivation of padded_len for 0 <= blocks_to_comp <= 2 + N_NEIGHBORS (5):
     *   msg_len = 8 + blocks_to_comp * 32, so msg_len % 64 is always 8 (even)
     *   or 40 (odd), both <= 55. Thus the 0x80 byte, zero padding, and 8-byte
     *   big-endian bit length always fit in ((blocks_to_comp / 2) + 1) blocks
     *   of 64 bytes (64, 128, or 192 bytes).
     */
    const size_t msg_len = 8 + blocks_to_comp * BLOCK_SIZE;
    const size_t padded_len = ((blocks_to_comp / 2) + 1) * SHA256_CBLOCK;
    uint8_t msg[((2 + N_NEIGHBORS) / 2 + 1) * SHA256_CBLOCK];

    store_le64 (msg, *counter);
    for (size_t i = 0; i < blocks_to_comp; i++)
      memcpy (msg + 8 + i * BLOCK_SIZE, blocks[i], BLOCK_SIZE);

    msg[msg_len] = 0x80;
    memset (msg + msg_len + 1, 0, padded_len - msg_len - 9);
    store_be64 (msg + padded_len - 8, (uint64_t)msg_len * 8ULL);

    int error = sha256_hash_padded (out, msg, padded_len);
    if (error)
      return error;

    *counter += 1;
    return ERROR_NONE;
  }

  SHA256_CTX ctx;
  uint8_t temp[8];

  if (!SHA256_Init (&ctx))
    return ERROR_OPENSSL_HASH;

  uint64_to_littleend_bytes (temp, 8, *counter);
  if (!SHA256_Update (&ctx, temp, 8))
    return ERROR_OPENSSL_HASH;

  for (unsigned int i = 0; i < blocks_to_comp; i++) {
    if (!SHA256_Update (&ctx, blocks[i], BLOCK_SIZE))
      return ERROR_OPENSSL_HASH;
  }

  if (!SHA256_Final (out, &ctx))
    return ERROR_OPENSSL_HASH;

  *counter += 1;

  return ERROR_NONE;
}


int 
expand (uint64_t *counter, uint8_t *buf, size_t blocks_in_buf)
{
  if (blocks_in_buf <= 1)
    return ERROR_NONE;

  /* 8-byte counter + 32-byte previous block = 40 bytes (320 bits) -> 1 SHA-256 block. */
  uint8_t msg[SHA256_CBLOCK];
  msg[40] = 0x80;
  memset (msg + 41, 0, 15);
  store_be64 (msg + 56, 40ULL * 8ULL);

  const uint8_t *prev = buf;
  uint8_t *cur = buf + BLOCK_SIZE;
  uint64_t ctr = *counter;

  for (size_t i = 1; i < blocks_in_buf; i++) {
    // Block[i] = Hash(ctr || Block[i-1])
    store_le64 (msg, ctr);
    memcpy (msg + 8, prev, BLOCK_SIZE);

    int error = sha256_hash_padded (cur, msg, SHA256_CBLOCK);
    if (error) {
      *counter = ctr;
      return error;
    }

    ctr++;
    prev = cur;
    cur += BLOCK_SIZE;
  }

  *counter = ctr;
  return ERROR_NONE;
}
