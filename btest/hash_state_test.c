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


#include <stdio.h>
#include <string.h>
#include "mutest.h"

#include <balloon.h>
#include "libballoon/constants.h"
#include "libballoon/errors.h"
#include "libballoon/hash_state.h"

static void
init_options (struct balloon_options *opts)
{
  opts->s_cost = 128;
  opts->t_cost = 3;
  opts->n_threads = 1;
}

void 
mu_test_hash_state_init_free ()
{
  struct hash_state s;
  struct balloon_options opts;
 
  init_options (&opts);

  const unsigned char salt[] = "abcdefghijklabasdfasdfasdfasfcdefghijkl";
  mu_ensure ( !hash_state_init (&s, &opts, salt) );
  hash_state_free (&s);
}

void 
mu_test_hash_state_fill (void) 
{
  struct hash_state s;
  struct balloon_options opts;
  init_options (&opts);
  const unsigned char salt[] = "abcdefghijkabasdfasdfasdfasfcdefghijkll";
  const unsigned char in[] = "ZZZZZZZZZZZZ";
  mu_ensure ( !hash_state_init (&s, &opts, salt) );
  mu_ensure ( !hash_state_fill (&s, salt, in, sizeof (in)) ); 

  hash_state_free (&s);
}

void 
mu_test_hash_state_fill2 (void)
{
  struct balloon_options opts;
  init_options (&opts);

  struct hash_state s1;
  struct hash_state s2;
  struct hash_state s3;
  unsigned char salt[] = "abcdefghijklabasdfasdfasdfasfcdefghijkl";
  unsigned char in[] = "ZZZZZZZZZZZZ";
  mu_ensure ( !hash_state_init (&s1, &opts, salt) );
  mu_ensure ( !hash_state_fill (&s1, salt, in, sizeof (in)) ); 

  salt[0] = '5';
  mu_ensure ( !hash_state_init (&s2, &opts, salt) );
  mu_ensure ( !hash_state_fill (&s2, salt, in, sizeof (in)) ); 


  in[3] = '7';
  mu_ensure ( !hash_state_init (&s3, &opts, salt) );
  mu_ensure ( !hash_state_fill (&s3, salt, in, sizeof (in)) ); 

  hash_state_free (&s1);
  hash_state_free (&s2);
  hash_state_free (&s3);
}

void 
mu_test_hash_state_mix (void) 
{
  struct balloon_options opts;
  init_options (&opts);
  struct hash_state s;
  const unsigned char salt[] = "abcdefghijklabasdfasdfasdfasfcdefghijkl";
  const unsigned char in[] = "ZZZZZZZZZZZZ";
  mu_ensure ( !hash_state_init (&s, &opts, salt) );
  mu_ensure ( !hash_state_fill (&s, salt, in, sizeof (in)) ); 

  for (int i = 0; i < 10; i++)
    mu_ensure ( !hash_state_mix (&s) );

  unsigned char out[32];
  mu_ensure ( !hash_state_extract (&s, out) );
  mu_ensure ( out[0] || out[1] || out[2] || out[3] );
  hash_state_free (&s);
}


void 
mu_test_hash_state_bad_extract (void)
{
  struct balloon_options opts;
  init_options (&opts);
  struct hash_state s;
  const unsigned char salt[] = "abasdfasdfasdfasfcdefghijklssdf";
  const unsigned char in[] = "ZZZZZZZZZZZZ";
  mu_ensure ( !hash_state_init (&s, &opts, salt) );
  mu_ensure ( !hash_state_fill (&s, salt, in, sizeof (in)) ); 

  unsigned char out[32];
  mu_check ( hash_state_extract (&s, out) == ERROR_CANNOT_EXTRACT_BEFORE_MIX );
  hash_state_free (&s);
}

void
mu_test_hash_state_known_vectors (void)
{
  const uint8_t salt[SALT_LEN] = {
    0x10, 0x21, 0x32, 0x43, 0x54, 0x65, 0x76, 0x87,
    0x98, 0xa9, 0xba, 0xcb, 0xdc, 0xed, 0xfe, 0x0f,
    0x01, 0x12, 0x23, 0x34, 0x45, 0x56, 0x67, 0x78,
    0x89, 0x9a, 0xab, 0xbc, 0xcd, 0xde, 0xef, 0xf0
  };
  const uint8_t passwd[] = "balloon-bench-pw";
  const size_t passwd_len = 16;

  /* Power-of-2 s_cost=64 (2048 blocks), t_cost=1 */
  const uint8_t exp_pow2[BLOCK_SIZE] = {
    0xed, 0x82, 0x66, 0xaa, 0xcb, 0xf7, 0x89, 0xaf,
    0x46, 0x7d, 0xae, 0x0e, 0xd4, 0xee, 0xd1, 0xef,
    0x69, 0x9d, 0x95, 0xe8, 0x6f, 0xee, 0x54, 0x11,
    0x05, 0xb9, 0x98, 0xe1, 0x0f, 0x54, 0xcd, 0x90
  };
  /* Non-power-of-2 s_cost=3 (96 blocks), t_cost=2 */
  const uint8_t exp_nonpow2[BLOCK_SIZE] = {
    0xb5, 0xc6, 0xeb, 0x4a, 0x3e, 0xf0, 0x7e, 0xc0,
    0x76, 0xaf, 0xee, 0xcb, 0x62, 0xbb, 0xde, 0xbe,
    0xae, 0xd0, 0x5d, 0x61, 0x93, 0xe4, 0x64, 0x2e,
    0xf9, 0xc8, 0xd0, 0xe4, 0x3b, 0x36, 0x3f, 0x83
  };
  /* Small edge s_cost=1 (32 blocks), t_cost=1 */
  const uint8_t exp_s1[BLOCK_SIZE] = {
    0xb6, 0x95, 0xb1, 0x79, 0x50, 0xd6, 0xf2, 0x36,
    0x40, 0x19, 0x18, 0x43, 0xd4, 0x6b, 0x89, 0xf0,
    0xe9, 0x13, 0x4c, 0xf9, 0x1c, 0x41, 0xc7, 0x6c,
    0x75, 0xb2, 0xac, 0x67, 0x64, 0x8c, 0xa7, 0x49
  };

  struct {
    uint32_t s_cost;
    uint32_t t_cost;
    const uint8_t *expected;
  } vecs[3] = {
    { 64, 1, exp_pow2 },
    {  3, 2, exp_nonpow2 },
    {  1, 1, exp_s1 }
  };

  for (size_t k = 0; k < 3; k++) {
    struct balloon_options opts = {
      .s_cost = vecs[k].s_cost,
      .t_cost = vecs[k].t_cost,
      .n_threads = 1
    };
    struct hash_state s;
    uint8_t out[BLOCK_SIZE];
    mu_ensure (!hash_state_init (&s, &opts, salt));
    mu_ensure (!hash_state_fill (&s, salt, passwd, passwd_len));
    for (uint32_t t = 0; t < opts.t_cost; t++)
      mu_ensure (!hash_state_mix (&s));
    mu_ensure (!hash_state_extract (&s, out));
    mu_check (memcmp (out, vecs[k].expected, BLOCK_SIZE) == 0);
    mu_ensure (!hash_state_free (&s));
  }
}

