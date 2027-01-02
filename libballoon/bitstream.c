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
#include <stdio.h>
#include <string.h>

#include "bitstream.h"
#include "constants.h"
#include "encode.h"
#include "errors.h"

#define MIN(a, b) (((a) < (b)) ? (a) : (b))

static const uint8_t ZERO_BUF[BITSTREAM_BUF_SIZE] = { 0 };

static inline uint64_t
load_le64 (const uint8_t p[8])
{
  return ((uint64_t)p[0])
       | ((uint64_t)p[1] << 8)
       | ((uint64_t)p[2] << 16)
       | ((uint64_t)p[3] << 24)
       | ((uint64_t)p[4] << 32)
       | ((uint64_t)p[5] << 40)
       | ((uint64_t)p[6] << 48)
       | ((uint64_t)p[7] << 56);
}

int
bitstream_init (struct bitstream *b)
{
  if (!SHA256_Init(&b->c))
    return ERROR_OPENSSL_HASH;
  b->initialized = false;
  b->buf_pos = 0;
  b->buf_len = 0;

  b->ctx = EVP_CIPHER_CTX_new ();
  if (!b->ctx)
    return ERROR_OPENSSL_AES;

  return ERROR_NONE;
}

int
bitstream_free (struct bitstream *b)
{
  uint8_t out[AES_BLOCK_SIZE];
  int outl;
  if (!EVP_EncryptFinal_ex (b->ctx, out, &outl))
    return ERROR_OPENSSL_AES;

  EVP_CIPHER_CTX_free (b->ctx);

  return ERROR_NONE;
}

int 
bitstream_seed_add (struct bitstream *b, const void *seed, size_t seedlen)
{
  if (b->initialized)
    return ERROR_BITSTREAM_FINALIZED;

  if (!SHA256_Update(&b->c, seed, seedlen))
    return ERROR_OPENSSL_HASH;
  return ERROR_NONE;
}

int 
bitstream_seed_finalize (struct bitstream *b)
{
  // Hash in and salt into a 128-bit AES key
  uint8_t key_bytes[SHA256_DIGEST_LENGTH];

  if (!SHA256_Final(key_bytes, &b->c))
    return ERROR_OPENSSL_HASH;

  uint8_t iv[AES_BLOCK_SIZE];
  memset (iv, 0, AES_BLOCK_SIZE);

  if (!EVP_EncryptInit (b->ctx, EVP_aes_128_ctr (), key_bytes, iv))
    return ERROR_OPENSSL_AES;

  if (!EVP_CIPHER_CTX_set_padding (b->ctx, 1))
    return ERROR_OPENSSL_AES;

  b->buf_pos = 0;
  b->buf_len = 0;
  b->initialized = true;
  return ERROR_NONE;
}

static int 
encrypt_partial (struct bitstream *b, void *outp, int to_encrypt)
{
  int encl;
  // Encrypt directly into the output buffer
  if (!EVP_EncryptUpdate (b->ctx, outp, &encl, ZERO_BUF, to_encrypt))
    return ERROR_OPENSSL_AES;

  return ERROR_NONE;
}

int 
bitstream_fill_buffer (struct bitstream *b, void *out, size_t outlen)
{
  int error;
  if (!b->initialized)
    return ERROR_BITSTREAM_UNINITIALIZED;

  uint8_t *dst = (uint8_t *)out;
  size_t total = 0;

  if (b->buf_pos < b->buf_len) {
    size_t avail = b->buf_len - b->buf_pos;
    size_t take = MIN (outlen, avail);
    memcpy (dst, b->buf + b->buf_pos, take);
    b->buf_pos += take;
    total += take;
  }

  while (outlen - total >= BITSTREAM_BUF_SIZE) {
    if ((error = encrypt_partial (b, dst + total, BITSTREAM_BUF_SIZE)))
      return error;
    total += BITSTREAM_BUF_SIZE;
  }

  if (total < outlen) {
    if ((error = encrypt_partial (b, b->buf, BITSTREAM_BUF_SIZE)))
      return error;
    size_t rem = outlen - total;
    memcpy (dst + total, b->buf, rem);
    b->buf_pos = rem;
    b->buf_len = BITSTREAM_BUF_SIZE;
    total += rem;
  }

  assert (total == outlen);
  return ERROR_NONE;
}


int
bitstream_rand_uint64 (struct bitstream *b, uint64_t *out)
{
  if (b->buf_len - b->buf_pos >= 8) {
    *out = load_le64 (b->buf + b->buf_pos);
    b->buf_pos += 8;
    return ERROR_NONE;
  }

  int error;
  uint8_t buf[8];
  if ((error = bitstream_fill_buffer (b, buf, 8)))
    return error;

  *out = load_le64 (buf);
  return ERROR_NONE;
}
