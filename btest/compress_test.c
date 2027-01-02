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


#include <balloon.h>
#include <string.h>

#include "mutest.h"

#include "libballoon/compress.h"
#include "libballoon/encode.h"


void 
mu_test_compress () 
{
    size_t block_size = 16;
    unsigned char out[block_size];
    unsigned char bufA[block_size];
    unsigned char bufB[block_size];
    memset (out, 0, block_size);

    uint64_t cnt = 0;
    unsigned const char *blocks[2];
    blocks[0] = bufA;
    blocks[1] = bufB;
    mu_ensure (!compress (&cnt, out, blocks, 2));
}

static void
sha256_ref_compress (uint64_t ctr, unsigned char out[BLOCK_SIZE],
    const unsigned char *blocks[], size_t count)
{
  SHA256_CTX ctx;
  unsigned char ctr_le[8];
  uint64_to_littleend_bytes (ctr_le, 8, ctr);
  mu_ensure (SHA256_Init (&ctx) == 1);
  mu_ensure (SHA256_Update (&ctx, ctr_le, 8) == 1);
  for (size_t i = 0; i < count; i++)
    mu_ensure (SHA256_Update (&ctx, blocks[i], BLOCK_SIZE) == 1);
  mu_ensure (SHA256_Final (out, &ctx) == 1);
}

void
mu_test_compress_exact_all_counts (void)
{
  unsigned char raw[8 * BLOCK_SIZE];
  for (size_t i = 0; i < sizeof (raw); i++)
    raw[i] = (unsigned char)((i * 37 + 11) & 0xff);

  const unsigned char *ptrs[8];
  for (size_t i = 0; i < 8; i++)
    ptrs[i] = raw + i * BLOCK_SIZE;

  const size_t counts[] = { 0, 1, 2, 3, 4, 5, 6, 8 };
  uint64_t ctr = 0x0102030405060708ULL;
  for (size_t i = 0; i < sizeof (counts) / sizeof (counts[0]); i++) {
    unsigned char got[BLOCK_SIZE];
    unsigned char exp[BLOCK_SIZE];
    uint64_t before = ctr;
    sha256_ref_compress (before, exp, ptrs, counts[i]);
    mu_ensure (!compress (&ctr, got, ptrs, counts[i]));
    mu_check (ctr == before + 1);
    mu_check (memcmp (got, exp, BLOCK_SIZE) == 0);
  }
}

void
mu_test_expand_exact (void)
{
  const size_t n_blocks = 16;
  unsigned char buf[16 * BLOCK_SIZE];
  unsigned char ref[16 * BLOCK_SIZE];
  for (size_t i = 0; i < BLOCK_SIZE; i++) {
    buf[i] = (unsigned char)(i * 19 + 3);
    ref[i] = buf[i];
  }

  uint64_t ctr_got = 7;
  mu_ensure (!expand (&ctr_got, buf, n_blocks));
  mu_check (ctr_got == 7 + n_blocks - 1);

  uint64_t ctr_ref = 7;
  for (size_t i = 1; i < n_blocks; i++) {
    const unsigned char *prev[1] = { ref + (i - 1) * BLOCK_SIZE };
    sha256_ref_compress (ctr_ref++, ref + i * BLOCK_SIZE, prev, 1);
  }
  mu_check (memcmp (buf, ref, sizeof (buf)) == 0);
}

