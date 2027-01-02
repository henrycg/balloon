/*
 * Copyright (c) 2015-2016, Henry Corrigan-Gibbs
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
#include <stdlib.h>
#include <string.h>

#include "bitstream.h"
#include "constants.h"
#include "compress.h"
#include "encode.h"
#include "errors.h"
#include "hash_state.h"

#define MIN(a, b) ((a < b) ? (a) : (b))

void *
block_index (const struct hash_state *s, size_t i)
{
  return s->buffer + (BLOCK_SIZE * i);
}

static uint64_t
options_n_blocks (const struct balloon_options *opts)
{
  const uint32_t bsize = BLOCK_SIZE;
  // Covert s_cost into KB
  uint64_t ret = (opts->s_cost * 1024) / bsize;
  return (ret < BLOCKS_MIN) ? BLOCKS_MIN : ret;
}


void *
block_last (const struct hash_state *s)
{
  return block_index (s, s->n_blocks - 1);
}


int 
hash_state_init (struct hash_state *s, const struct balloon_options *opts,
    const uint8_t salt[SALT_LEN])
{
  s->counter = 0;
  s->n_blocks = options_n_blocks (opts);

  // Force number of blocks to be even
  if (s->n_blocks % 2 != 0) s->n_blocks++;

  s->has_mixed = false;
  s->opts = opts;

  // TODO: Make sure that this multiplication doesn't overflow 
  // (or use calloc or realloc)
  s->buffer = malloc (s->n_blocks * BLOCK_SIZE);

  int error;
  if ((error = bitstream_init (&s->bstream)))
    return error;
  if ((error = bitstream_seed_add (&s->bstream, salt, SALT_LEN)))
    return error;

  uint8_t temp[4];
  uint32_to_littleend_bytes (temp, 4, opts->s_cost);
  if ((error = bitstream_seed_add(&s->bstream, temp, 4)))
    return error;

  uint32_to_littleend_bytes (temp, 4, opts->t_cost);
  if ((error = bitstream_seed_add(&s->bstream, temp, 4)))
    return error;

  uint32_to_littleend_bytes (temp, 4, opts->n_threads);
  if ((error = bitstream_seed_add(&s->bstream, temp, 4)))
    return error;

  if ((error = bitstream_seed_finalize (&s->bstream)))
    return error;

  return (s->buffer) ? ERROR_NONE : ERROR_MALLOC;
}

int
hash_state_free (struct hash_state *s)
{
  int error;
  if ((error = bitstream_free (&s->bstream)))
    return error;
  free (s->buffer);
  return ERROR_NONE;
}

int 
hash_state_fill (struct hash_state *s, 
    const uint8_t salt[SALT_LEN],
    const uint8_t *in, size_t inlen)
{
  int error;
  uint8_t temp[8];

  // Hash salt and password into 0-th block
  SHA256_CTX c;
  if (!SHA256_Init(&c))
    return ERROR_OPENSSL_HASH;
  uint64_to_littleend_bytes (temp, 8, s->counter);
  if (!SHA256_Update(&c, temp, 8))
    return ERROR_OPENSSL_HASH;
  if (!SHA256_Update(&c, salt, SALT_LEN))
    return ERROR_OPENSSL_HASH;
  if (!SHA256_Update(&c, in, inlen))
    return ERROR_OPENSSL_HASH;
  uint32_to_littleend_bytes (temp, 4, s->opts->s_cost);
  if (!SHA256_Update(&c, temp, 4))
    return ERROR_OPENSSL_HASH;
  uint32_to_littleend_bytes (temp, 4, s->opts->t_cost);
  if (!SHA256_Update(&c, temp, 4))
    return ERROR_OPENSSL_HASH;
  uint32_to_littleend_bytes (temp, 4, s->opts->n_threads);
  if (!SHA256_Update(&c, temp, 4))
    return ERROR_OPENSSL_HASH;
  if (!SHA256_Final(s->buffer, &c))
    return ERROR_OPENSSL_HASH;

  s->counter++;

  if ((error = expand (&s->counter, s->buffer, s->n_blocks)))
    return error;

  return ERROR_NONE;
}

static inline size_t
mix_neighbor_idx (uint64_t neighbor, size_t n_blocks, bool pow2, uint64_t mask)
{
  return pow2 ? (size_t)(neighbor & mask) : (size_t)(neighbor % n_blocks);
}

int 
hash_state_mix (struct hash_state *s)
{
  int error;
  const size_t n_blocks = s->n_blocks;
  const bool pow2 = (n_blocks != 0) && ((n_blocks & (n_blocks - 1)) == 0);
  const uint64_t mask = (uint64_t)(n_blocks - 1);
  uint8_t * const base = s->buffer;
  const uint8_t *prev_block = base + (BLOCK_SIZE * (n_blocks - 1));
  uint8_t *cur_block = base;

  const uint8_t *cur_nbr[N_NEIGHBORS];
  if (n_blocks > 0) {
    for (size_t n = 0; n < N_NEIGHBORS; n++) {
      uint64_t neighbor;
      if ((error = bitstream_rand_uint64 (&s->bstream, &neighbor)))
        return error;
      cur_nbr[n] = base + (BLOCK_SIZE * mix_neighbor_idx (neighbor, n_blocks, pow2, mask));
    }
  }

  // Simplest design: hash in place with one buffer
  for (size_t i = 0; i < n_blocks; i++) {
    const uint8_t *blocks[2+N_NEIGHBORS];

    blocks[0] = prev_block;
    blocks[1] = cur_block;
    for (size_t n = 0; n < N_NEIGHBORS; n++)
      blocks[2 + n] = cur_nbr[n];

    // Draw and prefetch next block's random neighbors while hashing block i.
    if (i + 1 < n_blocks) {
      for (size_t n = 0; n < N_NEIGHBORS; n++) {
        uint64_t neighbor;
        if ((error = bitstream_rand_uint64 (&s->bstream, &neighbor)))
          return error;
        cur_nbr[n] = base + (BLOCK_SIZE * mix_neighbor_idx (neighbor, n_blocks, pow2, mask));
#if defined(__GNUC__) || defined(__clang__)
        __builtin_prefetch (cur_nbr[n], 0, 1);
#endif
      }
    }

    // Hash value of neighbors into cur_block.
    if ((error = compress (&s->counter, cur_block, blocks, 2+N_NEIGHBORS)))
      return error;

    prev_block = cur_block;
    cur_block += BLOCK_SIZE;
  }
  s->has_mixed = true;
  return ERROR_NONE;
}

int 
hash_state_extract (const struct hash_state *s, uint8_t out[BLOCK_SIZE])
{
  if (!s->has_mixed)
    return ERROR_CANNOT_EXTRACT_BEFORE_MIX;

  // Return bytes derived from the last block of the buffer.
  uint8_t *b = block_last (s);
  memcpy ((char *)out, (const char *)b, BLOCK_SIZE);
  return ERROR_NONE;
}

