// Copyright 2026 The Wuffs Authors.
//
// Licensed under the Apache License, Version 2.0 <LICENSE-APACHE or
// https://www.apache.org/licenses/LICENSE-2.0> or the MIT license
// <LICENSE-MIT or https://opensource.org/licenses/MIT>, at your
// option. This file may not be copied, modified, or distributed
// except according to those terms.
//
// SPDX-License-Identifier: Apache-2.0 OR MIT

// This program tests the packages in example/media, base.video_frame and
// base.audio_frame. It needs no input, no device, no clock and no threads. It
// prints "PASS" and returns zero if everything is fine.
//
// The packages have to be generated first:
//
//   wuffs gen base example/media/...
//   wuffs test -skipgen example/media/player
//
// The second command does little more than this:
//
//   cc -Wall -std=c99 test/c/example/media/player.c && ./a.out
//
// It is a good idea to repeat that with -fsanitize=address,undefined. Packets
// and work buffers are never longer than they have to be, so that the first
// byte after them is out of bounds.

#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WUFFS_IMPLEMENTATION
#define WUFFS_CONFIG__MODULES
#define WUFFS_CONFIG__MODULE__BASE
#define WUFFS_CONFIG__MODULE__DELTASESSION
#define WUFFS_CONFIG__MODULE__DELTAVIDEO
#define WUFFS_CONFIG__MODULE__PAINTSESSION
#define WUFFS_CONFIG__MODULE__PAINTVIDEO
#define WUFFS_CONFIG__MODULE__PLAYER
#define WUFFS_CONFIG__MODULE__TOYAUDIO

// These are the packages' own files instead of the release, which does not have
// to contain any examples. They include the files of the packages that they
// use.
#include "../../../../gen/c/wuffs-example-media-deltasession.c"
#include "../../../../gen/c/wuffs-example-media-paintsession.c"
#include "../../../../gen/c/wuffs-example-media-toyaudio.c"

// ---------------- Helpers

static const char* test_name = "";
static int num_failures = 0;

static void  //
fail(int line, const char* message) {
  printf("%s: line %d: %s\n", test_name, line, message);
  num_failures++;
}

static void  //
check_status(int line, wuffs_base__status got, const char* want) {
  // Equal statuses are equal pointers.
  if (got.repr != want) {
    printf("%s: line %d: got \"%s\", want \"%s\"\n", test_name, line,
           got.repr ? got.repr : "ok", want ? want : "ok");
    num_failures++;
  }
}

static void  //
check_text(int line, const char* got, const char* want) {
  if (strcmp(got, want) != 0) {
    printf("%s: line %d:\n    got  %s\n    want %s\n", test_name, line, got,
           want);
    num_failures++;
  }
}

#define CHECK(condition)                       \
  do {                                         \
    if (!(condition)) {                        \
      fail(__LINE__, "not true: " #condition); \
    }                                          \
  } while (0)

#define CHECK_STATUS(got, want) check_status(__LINE__, got, want)
#define CHECK_TEXT(got, want) check_text(__LINE__, got, want)

// BYTES makes two arguments, a pointer and a length, from a string literal.
#define BYTES(s) (s), (sizeof(s) - 1)

static void*  //
must_alloc(size_t len) {
  void* p = malloc(len ? len : 1);
  if (!p) {
    printf("%s: out of memory\n", test_name);
    exit(1);
  }
  return p;
}

// A trace says in words what has happened.
typedef struct {
  size_t len;
  char text[4000];
} trace;

static void  //
trace_add(trace* t, const char* format, ...) {
  size_t room = sizeof(t->text) - t->len;
  va_list args;
  va_start(args, format);
  int n = vsnprintf(t->text + t->len, room, format, args);
  va_end(args);
  if ((n < 0) || (((size_t)n) >= room)) {
    printf("%s: the trace is too long\n", test_name);
    exit(1);
  }
  t->len += (size_t)n;
}

typedef struct {
  uint8_t* ptr;
  size_t len;
} buffer;

static void  //
buffer_free(buffer* b) {
  if (b->ptr) {
    // Whoever still reads this gets wrong results.
    memset(b->ptr, 0x5A, b->len);
    free(b->ptr);
  }
  b->ptr = NULL;
  b->len = 0;
}

// buffer_grow moves the contents to a new place. The new bytes are arbitrary.
static void  //
buffer_grow(buffer* b, uint64_t len) {
  if ((len < b->len) || (len > 0x1000000)) {
    printf("%s: bad buffer length\n", test_name);
    exit(1);
  }
  buffer ret;
  ret.len = (size_t)len;
  ret.ptr = (uint8_t*)must_alloc(ret.len);
  memset(ret.ptr, 0xA5, ret.len);
  if (b->len > 0) {
    memcpy(ret.ptr, b->ptr, b->len);
  }
  buffer_free(b);
  *b = ret;
}

static wuffs_base__slice_u8  //
buffer_slice(const buffer* b) {
  return wuffs_base__make_slice_u8(b->ptr, b->len);
}

static bool  //
can_grow(const buffer* b, wuffs_base__range_ii_u64 r) {
  return (b->len < r.min_incl) && (r.min_incl <= r.max_incl) &&
         (r.min_incl <= 0x1000000);
}

static wuffs_base__slice_u8  //
make_config(const char* ptr, size_t len) {
  return wuffs_base__make_slice_u8((uint8_t*)ptr, len);
}

// ---------------- Frames

static wuffs_base__video_frame  //
make_video_frame(uint32_t pixfmt,
                 uint32_t pixsub,
                 uint32_t width,
                 uint32_t height,
                 uint64_t offset,
                 uint32_t stride) {
  // It does not matter here that all planes are in the same place.
  wuffs_base__video_frame f = wuffs_base__empty_video_frame();
  wuffs_base__video_frame__set(&f, 1, 0, pixfmt, pixsub, width, height, 0);
  for (uint32_t p = 0; p < 4; p++) {
    wuffs_base__video_frame__set_plane(&f, p, offset, stride);
  }
  return f;
}

// check_plane checks a plane's size, whose width is in bytes. It also checks
// that a work buffer that ends with the last row's last sample is long enough
// and that one byte less is not.
static void  //
check_plane(int line,
            const wuffs_base__video_frame* f,
            uint32_t p,
            size_t width,
            size_t height) {
  static uint8_t memory[1000];
  size_t offset = (size_t)(f->offsets[p]);
  size_t stride = (size_t)(f->strides[p]);
  size_t len = offset + ((height - 1) * stride) + width;

  wuffs_base__table_u8 tab = wuffs_base__video_frame__plane(
      f, p, wuffs_base__make_slice_u8(memory, len));
  if ((tab.ptr != (memory + offset)) || (tab.width != width) ||
      (tab.height != height) || (tab.stride != stride)) {
    fail(line, "wrong plane");
  }

  tab = wuffs_base__video_frame__plane(
      f, p, wuffs_base__make_slice_u8(memory, len - 1));
  if ((tab.width != 0) || (tab.height != 0)) {
    fail(line, "the plane is out of bounds");
  }
}

#define CHECK_PLANE(f, p, width, height) \
  check_plane(__LINE__, f, p, width, height)

#define CHECK_NO_PLANE(f, p)                                      \
  do {                                                            \
    static uint8_t memory[1000];                                  \
    wuffs_base__table_u8 tab = wuffs_base__video_frame__plane(    \
        f, p, wuffs_base__make_slice_u8(memory, sizeof(memory))); \
    CHECK((tab.width == 0) && (tab.height == 0));                 \
  } while (0)

static void  //
test_planes(void) {
  const uint32_t planar_10_bit = 0x40020999;
  const uint32_t planar_12_bit = 0x40020AAA;
  const uint32_t planar_16_bit = 0x40020BBB;
  wuffs_base__video_frame f;

  f = make_video_frame(WUFFS_BASE__PIXEL_FORMAT__Y,
                       WUFFS_BASE__PIXEL_SUBSAMPLING__NONE, 5, 3, 10, 7);
  CHECK_PLANE(&f, 0, 5, 3);
  CHECK_NO_PLANE(&f, 1);

  // Odd sizes are rounded up.
  f = make_video_frame(WUFFS_BASE__PIXEL_FORMAT__YCBCR,
                       WUFFS_BASE__PIXEL_SUBSAMPLING__420, 5, 3, 1, 8);
  CHECK_PLANE(&f, 0, 5, 3);
  CHECK_PLANE(&f, 1, 3, 2);
  CHECK_PLANE(&f, 2, 3, 2);
  CHECK_NO_PLANE(&f, 3);
  CHECK_NO_PLANE(&f, 4);

  static const struct {
    uint32_t pixsub;
    size_t width;
    size_t height;
  } chroma[] = {
      {WUFFS_BASE__PIXEL_SUBSAMPLING__444, 5, 3},
      {WUFFS_BASE__PIXEL_SUBSAMPLING__440, 5, 2},
      {WUFFS_BASE__PIXEL_SUBSAMPLING__422, 3, 3},
      {WUFFS_BASE__PIXEL_SUBSAMPLING__420, 3, 2},
      {WUFFS_BASE__PIXEL_SUBSAMPLING__411, 2, 3},
      {WUFFS_BASE__PIXEL_SUBSAMPLING__410, 2, 2},
  };
  for (size_t i = 0; i < (sizeof(chroma) / sizeof(chroma[0])); i++) {
    f = make_video_frame(WUFFS_BASE__PIXEL_FORMAT__YCBCR, chroma[i].pixsub, 5,
                         3, 0, 5);
    CHECK_PLANE(&f, 1, chroma[i].width, chroma[i].height);
    // Every sample of more than 8 bits takes two bytes.
    f = make_video_frame(planar_10_bit, chroma[i].pixsub, 5, 3, 0, 10);
    CHECK_PLANE(&f, 0, 10, 3);
    CHECK_PLANE(&f, 2, 2 * chroma[i].width, chroma[i].height);
  }
  f = make_video_frame(planar_12_bit, WUFFS_BASE__PIXEL_SUBSAMPLING__444, 5, 3,
                       0, 10);
  CHECK_PLANE(&f, 0, 10, 3);
  f = make_video_frame(planar_16_bit, WUFFS_BASE__PIXEL_SUBSAMPLING__444, 5, 3,
                       0, 10);
  CHECK_PLANE(&f, 0, 10, 3);

  f = make_video_frame(WUFFS_BASE__PIXEL_FORMAT__BGRA_NONPREMUL,
                       WUFFS_BASE__PIXEL_SUBSAMPLING__NONE, 5, 3, 0, 20);
  CHECK_PLANE(&f, 0, 20, 3);

  // The stride is too small, even if there is only one row.
  f = make_video_frame(WUFFS_BASE__PIXEL_FORMAT__Y,
                       WUFFS_BASE__PIXEL_SUBSAMPLING__NONE, 5, 1, 0, 4);
  CHECK_NO_PLANE(&f, 0);

  // There is nowhere to put a palette.
  f = make_video_frame(WUFFS_BASE__PIXEL_FORMAT__INDEXED__BGRA_NONPREMUL,
                       WUFFS_BASE__PIXEL_SUBSAMPLING__NONE, 5, 3, 0, 5);
  CHECK_NO_PLANE(&f, 0);

  f = make_video_frame(WUFFS_BASE__PIXEL_FORMAT__Y,
                       WUFFS_BASE__PIXEL_SUBSAMPLING__NONE, 0, 3, 0, 5);
  CHECK_NO_PLANE(&f, 0);

  // Large numbers do not wrap around.
  f = make_video_frame(WUFFS_BASE__PIXEL_FORMAT__Y,
                       WUFFS_BASE__PIXEL_SUBSAMPLING__NONE, 5, 3, UINT64_MAX,
                       5);
  CHECK_NO_PLANE(&f, 0);
  f = make_video_frame(WUFFS_BASE__PIXEL_FORMAT__Y,
                       WUFFS_BASE__PIXEL_SUBSAMPLING__NONE, 0xFFFFFF, 0xFFFFFF,
                       0, 0xFFFFFFFF);
  CHECK_NO_PLANE(&f, 0);
}

static void  //
test_video_frame_defaults(void) {
  wuffs_base__video_frame f = wuffs_base__empty_video_frame();
  CHECK(sizeof(f) == 104);
  CHECK(offsetof(wuffs_base__video_frame, layer) == 96);
  CHECK(offsetof(wuffs_base__video_frame, reserved) == 100);
  CHECK((f.layer == 0) && (f.reserved == 0));
  wuffs_base__video_frame__set_layer(&f, UINT32_MAX);
  CHECK(wuffs_base__video_frame__layer(&f) == UINT32_MAX);
  CHECK(wuffs_base__video_frame__pixel_aspect_ratio_numerator(&f) == 1);
  CHECK(wuffs_base__video_frame__pixel_aspect_ratio_denominator(&f) == 1);

  wuffs_base__video_frame__set_pixel_aspect_ratio(&f, 16, 11);
  CHECK(wuffs_base__video_frame__pixel_aspect_ratio_numerator(&f) == 16);
  CHECK(wuffs_base__video_frame__pixel_aspect_ratio_denominator(&f) == 11);
  wuffs_base__video_frame__set_pixel_aspect_ratio(&f, 16, 0);
  CHECK(wuffs_base__video_frame__pixel_aspect_ratio_numerator(&f) == 1);
  CHECK(wuffs_base__video_frame__pixel_aspect_ratio_denominator(&f) == 1);

  // Nothing is left of the previous picture.
  wuffs_base__video_frame__set_pixel_aspect_ratio(&f, 16, 11);
  wuffs_base__video_frame__set_cell(&f, 7);
  wuffs_base__video_frame__set_cicp(&f, 0x01010101);
  wuffs_base__video_frame__set_plane(&f, 0, 100, 100);
  wuffs_base__video_frame__set(&f, 9, 2, WUFFS_BASE__PIXEL_FORMAT__Y,
                               WUFFS_BASE__PIXEL_SUBSAMPLING__NONE, 5, 3, 0);
  CHECK(wuffs_base__video_frame__tag(&f) == 9);
  CHECK(wuffs_base__video_frame__frame_index(&f) == 2);
  CHECK(wuffs_base__video_frame__layer(&f) == 0);
  CHECK(f.reserved == 0);
  CHECK(wuffs_base__video_frame__cell(&f) == 0);
  CHECK(wuffs_base__video_frame__cicp(&f) ==
        WUFFS_BASE__VIDEO_FRAME_CICP__UNSPECIFIED);
  CHECK(wuffs_base__video_frame__pixel_aspect_ratio_numerator(&f) == 1);
  CHECK_NO_PLANE(&f, 0);
}

static void  //
test_audio_frame(void) {
  static uint8_t memory[40];
  wuffs_base__audio_frame f = wuffs_base__empty_audio_frame();

  // Four samples for each of two channels take 32 bytes.
  wuffs_base__audio_frame__set(&f, 1, 0, 48000, 2, 0x3, 16, 4, 8, 0);
  CHECK(wuffs_base__audio_frame__channel_mask(&f) == 0x3);
  wuffs_base__slice_u8 s = wuffs_base__audio_frame__samples(
      &f, wuffs_base__make_slice_u8(memory, 40));
  CHECK((s.ptr == (memory + 8)) && (s.len == 32));
  s = wuffs_base__audio_frame__samples(&f,
                                       wuffs_base__make_slice_u8(memory, 39));
  CHECK(s.len == 0);

  wuffs_base__audio_frame__set_num_priming_samples(&f, 3);
  CHECK(wuffs_base__audio_frame__num_priming_samples(&f) == 3);
  wuffs_base__audio_frame__set_num_priming_samples(&f, 5);
  CHECK(wuffs_base__audio_frame__num_priming_samples(&f) == 4);

  // A mask for three channels says nothing about two.
  wuffs_base__audio_frame__set(&f, 1, 0, 48000, 2, 0x7, 16, 4, 8, 0);
  CHECK(wuffs_base__audio_frame__channel_mask(&f) == 0);
  CHECK(wuffs_base__audio_frame__num_channels(&f) == 2);
  CHECK(wuffs_base__audio_frame__num_priming_samples(&f) == 0);

  wuffs_base__audio_frame__set(&f, 1, 0, 48000, 2, 0x3, 16, 4, UINT64_MAX, 0);
  s = wuffs_base__audio_frame__samples(&f,
                                       wuffs_base__make_slice_u8(memory, 40));
  CHECK(s.len == 0);
}

// ---------------- A small program for any base.video_decoder

typedef struct {
  wuffs_base__video_decoder* dec;
  size_t sizeof_dec;
  buffer workbuf;

  // If the bit number i is set then nobody runs the job number i.
  uint32_t jobs_left_out;
  uint32_t num_batches;
  uint32_t num_copies;

  // Return the new mask once at least one held cell has no readers left.
  uint64_t (*wait_for_release)(uint64_t held);

  trace t;
} video_player;

static void  //
open_deltavideo(video_player* v) {
  memset(v, 0, sizeof(*v));
  v->dec = wuffs_deltavideo__decoder__alloc_as__wuffs_base__video_decoder();
  v->sizeof_dec = sizeof__wuffs_deltavideo__decoder();
  if (!v->dec) {
    exit(1);
  }
  CHECK_STATUS(wuffs_base__video_decoder__configure(
                   v->dec, wuffs_base__empty_slice_u8()),
               NULL);
}

static void  //
open_paintvideo(video_player* v) {
  memset(v, 0, sizeof(*v));
  v->dec = wuffs_paintvideo__decoder__alloc_as__wuffs_base__video_decoder();
  v->sizeof_dec = sizeof__wuffs_paintvideo__decoder();
  if (!v->dec) {
    exit(1);
  }
  CHECK_STATUS(wuffs_base__video_decoder__configure(
                   v->dec, wuffs_base__empty_slice_u8()),
               NULL);
}

static void  //
close_video(video_player* v) {
  free(v->dec);
  buffer_free(&v->workbuf);
}

// picture_value returns the number that a deltavideo or paintvideo picture was
// made from, or -1 if any of its samples is wrong.
static int  //
picture_value(const wuffs_base__video_frame* f, wuffs_base__slice_u8 memory) {
  bool is_paint = f->pixfmt != WUFFS_BASE__PIXEL_FORMAT__Y;
  size_t bytes_per_sample =
      (is_paint && (f->pixfmt != WUFFS_BASE__PIXEL_FORMAT__YCBCR)) ? 2 : 1;
  int ret = -1;

  for (uint32_t p = 0; p < (is_paint ? 3u : 1u); p++) {
    size_t width = p ? ((f->width + 1) / 2) : f->width;
    size_t height = p ? ((f->height + 1) / 2) : f->height;
    wuffs_base__table_u8 tab = wuffs_base__video_frame__plane(f, p, memory);
    if ((width == 0) || (tab.width != (width * bytes_per_sample)) ||
        (tab.height != height)) {
      return -1;
    }
    if (p == 0) {
      ret = tab.ptr[0];
    }
    for (size_t y = 0; y < height; y++) {
      uint8_t low = (uint8_t)(is_paint ? (((size_t)ret) + p + y) : (size_t)ret);
      for (size_t x = 0; x < width; x++) {
        const uint8_t* s = tab.ptr + (y * tab.stride) + (x * bytes_per_sample);
        if ((s[0] != low) ||
            ((bytes_per_sample == 2) && (s[1] != (uint8_t)(p + 1)))) {
          return -1;
        }
      }
    }
  }
  return ret;
}

// run_jobs does what a thread pool would do, but one job after another and in
// reverse order. This one worker copies once, on taking its first job.
static void  //
require_job_success(wuffs_base__status status) {
  // These examples run jobs synchronously. In a threaded host, stop
  // dispatching and join all workers before abandoning the packet.
  if (status.repr) {
    check_status(__LINE__, status, NULL);
    exit(1);
  }
}

static void  //
run_jobs(video_player* v) {
  uint32_t n = wuffs_base__parallel_worker__num_jobs(
      (const wuffs_base__parallel_worker*)v->dec);
  CHECK(n > 0);
  v->num_batches++;
  void* copy = NULL;
  for (uint32_t i = n; i > 0; i--) {
    if ((i <= 32) && (((v->jobs_left_out >> (i - 1)) & 1) != 0)) {
      continue;
    }
    if (!copy) {
      copy = must_alloc(v->sizeof_dec);
      memcpy(copy, v->dec, v->sizeof_dec);
      v->num_copies++;
    }
    require_job_success(wuffs_base__parallel_worker__run_job(
        (wuffs_base__parallel_worker*)copy, i - 1, buffer_slice(&v->workbuf)));
  }
  free(copy);
}

static wuffs_base__status  //
decode_once(video_player* v,
            wuffs_base__io_buffer* src,
            uint64_t tag,
            wuffs_base__slice_u8 workbuf) {
  return wuffs_base__video_decoder__decode_video_frame(v->dec, src, tag,
                                                       workbuf);
}

// decode_packet decodes what is left of a packet. After a call to drain, it
// also gets the remaining frames.
static void  //
decode_packet(video_player* v, wuffs_base__io_buffer* src, uint64_t tag) {
  for (int i = 0; i < 1000; i++) {
    const char* z = decode_once(v, src, tag, buffer_slice(&v->workbuf)).repr;

    if (z == NULL) {
      wuffs_base__video_frame f =
          wuffs_base__video_decoder__video_frame(v->dec);
      trace_add(&v->t, "%" PRIu64 ".%" PRIu32 "=%d%s ", f.tag, f.frame_index,
                picture_value(&f, buffer_slice(&v->workbuf)),
                (f.flags & WUFFS_BASE__VIDEO_FRAME_FLAGS__DEGRADED) ? "*" : "");

    } else if (z == wuffs_base__note__no_frame_yet) {
      // Go on.

    } else if (z == wuffs_base__note__bad_data_skipped) {
      trace_add(&v->t, "bad ");

    } else if (z == wuffs_base__note__end_of_packet) {
      CHECK(src->meta.ri == src->meta.wi);
      return;

    } else if (z == wuffs_base__note__end_of_data) {
      trace_add(&v->t, "end ");
      return;

    } else if ((z == wuffs_base__suspension__short_workbuf) ||
               (z == wuffs_base__suspension__too_many_held_frames)) {
      wuffs_base__range_ii_u64 r =
          wuffs_base__video_decoder__workbuf_len(v->dec);
      if (can_grow(&v->workbuf, r)) {
        // This example has no concurrent readers. Otherwise retain the old
        // allocation until all readers of that allocation have finished.
        buffer_grow(&v->workbuf, r.min_incl);
      } else if ((z == wuffs_base__suspension__too_many_held_frames) &&
                 v->wait_for_release) {
        uint64_t held = wuffs_base__video_decoder__get_quirk_u64(
            v->dec, WUFFS_BASE__QUIRK_HELD_FRAMES);
        uint64_t remaining = v->wait_for_release(held);
        if ((held == remaining) || (remaining & ~held)) {
          fail(__LINE__, "expected a release");
          return;
        }
        CHECK_STATUS(wuffs_base__video_decoder__set_quirk_u64(
                         v->dec, WUFFS_BASE__QUIRK_HELD_FRAMES, remaining),
                     NULL);
      } else {
        fail(__LINE__, "no memory or no release");
        return;
      }

    } else if (z == wuffs_base__suspension__pending_jobs) {
      run_jobs(v);

    } else {
      // This is an error, or something that this program does not know. Trying
      // again could go on forever.
      trace_add(&v->t, "%s ", z);
      return;
    }
  }
  fail(__LINE__, "there is no end");
}

// run decodes a packet and then destroys it.
static void  //
run(video_player* v, const char* ptr, size_t len, uint64_t tag) {
  buffer packet = {NULL, 0};
  buffer_grow(&packet, len);
  if (len > 0) {
    memcpy(packet.ptr, ptr, len);
  }
  wuffs_base__io_buffer src =
      wuffs_base__ptr_u8__reader(packet.ptr, packet.len, true);
  decode_packet(v, &src, tag);
  buffer_free(&packet);
}

static void  //
run_drain(video_player* v, uint64_t tag) {
  wuffs_base__video_decoder__drain(v->dec);
  run(v, NULL, 0, tag);
}

// ---------------- Decoding

static void  //
test_reordered_frames(void) {
  video_player v;
  open_deltavideo(&v);
  run(&v, BYTES("I\x02\x02\x0A"), 1);
  CHECK_TEXT(v.t.text, "");
  run(&v, BYTES("P\x05"), 2);
  CHECK_TEXT(v.t.text, "1.0=10 ");
  run(&v, BYTES("B\x01"), 3);
  run(&v, BYTES("B\x02"), 4);
  CHECK_TEXT(v.t.text, "1.0=10 3.0=13 4.0=14 ");
  run_drain(&v, 4);
  CHECK_TEXT(v.t.text, "1.0=10 3.0=13 4.0=14 2.0=15 end ");
  close_video(&v);
}

static void  //
test_packed_order(void) {
  video_player v;
  open_deltavideo(&v);
  run(&v, BYTES("I\x01\x01\x0A"), 1);
  run(&v,
      BYTES("P\x06"
            "B\x01"
            "B\x02"),
      2);
  run_drain(&v, 2);
  CHECK_TEXT(v.t.text, "1.0=10 2.0=14 2.1=15 2.2=16 end ");

  // An empty read is still draining. The late B picture would have to
  // precede the P picture already shown. The next P can use that reference.
  run(&v, NULL, 0, 2);
  run(&v, BYTES("B\x03"), 3);
  run(&v, BYTES("P\x01"), 4);
  run_drain(&v, 4);
  CHECK_TEXT(v.t.text, "1.0=10 2.0=14 2.1=15 2.2=16 end end bad 4.0=17 end ");
  close_video(&v);
}

static void  //
test_reorder_limit(void) {
  video_player v;
  open_deltavideo(&v);
  run(&v, BYTES("I\x02\x02\x0A"), 1);
  run(&v, BYTES("P\x05"), 2);
  for (uint64_t i = 3; i <= 129; i++) {
    run(&v, BYTES("B\x01"), i);
    CHECK(wuffs_base__video_decoder__video_frame(v.dec).tag == i);
  }
  CHECK(!strstr(v.t.text, " 2.0=15 "));

  // The decoder counts packets, not tags, calls or units. A packet with two
  // B pictures and a non-consecutive tag still has room for both pictures.
  run(&v, NULL, 0, 130);
  run(&v,
      BYTES("B\x01"
            "B\x02"),
      301);
  CHECK(strstr(v.t.text, " 301.0=13 301.1=14 2.0=15 ") != NULL);

  // Further B pictures arrived too late. Keep the references for the next P.
  v.t.len = 0;
  run(&v, BYTES("B\x01"), 302);
  run(&v, BYTES("P\x01"), 303);
  CHECK_TEXT(v.t.text, "bad ");
  run_drain(&v, 303);
  CHECK_TEXT(v.t.text, "bad 303.0=16 end ");
  close_video(&v);
}

static void  //
test_several_frames_from_one_packet(void) {
  video_player v;
  open_deltavideo(&v);
  run(&v,
      BYTES("I\x01\x01\x07"
            "S"),
      1);
  // The same bytes again are another packet.
  run(&v,
      BYTES("I\x01\x01\x07"
            "S"),
      2);
  // This packet shows a picture that came with an earlier one.
  run(&v, BYTES("S"), 3);
  run_drain(&v, 3);
  CHECK_TEXT(v.t.text, "1.0=7 1.1=7 2.0=7 2.1=7 3.0=7 end ");
  close_video(&v);
}

// Where the packets are in a source makes no difference, and neither does
// moving or overwriting them while frames are held back.
static void  //
test_reader_positions(void) {
  static const struct {
    const char* ptr;
    size_t len;
  } packets[] = {
      {BYTES("I\x02\x02\x0A")},
      {BYTES("P\x05")},
      {BYTES("B\x01")},
      {BYTES("B\x02")},
  };
  video_player v;
  open_deltavideo(&v);

  uint8_t data[8];
  memset(data, 'S', sizeof(data));
  wuffs_base__io_buffer src = wuffs_base__ptr_u8__writer(data, sizeof(data));
  src.meta.wi = 3;
  src.meta.ri = 3;
  src.meta.pos = UINT64_MAX - 4;

  for (size_t i = 0; i < 4; i++) {
    memcpy(data + src.meta.wi, packets[i].ptr, packets[i].len);
    src.meta.wi += packets[i].len;
    decode_packet(&v, &src, i + 1);
    // The third packet comes right after the second one. The other packets
    // start at the front again.
    if (i != 1) {
      wuffs_base__io_buffer__compact(&src);
      memset(data, 'S', sizeof(data));
    }
  }
  wuffs_base__video_decoder__drain(v.dec);
  decode_packet(&v, &src, 4);
  CHECK_TEXT(v.t.text, "1.0=10 3.0=13 4.0=14 2.0=15 end ");
  close_video(&v);
}

// suspend_after_last_byte leaves the decoder with a picture whose bytes are all
// used up, but that does not fit in the work buffer.
static void  //
suspend_after_last_byte(video_player* v) {
  open_deltavideo(v);
  uint8_t data[4] = {'I', 2, 2, 10};
  wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(data, 4, true);
  CHECK_STATUS(decode_once(v, &src, 1, wuffs_base__empty_slice_u8()),
               wuffs_base__suspension__short_workbuf);
  CHECK(src.meta.ri == 4);
  CHECK(wuffs_base__video_decoder__workbuf_len(v->dec).min_incl == 38);
  memset(data, 0, sizeof(data));
}

static void  //
test_suspend_and_grow(void) {
  video_player v;
  suspend_after_last_byte(&v);
  buffer_grow(&v.workbuf, 38);
  run(&v, NULL, 0, 1);
  run_drain(&v, 1);
  CHECK_TEXT(v.t.text, "1.0=10 end ");
  close_video(&v);
}

static void  //
test_suspend_and_restart(void) {
  video_player v;
  suspend_after_last_byte(&v);
  wuffs_base__video_decoder__restart(v.dec);
  // The source, the tag, the size and the work buffer are all different.
  run(&v,
      BYTES("I\x01\x01\x09"
            "S"),
      77);
  CHECK(v.workbuf.len == 20);
  run_drain(&v, 77);
  CHECK_TEXT(v.t.text, "77.0=9 77.1=9 end ");
  close_video(&v);
}

static void  //
test_delayed_before_growth(void) {
  video_player v;
  open_deltavideo(&v);
  run(&v, BYTES("I\x01\x01\x07"), 1);
  run(&v, BYTES("P\x02"), 2);
  uint8_t bytes[] = {'I', 9, 7, 10};
  wuffs_base__io_buffer src =
      wuffs_base__ptr_u8__reader(bytes, sizeof(bytes), true);
  wuffs_base__slice_u8 work = buffer_slice(&v.workbuf);
  CHECK_STATUS(decode_once(&v, &src, 3, work), NULL);
  wuffs_base__video_frame f = wuffs_base__video_decoder__video_frame(v.dec);
  CHECK((f.tag == 2) && (picture_value(&f, work) == 9));
  CHECK_STATUS(decode_once(&v, &src, 3, work),
               wuffs_base__suspension__short_workbuf);
  CHECK(wuffs_base__video_decoder__workbuf_len(v.dec).min_incl > work.len);
  wuffs_base__video_decoder__restart(v.dec);
  run(&v, BYTES("I\x01\x01\x05"), 4);
  CHECK(v.workbuf.len == work.len);
  run_drain(&v, 4);
  CHECK_TEXT(v.t.text, "1.0=7 4.0=5 end ");
  close_video(&v);
}

static void  //
test_suspend_and_do_nothing(void) {
  video_player v;
  suspend_after_last_byte(&v);
  wuffs_base__io_buffer nothing = wuffs_base__empty_io_buffer();
  CHECK_STATUS(decode_once(&v, &nothing, 1, wuffs_base__empty_slice_u8()),
               wuffs_base__error__bad_workbuf_length);

  // Errors are final, even with a restart.
  buffer_grow(&v.workbuf, 38);
  wuffs_base__video_decoder__restart(v.dec);
  CHECK_STATUS(decode_once(&v, &nothing, 1, buffer_slice(&v.workbuf)),
               wuffs_base__error__disabled_by_previous_error);
  // Asking is still possible.
  CHECK(wuffs_base__video_decoder__workbuf_len(v.dec).min_incl == 38);
  close_video(&v);
}

static void  //
test_tags(void) {
  uint8_t data[5] = {'I', 1, 1, 7, 'S'};
  wuffs_base__io_buffer nothing = wuffs_base__empty_io_buffer();

  // The last byte is not consumed yet, so the packet is still open.
  for (int i = 0; i < 3; i++) {
    video_player v;
    open_deltavideo(&v);
    buffer_grow(&v.workbuf, 20);
    wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(data, 5, true);
    CHECK_STATUS(decode_once(&v, &src, 5, buffer_slice(&v.workbuf)),
                 wuffs_base__note__no_frame_yet);
    CHECK(src.meta.ri == 4);

    if (i == 0) {
      CHECK_STATUS(decode_once(&v, &src, 6, buffer_slice(&v.workbuf)),
                   wuffs_base__error__bad_call_sequence);
    } else if (i == 1) {
      // It makes no difference that there are no bytes.
      CHECK_STATUS(decode_once(&v, &nothing, 6, buffer_slice(&v.workbuf)),
                   wuffs_base__error__bad_call_sequence);
    } else {
      // The caller may drop the rest of a packet. After that, there is no open
      // packet and any tag is fine.
      CHECK_STATUS(decode_once(&v, &nothing, 5, buffer_slice(&v.workbuf)),
                   wuffs_base__note__end_of_packet);
      CHECK_STATUS(decode_once(&v, &nothing, 6, buffer_slice(&v.workbuf)),
                   wuffs_base__note__end_of_packet);
      run_drain(&v, 6);
      CHECK_TEXT(v.t.text, "5.0=7 end ");
    }
    close_video(&v);
  }
}

static void  //
test_configure(void) {
  uint8_t data[5] = {'I', 1, 1, 7, 'S'};
  video_player v;
  open_deltavideo(&v);
  buffer_grow(&v.workbuf, 20);
  wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(data, 5, true);
  CHECK_STATUS(decode_once(&v, &src, 1, buffer_slice(&v.workbuf)),
               wuffs_base__note__no_frame_yet);

  // This is not possible in the middle of a packet, but it does no harm.
  CHECK_STATUS(
      wuffs_base__video_decoder__configure(v.dec, wuffs_base__empty_slice_u8()),
      wuffs_base__error__bad_call_sequence);
  decode_packet(&v, &src, 1);
  CHECK_TEXT(v.t.text, "1.0=7 1.1=7 ");

  // Between packets, it forgets the references, but not what is held back.
  run(&v, BYTES("P\x01"), 2);
  CHECK_STATUS(
      wuffs_base__video_decoder__configure(v.dec, wuffs_base__empty_slice_u8()),
      NULL);
  run(&v, BYTES("P\x01"), 3);
  run_drain(&v, 3);
  CHECK_TEXT(v.t.text, "1.0=7 1.1=7 2.0=8 end ");
  close_video(&v);
}

static void  //
test_drain(void) {
  video_player v;
  open_deltavideo(&v);
  wuffs_base__io_buffer nothing = wuffs_base__empty_io_buffer();

  // Without a call to drain, there is only the end of a packet.
  CHECK_STATUS(decode_once(&v, &nothing, 1, buffer_slice(&v.workbuf)),
               wuffs_base__note__end_of_packet);
  for (int i = 0; i < 3; i++) {
    wuffs_base__video_decoder__drain(v.dec);
    for (int j = 0; j < 3; j++) {
      CHECK_STATUS(decode_once(&v, &nothing, 1, buffer_slice(&v.workbuf)),
                   wuffs_base__note__end_of_data);
    }
  }

  // In the middle of a packet, the rest of the packet comes first.
  uint8_t data[6] = {'I', 1, 1, 7, 'P', 1};
  buffer_grow(&v.workbuf, 20);
  wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(data, 6, true);
  CHECK_STATUS(decode_once(&v, &src, 1, buffer_slice(&v.workbuf)),
               wuffs_base__note__no_frame_yet);
  wuffs_base__video_decoder__drain(v.dec);
  decode_packet(&v, &src, 1);
  CHECK_TEXT(v.t.text, "1.0=7 1.1=8 end ");

  // Draining is not a restart. The references are still there.
  run(&v, BYTES("P\x01"), 2);
  run_drain(&v, 2);
  CHECK_TEXT(v.t.text, "1.0=7 1.1=8 end 2.0=9 end ");
  close_video(&v);
}

static void  //
test_drain_after_suspend(void) {
  for (int bad_tag = 0; bad_tag <= 1; bad_tag++) {
    video_player v;
    open_deltavideo(&v);
    run(&v, BYTES("I\x01\x01\x07"), 1);
    uint8_t bytes[] = {'P', 1};
    wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(bytes, 2, true);
    CHECK_STATUS(decode_once(&v, &src, 2, wuffs_base__empty_slice_u8()),
                 wuffs_base__suspension__short_workbuf);
    CHECK(src.meta.ri == 0);
    wuffs_base__video_decoder__drain(v.dec);
    wuffs_base__slice_u8 work = buffer_slice(&v.workbuf);
    CHECK_STATUS(decode_once(&v, &src, 2, work), NULL);
    CHECK(wuffs_base__video_decoder__video_frame(v.dec).tag == 1);
    CHECK_STATUS(decode_once(&v, &src, 2, work),
                 wuffs_base__note__no_frame_yet);
    CHECK_STATUS(decode_once(&v, &src, 2, work), NULL);
    CHECK(wuffs_base__video_decoder__video_frame(v.dec).tag == 2);
    CHECK_STATUS(decode_once(&v, &src, 2 + bad_tag, work),
                 bad_tag ? wuffs_base__error__bad_call_sequence
                         : wuffs_base__note__end_of_data);
    close_video(&v);
  }
}

static void  //
test_restart(void) {
  video_player v;
  open_deltavideo(&v);
  run(&v, BYTES("I\x01\x01\x07"), 1);
  wuffs_base__video_decoder__restart(v.dec);
  // The picture that was held back is gone, and so are the references.
  run(&v, BYTES("P\x01"), 2);
  run(&v, BYTES("I\x01\x01\x09"), 3);
  run_drain(&v, 3);
  CHECK_TEXT(v.t.text, "3.0=9 end ");
  close_video(&v);
}

static void  //
test_damaged_packets(void) {
  video_player v;
  open_deltavideo(&v);
  run(&v, BYTES("I\x01\x01\x07"), 1);
  run(&v,
      BYTES("?"
            "S"),
      2);
  run(&v, BYTES("P\x01"), 3);
  run(&v, BYTES("I\x01\x01\x09"), 4);
  run(&v, BYTES("P\x01"), 5);
  CHECK_TEXT(v.t.text, "bad 1.0=7 3.0=8* 4.0=9 ");

  // A unit without a value and a picture without a size.
  run(&v, BYTES("P"), 6);
  run(&v, BYTES("I\x00\x01\x09"), 7);
  run_drain(&v, 7);
  CHECK_TEXT(v.t.text, "bad 1.0=7 3.0=8* 4.0=9 bad bad 5.0=10 end ");
  close_video(&v);
}

// Skipping a frame does not change which other frames there are, what their
// numbers are or in which order they come.
static void  //
test_skip_output(void) {
  video_player v;
  open_deltavideo(&v);
  run(&v, BYTES("I\x02\x02\x0A"), 1);
  run(&v, BYTES("P\x05"), 2);
  CHECK_STATUS(wuffs_base__video_decoder__set_quirk_u64(
                   v.dec, WUFFS_BASE__QUIRK_SKIP_OUTPUT, 1),
               NULL);
  run(&v, BYTES("B\x01"), 3);
  CHECK_STATUS(wuffs_base__video_decoder__set_quirk_u64(
                   v.dec, WUFFS_BASE__QUIRK_SKIP_OUTPUT, 0),
               NULL);
  run(&v, BYTES("B\x02"), 4);
  run_drain(&v, 4);
  CHECK_TEXT(v.t.text, "1.0=10 4.0=14 2.0=15 end ");
  close_video(&v);
}

// ---------------- Work buffers

static void  //
test_workbuf_before_delayed_frame(void) {
  video_player v;
  open_deltavideo(&v);
  run(&v, BYTES("I\x02\x02\x0A"), 1);
  wuffs_base__video_decoder__drain(v.dec);
  wuffs_base__io_buffer nothing = wuffs_base__empty_io_buffer();

  // The frame is ready, but not all of its bytes are there.
  CHECK_STATUS(decode_once(&v, &nothing, 1,
                           wuffs_base__make_slice_u8(v.workbuf.ptr, 37)),
               wuffs_base__suspension__short_workbuf);
  decode_packet(&v, &nothing, 1);
  CHECK_TEXT(v.t.text, "1.0=10 end ");
  close_video(&v);
}

static void  //
test_wrong_workbuf(void) {
  video_player a, b, c;
  open_deltavideo(&a);
  open_deltavideo(&b);
  open_deltavideo(&c);
  run(&a, BYTES("I\x02\x02\x0A"), 1);
  run(&b, BYTES("I\x02\x02\x14"), 1);
  run(&c,
      BYTES("I\x02\x02\x1E"
            "P\x01"),
      1);

  // These two have had the same number of bytes, so they have the same mark.
  // This mistake is not found and gives wrong pictures. Nevertheless, there is
  // no access out of bounds.
  uint8_t data[2] = {'P', 5};
  wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(data, 2, true);
  CHECK_STATUS(decode_once(&a, &src, 2, buffer_slice(&b.workbuf)), NULL);
  wuffs_base__video_frame f = wuffs_base__video_decoder__video_frame(a.dec);
  CHECK(picture_value(&f, buffer_slice(&a.workbuf)) == 10);
  CHECK(picture_value(&f, buffer_slice(&b.workbuf)) == 20);

  // This mistake is found.
  src = wuffs_base__ptr_u8__reader(data, 2, true);
  CHECK_STATUS(decode_once(&b, &src, 2, buffer_slice(&c.workbuf)),
               wuffs_base__error__bad_workbuf_contents);

  close_video(&a);
  close_video(&b);
  close_video(&c);
}

static void  //
test_picture_sizes(void) {
  static const uint8_t sizes[] = {1, 2, 5, 8, 9};
  for (int i = 0; i < 50; i++) {
    uint32_t width = sizes[i % 5];
    uint32_t height = sizes[(i / 5) % 5];
    uint32_t depth = (i < 25) ? 8 : 10;
    char data[6] = {'F', (char)width, (char)height, (char)depth, 'P', 100};

    video_player v;
    open_paintvideo(&v);
    run(&v, data, 6, 1);
    CHECK_TEXT(v.t.text, "1.0=100 ");

    uint32_t stride = (((width * ((depth + 7) / 8)) + 7) / 8) * 8;
    CHECK(v.workbuf.len ==
          (8 + (stride * (height + (2 * ((height + 1) / 2))))));
    close_video(&v);
  }
}

static void  //
test_formats(void) {
  video_player v;
  open_paintvideo(&v);

  // A bad record changes nothing.
  CHECK_STATUS(wuffs_base__video_decoder__configure(
                   v.dec, make_config(BYTES("\x05\x03\x08"))),
               NULL);
  CHECK_STATUS(wuffs_base__video_decoder__configure(
                   v.dec, make_config(BYTES("\x05\x03"))),
               wuffs_base__error__bad_data);
  CHECK_STATUS(wuffs_base__video_decoder__configure(
                   v.dec, make_config(BYTES("\x05\x03\x0C"))),
               wuffs_paintvideo__error__unsupported_bit_depth);

  // The hidden picture has no frame and no number.
  run(&v,
      BYTES("P\x01"
            "H\x02"
            "P\x03"),
      1);
  run(&v,
      BYTES("F\x02\x02\x0A"
            "P\x04"),
      2);
  CHECK_TEXT(v.t.text, "1.0=1 1.1=3 2.0=4 ");

  // In a packet, an unsupported format is final.
  run(&v,
      BYTES("F\x02\x02\x0C"
            "P\x05"),
      3);
  wuffs_base__io_buffer nothing = wuffs_base__empty_io_buffer();
  CHECK_STATUS(decode_once(&v, &nothing, 3, buffer_slice(&v.workbuf)),
               wuffs_base__error__disabled_by_previous_error);
  close_video(&v);
}

// ---------------- Held frames

static void  //
hold(video_player* v, uint64_t cells) {
  CHECK_STATUS(wuffs_base__video_decoder__set_quirk_u64(
                   v->dec, WUFFS_BASE__QUIRK_HELD_FRAMES, cells),
               NULL);
}

static void  //
test_restart_with_held_frame(void) {
  video_player v;
  open_paintvideo(&v);
  CHECK_STATUS(wuffs_base__video_decoder__configure(
                   v.dec, make_config(BYTES("\x05\x03\x08"))),
               NULL);
  run(&v, BYTES("P\x0A"), 1);
  hold(&v, 1);
  wuffs_base__video_frame f = wuffs_base__video_decoder__video_frame(v.dec);
  wuffs_base__slice_u8 work = buffer_slice(&v.workbuf);
  uint8_t bytes[] = {'P', 20};
  wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(bytes, 2, true);
  CHECK_STATUS(decode_once(&v, &src, 2, work),
               wuffs_base__suspension__too_many_held_frames);
  wuffs_base__video_decoder__restart(v.dec);
  src.meta.ri = 0;
  CHECK_STATUS(decode_once(&v, &src, 3, work),
               wuffs_base__suspension__too_many_held_frames);
  CHECK(picture_value(&f, work) == 10);
  hold(&v, 0);
  decode_packet(&v, &src, 3);
  CHECK_TEXT(v.t.text, "1.0=10 3.0=20 ");
  close_video(&v);
}

static void  //
test_held_frames(void) {
  video_player v;
  open_paintvideo(&v);
  wuffs_base__io_buffer nothing = wuffs_base__empty_io_buffer();

  // One picture takes 56 bytes.
  run(&v,
      BYTES("F\x05\x03\x08"
            "P\x0A"),
      1);
  wuffs_base__video_frame f1 = wuffs_base__video_decoder__video_frame(v.dec);
  CHECK(f1.cell == 0);
  CHECK(v.workbuf.len == 64);

  // The caller can bring more memory.
  hold(&v, 1);
  run(&v, BYTES("P\x14"), 2);
  wuffs_base__video_frame f2 = wuffs_base__video_decoder__video_frame(v.dec);
  CHECK(f2.cell == 1);
  CHECK(v.workbuf.len == 120);
  CHECK(picture_value(&f1, buffer_slice(&v.workbuf)) == 10);

  // Or it can give a frame back.
  hold(&v, 3);
  uint8_t data[2] = {'P', 30};
  wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(data, 2, true);
  CHECK_STATUS(decode_once(&v, &src, 3, buffer_slice(&v.workbuf)),
               wuffs_base__suspension__too_many_held_frames);
  CHECK(wuffs_base__video_decoder__workbuf_len(v.dec).min_incl == 176);

  // Changing one's mind is not an error.
  hold(&v, 2);
  hold(&v, 3);
  CHECK_STATUS(decode_once(&v, &nothing, 3, buffer_slice(&v.workbuf)),
               wuffs_base__suspension__too_many_held_frames);

  hold(&v, 2);
  CHECK_STATUS(decode_once(&v, &nothing, 3, buffer_slice(&v.workbuf)), NULL);
  wuffs_base__video_frame f3 = wuffs_base__video_decoder__video_frame(v.dec);
  CHECK(f3.cell == 0);
  CHECK(picture_value(&f2, buffer_slice(&v.workbuf)) == 20);
  CHECK(picture_value(&f3, buffer_slice(&v.workbuf)) == 30);
  decode_packet(&v, &nothing, 3);

  // Doing nothing at all is an error.
  hold(&v, 3);
  data[1] = 40;
  src = wuffs_base__ptr_u8__reader(data, 2, true);
  CHECK_STATUS(decode_once(&v, &src, 4, buffer_slice(&v.workbuf)),
               wuffs_base__suspension__too_many_held_frames);
  CHECK_STATUS(decode_once(&v, &nothing, 4, buffer_slice(&v.workbuf)),
               wuffs_base__error__bad_workbuf_length);
  CHECK_TEXT(v.t.text, "1.0=10 2.0=20 ");
  close_video(&v);
}

// Model one reader finishing. No job is running and no second reader still
// holds this cell.
static uint64_t  //
release_first_cell(uint64_t held) {
  CHECK(held != 0);
  return held & (held - 1);
}

static void  //
test_exhausted_cells(void) {
  video_player v;
  open_paintvideo(&v);
  v.wait_for_release = release_first_cell;
  run(&v,
      BYTES("F\x05\x03\x08"
            "P\x0A"),
      1);
  for (uint32_t i = 1; i < 63; i++) {
    hold(&v, (UINT64_C(1) << i) - 1);
    run(&v, BYTES("P\x12"), i + 1);
    CHECK(wuffs_base__video_decoder__video_frame(v.dec).cell == i);
  }

  // This packet must resume from empty input after the reader finishes.
  wuffs_base__video_frame kept = wuffs_base__video_decoder__video_frame(v.dec);
  uint8_t* allocation = v.workbuf.ptr;
  uint64_t all = UINT64_MAX >> 1;
  hold(&v, all);
  run(&v, BYTES("P\x14"), 64);
  wuffs_base__video_frame f = wuffs_base__video_decoder__video_frame(v.dec);
  CHECK((f.cell == 0) && (f.tag == 64));
  CHECK(wuffs_base__video_decoder__get_quirk_u64(
            v.dec, WUFFS_BASE__QUIRK_HELD_FRAMES) == (all - 1));
  CHECK(v.workbuf.ptr == allocation);
  CHECK(picture_value(&kept, buffer_slice(&v.workbuf)) == 18);
  CHECK(picture_value(&f, buffer_slice(&v.workbuf)) == 20);

  // A larger format is also blocked until all old cells have been released.
  // Only then does it make sense to grow the work buffer.
  hold(&v, all);
  run(&v,
      BYTES("F\xFF\xFF\x0A"
            "P\x15"),
      65);
  f = wuffs_base__video_decoder__video_frame(v.dec);
  CHECK((f.cell == 0) && (f.tag == 65) && (f.width == 255));
  CHECK(wuffs_base__video_decoder__get_quirk_u64(
            v.dec, WUFFS_BASE__QUIRK_HELD_FRAMES) == 0);
  CHECK(picture_value(&f, buffer_slice(&v.workbuf)) == 21);
  close_video(&v);
}

static void  //
test_held_frame_and_new_format(void) {
  video_player v;
  open_paintvideo(&v);
  run(&v,
      BYTES("F\x05\x03\x08"
            "P\x0A"),
      1);
  wuffs_base__video_frame f1 = wuffs_base__video_decoder__video_frame(v.dec);
  hold(&v, 1);

  run(&v,
      BYTES("F\x02\x02\x0A"
            "P\x14"),
      2);
  wuffs_base__video_frame f2 = wuffs_base__video_decoder__video_frame(v.dec);
  CHECK(f2.cell == 1);
  CHECK((f1.width == 5) && (f2.width == 2));
  CHECK(picture_value(&f1, buffer_slice(&v.workbuf)) == 10);
  CHECK(picture_value(&f2, buffer_slice(&v.workbuf)) == 20);

  // Once it is given back, its place is used again.
  hold(&v, 0);
  run(&v, BYTES("P\x1E"), 3);
  wuffs_base__video_frame f3 = wuffs_base__video_decoder__video_frame(v.dec);
  CHECK(f3.cell == 0);
  CHECK(picture_value(&f1, buffer_slice(&v.workbuf)) != 10);
  CHECK_TEXT(v.t.text, "1.0=10 2.0=20 3.0=30 ");
  close_video(&v);
}

// ---------------- Jobs

static void  //
set_num_workers(video_player* v, uint32_t n) {
  wuffs_base__parallel_worker__set_num_workers(
      (wuffs_base__parallel_worker*)v->dec, n);
}

// No matter which jobs were run, the frames are the same.
static void  //
test_jobs(void) {
  for (uint32_t i = 0; i < 16; i++) {
    video_player v;
    open_paintvideo(&v);
    set_num_workers(&v, 4);
    v.jobs_left_out = i;
    run(&v,
        BYTES("F\x09\x07\x0A"
              "P\x0A"
              "H\x14"
              "P\x1E"),
        1);
    CHECK(v.num_batches == 3);
    CHECK(v.num_copies == (i == 15 ? 0u : 3u));
    CHECK_TEXT(v.t.text, "1.0=10 1.1=30 ");

    // There are no jobs now.
    CHECK(wuffs_base__parallel_worker__num_jobs(
              (const wuffs_base__parallel_worker*)v.dec) == 0);
    CHECK_STATUS(
        wuffs_base__parallel_worker__run_job(
            (wuffs_base__parallel_worker*)v.dec, 0, buffer_slice(&v.workbuf)),
        wuffs_base__error__bad_argument);
    close_video(&v);
  }
}

// Every job is run twice, on work buffers that have no byte in common. This
// finds every byte that a job writes, even if the byte does not change. What a
// job writes must not depend on what was there before.
//
// This is no proof that jobs do not disturb each other. A job could read
// something and only use it in rare cases. The proof is in the source code.
static void  //
test_jobs_are_separate(void) {
  video_player v;
  open_paintvideo(&v);
  set_num_workers(&v, 4);
  uint8_t data[6] = {'F', 9, 7, 10, 'P', 100};
  wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(data, 6, true);
  CHECK_STATUS(decode_once(&v, &src, 1, buffer_slice(&v.workbuf)),
               wuffs_base__suspension__short_workbuf);
  buffer_grow(&v.workbuf,
              wuffs_base__video_decoder__workbuf_len(v.dec).min_incl);
  CHECK_STATUS(decode_once(&v, &src, 1, buffer_slice(&v.workbuf)),
               wuffs_base__suspension__pending_jobs);

  size_t len = v.workbuf.len;
  uint8_t* zeroes = (uint8_t*)must_alloc(len);
  uint8_t* ones = (uint8_t*)must_alloc(len);
  uint8_t* owners = (uint8_t*)must_alloc(len);
  wuffs_base__parallel_worker* copy =
      (wuffs_base__parallel_worker*)must_alloc(v.sizeof_dec);
  memset(owners, 0, len);

  for (uint32_t job = 0; job < 4; job++) {
    memset(zeroes, 0x00, len);
    memset(ones, 0xFF, len);
    memcpy(copy, v.dec, v.sizeof_dec);
    CHECK_STATUS(wuffs_base__parallel_worker__run_job(
                     copy, job, wuffs_base__make_slice_u8(zeroes, len)),
                 NULL);
    memcpy(copy, v.dec, v.sizeof_dec);
    CHECK_STATUS(wuffs_base__parallel_worker__run_job(
                     copy, job, wuffs_base__make_slice_u8(ones, len)),
                 NULL);
    for (size_t i = 0; i < len; i++) {
      if ((zeroes[i] != 0x00) || (ones[i] != 0xFF)) {
        CHECK(zeroes[i] == ones[i]);
        CHECK(owners[i] == 0);
        owners[i] = 1;
      }
    }
  }

  free(copy);
  free(owners);
  free(ones);
  free(zeroes);
  decode_packet(&v, &src, 1);
  CHECK_TEXT(v.t.text, "1.0=100 ");
  close_video(&v);
}

static void  //
test_release_during_jobs(void) {
  video_player v;
  open_paintvideo(&v);
  buffer_grow(&v.workbuf, 4096);
  memset(v.workbuf.ptr, 0xFF, v.workbuf.len);
  run(&v,
      BYTES("F\x05\x03\x08"
            "P\x0A"),
      1);
  hold(&v, 1);
  set_num_workers(&v, 2);
  uint8_t bytes[] = {'F', 9, 7, 10, 'M', 20};
  wuffs_base__io_buffer src =
      wuffs_base__ptr_u8__reader(bytes, sizeof(bytes), true);
  for (int i = 0; i < 3; i++) {
    CHECK_STATUS(decode_once(&v, &src, 2, buffer_slice(&v.workbuf)),
                 wuffs_base__suspension__pending_jobs);
    CHECK(!memcmp(v.workbuf.ptr, "\x00\x00\x00\x00", 4));
    uint64_t id = wuffs_base__video_decoder__get_quirk_u64(
        v.dec, WUFFS_BASE__QUIRK_WORKER_COPY_ID);
    if (!i) {
      CHECK(id != 0);
      run_jobs(&v);
      // The last reader of the old format finished before publication.
      hold(&v, 0);
    } else {
      CHECK(id == 0);
      // Omit every job. The previous marks must not count.
    }
  }
  CHECK_STATUS(decode_once(&v, &src, 2, buffer_slice(&v.workbuf)), NULL);
  wuffs_base__video_frame f = wuffs_base__video_decoder__video_frame(v.dec);
  CHECK(f.cell == 1);
  CHECK(picture_value(&f, buffer_slice(&v.workbuf)) == 20);
  hold(&v, 2);
  decode_packet(&v, &src, 2);
  run(&v, BYTES("P\x1E"), 3);
  CHECK(picture_value(&f, buffer_slice(&v.workbuf)) == 20);
  CHECK_TEXT(v.t.text, "1.0=10 3.0=30 ");
  close_video(&v);
}

static void  //
test_worker_copy_id(void) {
  const uint32_t key = WUFFS_BASE__QUIRK_WORKER_COPY_ID;
  for (int reuse = 0; reuse <= 1; reuse++) {
    video_player v;
    open_paintvideo(&v);
    set_num_workers(&v, 2);
    CHECK_STATUS(wuffs_base__video_decoder__set_quirk_u64(v.dec, key, 1),
                 wuffs_base__error__unsupported_option);
    uint8_t bytes[] = {'F', 9, 7, 10, 'M', 100};
    wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(bytes, 6, true);
    buffer_grow(&v.workbuf, 1000);
    wuffs_base__slice_u8 work = buffer_slice(&v.workbuf);
    wuffs_base__parallel_worker* owner = (wuffs_base__parallel_worker*)v.dec;
    wuffs_base__parallel_worker* copy =
        (wuffs_base__parallel_worker*)must_alloc(v.sizeof_dec);

    // One worker misses the whole middle batch. The original does that
    // batch and all omitted jobs. No bytes are copied for an idle worker.
    uint64_t saved = 0;
    int copies = 0;
    for (int batch = 0; batch < 3; batch++) {
      CHECK_STATUS(decode_once(&v, &src, 1, work),
                   wuffs_base__suspension__pending_jobs);
      uint32_t n = wuffs_base__parallel_worker__num_jobs(owner);
      uint64_t id = wuffs_base__video_decoder__get_quirk_u64(v.dec, key);
      CHECK(n == 4 && id != 0);
      if (!reuse || !id || (id != saved)) {
        saved = 0;
      }
      if (batch == 1) {
        continue;
      }
      if (!saved) {
        memcpy(copy, v.dec, v.sizeof_dec);
        saved = id;
        copies++;
      }
      for (uint32_t j = 0; j < n; j += 2) {
        CHECK_STATUS(wuffs_base__parallel_worker__run_job(copy, j, work), NULL);
      }
    }
    CHECK(copies == (reuse ? 1 : 2));
    CHECK_STATUS(decode_once(&v, &src, 1, work), NULL);
    CHECK(!wuffs_base__video_decoder__get_quirk_u64(v.dec, key));
    wuffs_base__video_frame f = wuffs_base__video_decoder__video_frame(v.dec);
    CHECK(picture_value(&f, work) == 100);

    // Negative test specific to paintvideo. An old copy from before a
    // restart rejects the new picture, even with the same tag and address.
    wuffs_base__video_decoder__restart(v.dec);
    src.meta.ri = 0;
    CHECK_STATUS(decode_once(&v, &src, 1, work),
                 wuffs_base__suspension__pending_jobs);
    uint64_t next_id = wuffs_base__video_decoder__get_quirk_u64(v.dec, key);
    CHECK(next_id && (next_id != saved));
    uint8_t before[1000];
    memcpy(before, work.ptr, sizeof(before));
    CHECK_STATUS(wuffs_base__parallel_worker__run_job(copy, 0, work),
                 wuffs_base__error__bad_workbuf_contents);
    CHECK(!memcmp(before, work.ptr, sizeof(before)));
    free(copy);
    wuffs_base__video_decoder__restart(v.dec);
    bytes[4] = 'P';
    src.meta.ri = 0;
    CHECK_STATUS(decode_once(&v, &src, 1, work),
                 wuffs_base__suspension__pending_jobs);
    CHECK(!wuffs_base__video_decoder__get_quirk_u64(v.dec, key));
    CHECK_STATUS(decode_once(&v, &src, 1, work), NULL);
    close_video(&v);
  }
}

static void  //
test_independent_workers(void) {
  const uint32_t key = WUFFS_BASE__QUIRK_INDEPENDENT_WORKERS;
  for (int independent = 0; independent <= 1; independent++) {
    video_player v;
    open_paintvideo(&v);
    set_num_workers(&v, 2);
    buffer_grow(&v.workbuf, 1000);
    wuffs_base__slice_u8 work = buffer_slice(&v.workbuf);
    CHECK_STATUS(wuffs_base__video_decoder__set_quirk_u64(v.dec, key, 1),
                 wuffs_base__error__unsupported_option);
    wuffs_paintvideo__decoder* lane = wuffs_paintvideo__decoder__alloc();
    if (!lane) {
      exit(1);
    }
    wuffs_base__parallel_worker* worker =
        wuffs_paintvideo__decoder__upcast_as__wuffs_base__parallel_worker(lane);
    wuffs_base__parallel_worker* owner = (wuffs_base__parallel_worker*)v.dec;
    for (uint32_t i = 0; i < 3; i++) {
      // One worker spans a format change and an idle batch. Another caller
      // uses a fresh copy each time. The owner recovers missing bands.
      uint8_t bytes[] = {'F', (uint8_t)(5 + i),  7, (uint8_t)(i ? 10 : 8),
                         'I', (uint8_t)(100 + i)};
      wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(bytes, 6, true);
      CHECK_STATUS(decode_once(&v, &src, i, work),
                   wuffs_base__suspension__pending_jobs);
      CHECK(wuffs_base__video_decoder__get_quirk_u64(v.dec, key) == 1);
      CHECK(!wuffs_base__video_decoder__get_quirk_u64(
          v.dec, WUFFS_BASE__QUIRK_WORKER_COPY_ID));
      uint32_t n = wuffs_base__parallel_worker__num_jobs(owner);
      CHECK(n == 4);
      if (i != 1) {
        if (!independent) {
          memcpy(lane, v.dec, v.sizeof_dec);
        }
        for (uint32_t j = 1; j < n; j++) {
          CHECK_STATUS(wuffs_base__parallel_worker__run_job(worker, j, work),
                       NULL);
        }
      }
      CHECK_STATUS(decode_once(&v, &src, i, work), NULL);
      CHECK(!wuffs_base__video_decoder__get_quirk_u64(v.dec, key));
      wuffs_base__video_frame f = wuffs_base__video_decoder__video_frame(v.dec);
      CHECK(f.width == (5 + i) && f.height == 7 && f.tag == i);
      CHECK(picture_value(&f, work) == (int)(100 + i));
      CHECK_STATUS(decode_once(&v, &src, i, work),
                   wuffs_base__note__end_of_packet);
    }
    free(lane);

    // Holding cell zero takes away this format's independent-worker option.
    hold(&v, 1);
    uint8_t bytes[] = {'I', 20};
    wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(bytes, 2, true);
    CHECK_STATUS(decode_once(&v, &src, 3, work),
                 wuffs_base__suspension__pending_jobs);
    CHECK(!wuffs_base__video_decoder__get_quirk_u64(v.dec, key));
    CHECK_STATUS(decode_once(&v, &src, 3, work), NULL);
    wuffs_base__video_frame f = wuffs_base__video_decoder__video_frame(v.dec);
    CHECK(f.cell == 1 && picture_value(&f, work) == 20);
    close_video(&v);
  }
}

static void  //
test_independent_worker_bad_inputs(void) {
  // Deliberately break paintvideo's private descriptor. A worker must reject
  // it without marking the job complete or writing pixels.
  for (int i = 0; i < 3; i++) {
    wuffs_base__parallel_worker* worker =
        wuffs_paintvideo__decoder__alloc_as__wuffs_base__parallel_worker();
    if (!worker) {
      exit(1);
    }
    uint8_t bytes[64] = {0, 0, 0, 0, 0xE3, 5, 3, 42};
    if (i == 0) {
      bytes[4] = 0;
    } else if (i == 1) {
      bytes[5] = 0;
    }
    uint8_t before[64];
    memcpy(before, bytes, 64);
    wuffs_base__slice_u8 work =
        wuffs_base__make_slice_u8(bytes, i == 2 ? 63 : 64);
    CHECK_STATUS(wuffs_base__parallel_worker__run_job(worker, 0, work),
                 i == 0 ? wuffs_base__error__bad_argument
                        : (i == 1 ? wuffs_base__error__bad_workbuf_contents
                                  : wuffs_base__error__bad_workbuf_length));
    CHECK(!memcmp(before, bytes, 64));
    free(worker);
  }
}

static void  //
test_restart_with_pending_jobs(void) {
  video_player v;
  open_paintvideo(&v);
  CHECK_STATUS(wuffs_base__video_decoder__configure(
                   v.dec, make_config(BYTES("\x05\x03\x08"))),
               NULL);
  set_num_workers(&v, 4);
  uint8_t data[6] = {'F', 9, 7, 10, 'P', 100};
  wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(data, 6, true);
  buffer_grow(&v.workbuf, 1000);
  CHECK_STATUS(decode_once(&v, &src, 1, buffer_slice(&v.workbuf)),
               wuffs_base__suspension__pending_jobs);
  wuffs_base__video_decoder__restart(v.dec);
  run(&v, BYTES("P\x05"), 2);
  CHECK_TEXT(v.t.text, "2.0=5 ");
  wuffs_base__video_frame f = wuffs_base__video_decoder__video_frame(v.dec);
  CHECK((f.width == 5) && (f.height == 3));
  CHECK_STATUS(
      wuffs_base__video_decoder__configure(v.dec, wuffs_base__empty_slice_u8()),
      NULL);
  run(&v, BYTES("P\x06"), 3);
  CHECK_TEXT(v.t.text, "2.0=5 ");
  close_video(&v);
}

static void  //
test_drain_with_pending_jobs(void) {
  for (int i = 0; i < 3; i++) {
    video_player v;
    open_paintvideo(&v);
    set_num_workers(&v, 4);
    buffer_grow(&v.workbuf, 1000);
    memset(v.workbuf.ptr, i == 0 ? 0 : (i == 1 ? 1 : 0xFF), v.workbuf.len);
    v.jobs_left_out = (i == 0) ? 15 : ((i == 1) ? 5 : 0);
    uint8_t bytes[] = {'F', 9, 7, 10, 'M', 100, 'P', 50};
    wuffs_base__io_buffer src =
        wuffs_base__ptr_u8__reader(bytes, sizeof(bytes), true);
    CHECK_STATUS(decode_once(&v, &src, 1, buffer_slice(&v.workbuf)),
                 wuffs_base__suspension__pending_jobs);
    run_jobs(&v);
    wuffs_base__video_decoder__drain(v.dec);
    decode_packet(&v, &src, 1);
    CHECK(v.num_batches == 4);
    CHECK_TEXT(v.t.text, "1.0=100 1.1=50 end ");
    close_video(&v);
  }
}

// ---------------- Sound

typedef struct {
  wuffs_base__audio_decoder* dec;
  buffer workbuf;
  trace t;
} audio_player;

static void  //
open_audio(audio_player* v) {
  memset(v, 0, sizeof(*v));
  v->dec = wuffs_toyaudio__decoder__alloc_as__wuffs_base__audio_decoder();
  if (!v->dec) {
    exit(1);
  }
}

static void  //
close_audio(audio_player* v) {
  free(v->dec);
  buffer_free(&v->workbuf);
}

static wuffs_base__status  //
configure_audio(audio_player* v,
                uint8_t num_channels,
                uint8_t bits_per_sample,
                uint8_t num_priming_samples,
                uint8_t channel_mask) {
  uint8_t c[12] = {0x80,
                   0xBB,  // 48000 samples per second.
                   0,
                   0,
                   num_channels,
                   bits_per_sample,
                   num_priming_samples,
                   0,
                   channel_mask,
                   0,
                   0,
                   0};
  return wuffs_base__audio_decoder__configure(
      v->dec, wuffs_base__make_slice_u8(c, sizeof(c)));
}

// audio_value returns the value that all samples of a channel have. It is a
// number of bits_per_sample bits again. The result is INT64_MIN if the samples
// are not equal or if they have more bits than that.
static int64_t  //
audio_value(const wuffs_base__audio_frame* f,
            uint32_t channel,
            wuffs_base__slice_u8 memory) {
  wuffs_base__slice_u8 s = wuffs_base__audio_frame__samples(f, memory);
  size_t num_channels = f->num_channels;
  int64_t ret = 0;
  if ((f->num_samples == 0) || (s.len != (4 * num_channels * f->num_samples))) {
    return INT64_MIN;
  }
  for (size_t i = 0; i < f->num_samples; i++) {
    int64_t x = (int64_t)wuffs_base__peek_u32le__no_bounds_check(
        s.ptr + (4 * ((i * num_channels) + channel)));
    if (x >= 0x80000000) {
      x -= 0x100000000;
    }
    if ((i > 0) && (x != ret)) {
      return INT64_MIN;
    }
    ret = x;
  }
  int64_t unit = ((int64_t)1) << (32 - f->bits_per_sample);
  return ((ret % unit) == 0) ? (ret / unit) : INT64_MIN;
}

static void  //
run_audio(audio_player* v, const char* ptr, size_t len, uint64_t tag) {
  buffer packet = {NULL, 0};
  buffer_grow(&packet, len);
  if (len > 0) {
    memcpy(packet.ptr, ptr, len);
  }
  wuffs_base__io_buffer src =
      wuffs_base__ptr_u8__reader(packet.ptr, packet.len, true);

  for (int i = 0; true; i++) {
    if (i >= 1000) {
      fail(__LINE__, "there is no end");
      break;
    }
    const char* z = wuffs_base__audio_decoder__decode_audio_frame(
                        v->dec, &src, tag, buffer_slice(&v->workbuf))
                        .repr;
    if (z == NULL) {
      wuffs_base__audio_frame f =
          wuffs_base__audio_decoder__audio_frame(v->dec);
      // This is the tag, the index of the first sample, the number of samples,
      // how many of them to trim and the value for each channel.
      trace_add(&v->t, "%" PRIu64 ".%" PRIu64 ":%" PRIu32 "-%" PRIu32 "=",
                f.tag, f.sample_index, f.num_samples, f.num_priming_samples);
      for (uint32_t c = 0; c < f.num_channels; c++) {
        trace_add(&v->t, "%s%" PRId64, c ? "," : "",
                  audio_value(&f, c, buffer_slice(&v->workbuf)));
      }
      trace_add(&v->t, "%s ",
                (f.flags & WUFFS_BASE__AUDIO_FRAME_FLAGS__DEGRADED) ? "*" : "");
    } else if (z == wuffs_base__note__no_frame_yet) {
      // Go on.
    } else if (z == wuffs_base__note__bad_data_skipped) {
      trace_add(&v->t, "bad ");
    } else if (z == wuffs_base__note__end_of_packet) {
      break;
    } else if (z == wuffs_base__note__end_of_data) {
      trace_add(&v->t, "end ");
      break;
    } else if (z == wuffs_base__suspension__short_workbuf) {
      wuffs_base__range_ii_u64 r =
          wuffs_base__audio_decoder__workbuf_len(v->dec);
      if (!can_grow(&v->workbuf, r)) {
        fail(__LINE__, "cannot grow audio work buffer");
        break;
      }
      buffer_grow(&v->workbuf, r.min_incl);
    } else {
      trace_add(&v->t, "%s ", z);
      break;
    }
  }
  buffer_free(&packet);
}

static void  //
run_audio_drain(audio_player* v, uint64_t tag) {
  wuffs_base__audio_decoder__drain(v->dec);
  run_audio(v, NULL, 0, tag);
}

static void  //
test_audio_blocks(void) {
  audio_player v;
  open_audio(&v);
  CHECK_STATUS(configure_audio(&v, 2, 16, 3, 0x3), NULL);
  run_audio(&v, BYTES("\x84\xFE\xFF\xE8\x03"), 1);
  CHECK_TEXT(v.t.text, "");
  CHECK(v.workbuf.len == 1024);

  // This packet has two blocks. The numbers are differences.
  run_audio(&v,
            BYTES("\x02\x01\x00\xFF\xFF"
                  "\x01\x00\x00\x00\x00"),
            2);
  CHECK_TEXT(v.t.text, "1.0:4-3=-2,1000 2.0:2-0=-1,999 ");
  wuffs_base__audio_frame f = wuffs_base__audio_decoder__audio_frame(v.dec);
  CHECK(f.sample_rate == 48000);
  CHECK(f.bits_per_sample == 16);
  CHECK(f.channel_mask == 0x3);
  run_audio_drain(&v, 2);
  CHECK_TEXT(v.t.text, "1.0:4-3=-2,1000 2.0:2-0=-1,999 2.2:1-0=-1,999 end ");
  close_audio(&v);
}

static void  //
test_audio_damaged_successor(void) {
  audio_player v;
  open_audio(&v);
  CHECK_STATUS(configure_audio(&v, 1, 8, 0, 0), NULL);
  run_audio(&v, BYTES("\x81\x07"), 1);
  run_audio(&v, BYTES("\x81"), 2);
  CHECK_TEXT(v.t.text, "bad 1.0:1-0=7 ");
  run_audio_drain(&v, 2);
  CHECK_TEXT(v.t.text, "bad 1.0:1-0=7 end ");
  close_audio(&v);
}

static void  //
test_audio_drain_after_suspend(void) {
  for (int bad_tag = 0; bad_tag <= 1; bad_tag++) {
    audio_player v;
    open_audio(&v);
    CHECK_STATUS(configure_audio(&v, 1, 8, 0, 0), NULL);
    uint8_t zero_rate[12] = {0, 0, 0, 0, 1, 8};
    CHECK_STATUS(wuffs_base__audio_decoder__configure(
                     v.dec, wuffs_base__make_slice_u8(zero_rate, 12)),
                 wuffs_base__error__bad_data);
    uint8_t bytes[] = {0x81, 5};
    wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(bytes, 2, true);
    CHECK_STATUS(wuffs_base__audio_decoder__decode_audio_frame(
                     v.dec, &src, 7, wuffs_base__empty_slice_u8()),
                 wuffs_base__suspension__short_workbuf);
    CHECK(src.meta.ri == 0);
    wuffs_base__audio_decoder__drain(v.dec);
    buffer_grow(&v.workbuf, 516);
    wuffs_base__slice_u8 work = buffer_slice(&v.workbuf);
    CHECK_STATUS(
        wuffs_base__audio_decoder__decode_audio_frame(v.dec, &src, 7, work),
        wuffs_base__note__no_frame_yet);
    CHECK_STATUS(
        wuffs_base__audio_decoder__decode_audio_frame(v.dec, &src, 7, work),
        NULL);
    wuffs_base__audio_frame f = wuffs_base__audio_decoder__audio_frame(v.dec);
    CHECK(f.tag == 7 && f.sample_rate == 48000);
    CHECK_STATUS(wuffs_base__audio_decoder__decode_audio_frame(
                     v.dec, &src, 7 + bad_tag, work),
                 bad_tag ? wuffs_base__error__bad_call_sequence
                         : wuffs_base__note__end_of_data);
    close_audio(&v);
  }
}

static void  //
test_audio_trim(void) {
  audio_player v;
  open_audio(&v);
  CHECK_STATUS(configure_audio(&v, 1, 8, 3, 0), NULL);
  run_audio(&v,
            BYTES("\x82\x05"
                  "\x02\x00"
                  "\x02\x00"),
            1);
  run_audio_drain(&v, 1);
  CHECK_TEXT(v.t.text, "1.0:2-2=5 1.2:2-1=5 1.4:2-0=5 end ");
  close_audio(&v);
}

static void  //
test_audio_precision(void) {
  static const struct {
    uint8_t bits_per_sample;
    const char* ptr;
    size_t len;
    const char* want;
  } cases[] = {
      {8, BYTES("\x81\x80"), "1.0:1-0=-128 end "},
      {8, BYTES("\x81\xFF"), "1.0:1-0=-1 end "},
      {8, BYTES("\x81\x7F"), "1.0:1-0=127 end "},
      {16, BYTES("\x81\x01\x80"), "1.0:1-0=-32767 end "},
      {24, BYTES("\x81\x01\x00\x80"), "1.0:1-0=-8388607 end "},
      {24, BYTES("\x81\xFF\xFF\xFF"), "1.0:1-0=-1 end "},
      {32, BYTES("\x81\x78\x56\x34\x12"), "1.0:1-0=305419896 end "},
      {32, BYTES("\x81\xFF\xFF\xFF\xFF"), "1.0:1-0=-1 end "},
  };
  for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
    audio_player v;
    open_audio(&v);
    CHECK_STATUS(configure_audio(&v, 1, cases[i].bits_per_sample, 0, 0), NULL);
    run_audio(&v, cases[i].ptr, cases[i].len, 1);
    run_audio_drain(&v, 1);
    CHECK_TEXT(v.t.text, cases[i].want);
    close_audio(&v);
  }
}

static void  //
test_audio_channels(void) {
  static const struct {
    uint8_t num_channels;
    uint8_t channel_mask;
    uint64_t want;
  } cases[] = {
      {1, 0x04, 0x04}, {2, 0x03, 0x03}, {2, 0x00, 0x00},
      {2, 0x07, 0x00}, {5, 0x00, 0x00}, {6, 0x3F, 0x3F},
  };
  for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
    audio_player v;
    open_audio(&v);
    CHECK_STATUS(
        configure_audio(&v, cases[i].num_channels, 8, 0, cases[i].channel_mask),
        NULL);
    char data[9] = {(char)0x81, 1, 2, 3, 4, 5, 6, 7, 8};
    run_audio(&v, data, 1 + ((size_t)(cases[i].num_channels)), 1);
    run_audio_drain(&v, 1);
    wuffs_base__audio_frame f = wuffs_base__audio_decoder__audio_frame(v.dec);
    CHECK(f.num_channels == cases[i].num_channels);
    CHECK(f.channel_mask == cases[i].want);
    close_audio(&v);
  }
}

static void  //
test_audio_configure(void) {
  audio_player v;
  open_audio(&v);
  CHECK_STATUS(configure_audio(&v, 1, 16, 0, 0), NULL);
  CHECK_STATUS(configure_audio(&v, 9, 16, 0, 0),
               wuffs_toyaudio__error__unsupported_number_of_channels);
  CHECK_STATUS(configure_audio(&v, 1, 12, 0, 0),
               wuffs_toyaudio__error__unsupported_bits_per_sample);
  CHECK_STATUS(
      wuffs_base__audio_decoder__configure(v.dec, wuffs_base__empty_slice_u8()),
      wuffs_base__error__bad_data);
  run_audio(&v, BYTES("\x81\x05\x00"), 1);

  // The block that is held back still has the old format.
  CHECK_STATUS(configure_audio(&v, 2, 16, 0, 0), NULL);
  run_audio(&v, BYTES("\x81\x01\x00\x02\x00"), 2);
  run_audio_drain(&v, 2);
  CHECK_TEXT(v.t.text, "1.0:1-0=5 2.0:1-0=1,2 end ");
  close_audio(&v);

  open_audio(&v);
  run_audio(&v, BYTES("\x81\x05\x00"), 1);
  uint8_t data[1] = {0x81};
  wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(data, 1, true);
  CHECK_STATUS(wuffs_base__audio_decoder__decode_audio_frame(
                   v.dec, &src, 1, wuffs_base__empty_slice_u8()),
               wuffs_base__error__disabled_by_previous_error);
  close_audio(&v);
}

static void  //
test_audio_restart(void) {
  audio_player v;
  open_audio(&v);
  CHECK_STATUS(configure_audio(&v, 1, 8, 9, 0), NULL);
  run_audio(&v, BYTES("\x81\x05"), 1);
  wuffs_base__audio_decoder__restart(v.dec);
  // The start of the stream is somewhere else, so there is nothing to trim. The
  // first number needs a value that got lost.
  run_audio(&v,
            BYTES("\x01\x01"
                  "\x81\x07"
                  "\x01\x01"),
            2);
  run_audio_drain(&v, 2);
  CHECK_TEXT(v.t.text, "2.0:1-0=1* 2.1:1-0=7 2.2:1-0=8 end ");
  close_audio(&v);
}

// ---------------- The policy without a decoder

static uint32_t  //
next(wuffs_player__policy* p, uint64_t now) {
  return wuffs_player__policy__next(p, now);
}

static wuffs_player__policy*  //
open_policy(uint64_t seek_time) {
  wuffs_player__policy* p = wuffs_player__policy__alloc();
  if (!p) {
    exit(1);
  }
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_END);
  wuffs_player__policy__seek(p, seek_time);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_RESTART);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_SEEK_INPUT);
  CHECK(wuffs_player__policy__command_time(p) == seek_time);
  return p;
}

static void  //
read_packet(wuffs_player__policy* p, uint64_t now, uint64_t time) {
  CHECK(next(p, now) == WUFFS_PLAYER__COMMAND_READ_PACKET);
  wuffs_player__policy__on_packet(p, wuffs_player__policy__request(p), time);
}

static void  //
decode(wuffs_player__policy* p,
       uint64_t now,
       uint32_t result,
       uint64_t tag,
       uint32_t frame_index) {
  CHECK(next(p, now) == WUFFS_PLAYER__COMMAND_DECODE);
  wuffs_player__policy__on_decoded(p, wuffs_player__policy__request(p), result,
                                   tag, frame_index);
}

// The input must not be touched while the decoder reads it.
static void  //
test_policy_seek_during_decode(void) {
  wuffs_player__policy* p = open_policy(0);
  read_packet(p, 0, 0);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_DECODE);
  uint64_t request = wuffs_player__policy__request(p);
  uint64_t epoch = wuffs_player__policy__epoch(p);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_WAIT);

  wuffs_player__policy__seek(p, 5000);
  CHECK(wuffs_player__policy__epoch(p) != epoch);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_WAIT);
  CHECK(wuffs_player__policy__command_time(p) == UINT64_MAX);

  // This request does not exist, and this one is of another kind.
  wuffs_player__policy__on_decoded(p, request + 1, WUFFS_PLAYER__RESULT_FRAME,
                                   1, 0);
  wuffs_player__policy__on_packet(p, request, 0);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_WAIT);

  // The frame is obsolete, but the decoder is free again.
  wuffs_player__policy__on_decoded(p, request, WUFFS_PLAYER__RESULT_FRAME, 1,
                                   0);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_RESTART);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_SEEK_INPUT);
  CHECK(wuffs_player__policy__command_time(p) == 5000);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_READ_PACKET);

  // Hearing it again makes no difference.
  wuffs_player__policy__on_decoded(p, request, WUFFS_PLAYER__RESULT_ERROR, 0,
                                   0);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_WAIT);
  CHECK(wuffs_player__policy__failure(p) == WUFFS_PLAYER__FAILURE_NONE);
  free(p);
}

// show_packet is for packets with one frame, which is shown at once. It returns
// the number of the surface.
static uint32_t  //
show_packet(wuffs_player__policy* p, uint64_t time, uint64_t* request) {
  read_packet(p, time, time);
  decode(p, time, WUFFS_PLAYER__RESULT_FRAME,
         wuffs_player__policy__packet_tag(p), 0);
  CHECK(next(p, time) == WUFFS_PLAYER__COMMAND_COPY_FRAME);
  wuffs_player__policy__on_copied(p, wuffs_player__policy__request(p));
  CHECK(next(p, time) == WUFFS_PLAYER__COMMAND_PRESENT);
  *request = wuffs_player__policy__request(p);
  uint32_t surface = wuffs_player__policy__command_surface(p);
  decode(p, time, WUFFS_PLAYER__RESULT_END_OF_PACKET, 0, 0);
  return surface;
}

static void  //
test_policy_releases(void) {
  wuffs_player__policy* p = open_policy(0);
  uint64_t a = 0;
  uint64_t b = 0;
  uint64_t c = 0;
  uint64_t d = 0;
  CHECK(show_packet(p, 0, &a) == 0);
  CHECK(show_packet(p, 10, &b) == 1);
  wuffs_player__policy__on_released(p, a);
  CHECK(show_packet(p, 20, &c) == 0);

  // The first one is released again. By now, its surface shows something else.
  wuffs_player__policy__on_released(p, a);
  CHECK(show_packet(p, 30, &d) == 2);
  wuffs_player__policy__on_released(p, c);
  CHECK(show_packet(p, 40, &d) == 0);
  free(p);
}

static void  //
test_policy_old_tags(void) {
  wuffs_player__policy* p = open_policy(0);
  for (uint64_t i = 1; i < 256; i++) {
    read_packet(p, 0, i * 10);
    CHECK(wuffs_player__policy__packet_tag(p) == i);
    decode(p, 0, WUFFS_PLAYER__RESULT_END_OF_PACKET, 0, 0);
  }
  read_packet(p, 0, 2560);

  // The time of the packet number 1 is still known.
  decode(p, 0, WUFFS_PLAYER__RESULT_FRAME, 1, 0);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_COPY_FRAME);
  wuffs_player__policy__on_copied(p, wuffs_player__policy__request(p));
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_PRESENT);

  // Before that, there was nothing.
  decode(p, 0, WUFFS_PLAYER__RESULT_FRAME, 0, 0);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_END);
  CHECK(wuffs_player__policy__failure(p) ==
        WUFFS_PLAYER__FAILURE_UNKNOWN_PACKET_TAG);
  free(p);

  // A tag from the future is just as wrong.
  p = open_policy(0);
  read_packet(p, 0, 0);
  decode(p, 0, WUFFS_PLAYER__RESULT_FRAME,
         wuffs_player__policy__packet_tag(p) + 1, 0);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_END);
  CHECK(wuffs_player__policy__failure(p) ==
        WUFFS_PLAYER__FAILURE_UNKNOWN_PACKET_TAG);
  free(p);
}

static void  //
test_policy_tag_epoch(void) {
  for (uint32_t i = 0; i < 4; i++) {
    wuffs_player__policy* p = open_policy(0);
    if (i & 1) {
      read_packet(p, 0, 1000);
      decode(p, 0, WUFFS_PLAYER__RESULT_END_OF_PACKET, 0, 0);
      wuffs_player__policy__seek(p, 0);
      CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_RESTART);
      CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_SEEK_INPUT);
    }
    read_packet(p, 0, 2000);
    uint64_t tag = wuffs_player__policy__packet_tag(p);
    if (i & 2) {
      decode(p, 0, WUFFS_PLAYER__RESULT_FRAME, tag, 0);
      CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_COPY_FRAME);
      CHECK(wuffs_player__policy__failure(p) == WUFFS_PLAYER__FAILURE_NONE);
    } else {
      // The request is current, but the tag was never issued in this epoch.
      decode(p, 0, WUFFS_PLAYER__RESULT_FRAME, tag - 1, 0);
      CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_END);
      CHECK(wuffs_player__policy__failure(p) ==
            WUFFS_PLAYER__FAILURE_UNKNOWN_PACKET_TAG);
    }
    free(p);
  }
}

static void  //
copy_frame(wuffs_player__policy* p, uint64_t now) {
  CHECK(next(p, now) == WUFFS_PLAYER__COMMAND_COPY_FRAME);
  wuffs_player__policy__on_copied(p, wuffs_player__policy__request(p));
}

// Two packets may have the same time. The first one has two frames.
static void  //
test_policy_equal_times(void) {
  wuffs_player__policy* p = open_policy(0);
  wuffs_player__policy__set_frame_duration(p, 10);

  read_packet(p, 0, 1000);
  uint64_t tag = wuffs_player__policy__packet_tag(p);
  decode(p, 0, WUFFS_PLAYER__RESULT_FRAME, tag, 0);
  copy_frame(p, 0);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_PRESENT);
  decode(p, 0, WUFFS_PLAYER__RESULT_FRAME, tag, 1);
  copy_frame(p, 0);
  uint32_t second = wuffs_player__policy__command_surface(p);
  decode(p, 0, WUFFS_PLAYER__RESULT_END_OF_PACKET, 0, 0);

  // This frame is due before the second frame of the first packet.
  read_packet(p, 0, 1000);
  CHECK(wuffs_player__policy__packet_tag(p) != tag);
  decode(p, 0, WUFFS_PLAYER__RESULT_FRAME, wuffs_player__policy__packet_tag(p),
         0);
  copy_frame(p, 0);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_PRESENT);
  CHECK(wuffs_player__policy__command_surface(p) != second);
  decode(p, 0, WUFFS_PLAYER__RESULT_END_OF_PACKET, 0, 0);

  CHECK(next(p, 9) == WUFFS_PLAYER__COMMAND_READ_PACKET);
  CHECK(next(p, 9) == WUFFS_PLAYER__COMMAND_WAIT);
  CHECK(wuffs_player__policy__command_time(p) == 10);
  CHECK(next(p, 10) == WUFFS_PLAYER__COMMAND_PRESENT);
  CHECK(wuffs_player__policy__command_surface(p) == second);
  free(p);
}

static void  //
test_policy_results(void) {
  static const struct {
    const char* status;
    uint32_t want;
  } cases[] = {
      {NULL, WUFFS_PLAYER__RESULT_FRAME},
      {wuffs_base__note__no_frame_yet, WUFFS_PLAYER__RESULT_NO_FRAME_YET},
      {wuffs_base__note__bad_data_skipped,
       WUFFS_PLAYER__RESULT_BAD_DATA_SKIPPED},
      {wuffs_base__note__end_of_packet, WUFFS_PLAYER__RESULT_END_OF_PACKET},
      {wuffs_base__note__end_of_data, WUFFS_PLAYER__RESULT_END_OF_DATA},
      {wuffs_base__suspension__short_workbuf,
       WUFFS_PLAYER__RESULT_SHORT_WORKBUF},
      {wuffs_base__suspension__pending_jobs, WUFFS_PLAYER__RESULT_PENDING_JOBS},
      {wuffs_base__suspension__short_read, WUFFS_PLAYER__RESULT_ERROR},
      {wuffs_base__suspension__too_many_held_frames,
       WUFFS_PLAYER__RESULT_ERROR},
      {wuffs_base__error__bad_data, WUFFS_PLAYER__RESULT_ERROR},
  };
  wuffs_player__policy* p = open_policy(0);
  for (size_t i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++) {
    CHECK(wuffs_player__policy__result_from_status(
              p, wuffs_base__make_status(cases[i].status)) == cases[i].want);
  }

  // The policy gives up instead of trying again.
  read_packet(p, 0, 0);
  decode(p, 0, 99, 0, 0);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_END);
  CHECK(wuffs_player__policy__failure(p) ==
        WUFFS_PLAYER__FAILURE_DECODER_ERROR);
  wuffs_player__policy__seek(p, 0);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_RESTART);
  CHECK(wuffs_player__policy__failure(p) == WUFFS_PLAYER__FAILURE_NONE);
  free(p);
}

static void  //
test_policy_skip_output(void) {
  wuffs_player__policy* p = open_policy(3000);
  read_packet(p, 0, 0);
  wuffs_player__policy__set_frame_duration(p, 1);
  CHECK(!wuffs_player__policy__skip_output(p));
  // Even a very large offset must not wrap to a time before the target.
  wuffs_player__policy__set_frame_duration(p, UINT64_C(1) << 63);
  decode(p, 0, WUFFS_PLAYER__RESULT_FRAME, 1, 2);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_COPY_FRAME);
  free(p);

  p = open_policy(3000);
  read_packet(p, 0, 2999);
  CHECK(wuffs_player__policy__skip_output(p) == 1);
  // The packet might have more than one frame.
  wuffs_player__policy__set_frame_duration(p, 1);
  CHECK(wuffs_player__policy__skip_output(p) == 0);
  decode(p, 0, WUFFS_PLAYER__RESULT_FRAME, 1, 0);
  decode(p, 0, WUFFS_PLAYER__RESULT_FRAME, 1, 1);
  CHECK(next(p, 0) == WUFFS_PLAYER__COMMAND_COPY_FRAME);
  free(p);
}

// ---------------- Two ways to connect the policy with a codec

// These are the methods of a player. A session is one. It is written in Wuffs
// and it is for one codec. A generic_player is another one. It is written in C
// and works with every codec. The shell cannot tell them apart.
typedef struct {
  wuffs_base__status (*step)(void*,
                             uint64_t,
                             wuffs_base__io_buffer*,
                             wuffs_base__slice_u8);
  uint32_t (*command)(const void*);
  uint64_t (*command_time)(const void*);
  uint32_t (*command_surface)(const void*);
  uint64_t (*request)(const void*);
  uint32_t (*failure)(const void*);
  wuffs_base__video_frame (*video_frame)(const void*);
  wuffs_base__range_ii_u64 (*workbuf_len)(const void*);
  void (*copy_plane)(void*,
                     uint32_t,
                     wuffs_base__slice_u8,
                     uint32_t,
                     wuffs_base__slice_u8);
  void (*seek)(void*, uint64_t);
  void (*thumbnail)(void*, uint64_t);
  void (*on_packet)(void*, uint64_t, uint64_t);
  void (*on_end_of_input)(void*, uint64_t);
  void (*on_workbuf_grown)(void*, uint64_t, bool);
  void (*on_copied)(void*, uint64_t);
  void (*on_released)(void*, uint64_t);
} player_methods;

#define DEFINE_SESSION_METHODS(PKG)                                           \
  static wuffs_base__status PKG##_step(void* s, uint64_t now,                 \
                                       wuffs_base__io_buffer* packet,         \
                                       wuffs_base__slice_u8 workbuf) {        \
    return wuffs_##PKG##__session__step((wuffs_##PKG##__session*)s, now,      \
                                        packet, workbuf);                     \
  }                                                                           \
  static uint32_t PKG##_command(const void* s) {                              \
    return wuffs_##PKG##__session__command((const wuffs_##PKG##__session*)s); \
  }                                                                           \
  static uint64_t PKG##_command_time(const void* s) {                         \
    return wuffs_##PKG##__session__command_time(                              \
        (const wuffs_##PKG##__session*)s);                                    \
  }                                                                           \
  static uint32_t PKG##_command_surface(const void* s) {                      \
    return wuffs_##PKG##__session__command_surface(                           \
        (const wuffs_##PKG##__session*)s);                                    \
  }                                                                           \
  static uint64_t PKG##_request(const void* s) {                              \
    return wuffs_##PKG##__session__request((const wuffs_##PKG##__session*)s); \
  }                                                                           \
  static uint32_t PKG##_failure(const void* s) {                              \
    return wuffs_##PKG##__session__failure((const wuffs_##PKG##__session*)s); \
  }                                                                           \
  static wuffs_base__video_frame PKG##_video_frame(const void* s) {           \
    return wuffs_##PKG##__session__video_frame(                               \
        (const wuffs_##PKG##__session*)s);                                    \
  }                                                                           \
  static wuffs_base__range_ii_u64 PKG##_workbuf_len(const void* s) {          \
    return wuffs_##PKG##__session__workbuf_len(                               \
        (const wuffs_##PKG##__session*)s);                                    \
  }                                                                           \
  static void PKG##_copy_plane(void* s, uint32_t p, wuffs_base__slice_u8 dst, \
                               uint32_t dst_stride,                           \
                               wuffs_base__slice_u8 workbuf) {                \
    wuffs_##PKG##__session__copy_plane((wuffs_##PKG##__session*)s, p, dst,    \
                                       dst_stride, workbuf);                  \
  }                                                                           \
  static void PKG##_seek(void* s, uint64_t time) {                            \
    wuffs_##PKG##__session__seek((wuffs_##PKG##__session*)s, time);           \
  }                                                                           \
  static void PKG##_thumbnail(void* s, uint64_t time) {                       \
    wuffs_##PKG##__session__thumbnail((wuffs_##PKG##__session*)s, time);      \
  }                                                                           \
  static void PKG##_on_packet(void* s, uint64_t request, uint64_t time) {     \
    wuffs_##PKG##__session__on_packet((wuffs_##PKG##__session*)s, request,    \
                                      time);                                  \
  }                                                                           \
  static void PKG##_on_end_of_input(void* s, uint64_t request) {              \
    wuffs_##PKG##__session__on_end_of_input((wuffs_##PKG##__session*)s,       \
                                            request);                         \
  }                                                                           \
  static void PKG##_on_workbuf_grown(void* s, uint64_t request,               \
                                     bool success) {                          \
    wuffs_##PKG##__session__on_workbuf_grown((wuffs_##PKG##__session*)s,      \
                                             request, success);               \
  }                                                                           \
  static void PKG##_on_copied(void* s, uint64_t request) {                    \
    wuffs_##PKG##__session__on_copied((wuffs_##PKG##__session*)s, request);   \
  }                                                                           \
  static void PKG##_on_released(void* s, uint64_t request) {                  \
    wuffs_##PKG##__session__on_released((wuffs_##PKG##__session*)s, request); \
  }                                                                           \
  static const player_methods PKG##_methods = {                               \
      PKG##_step,                                                             \
      PKG##_command,                                                          \
      PKG##_command_time,                                                     \
      PKG##_command_surface,                                                  \
      PKG##_request,                                                          \
      PKG##_failure,                                                          \
      PKG##_video_frame,                                                      \
      PKG##_workbuf_len,                                                      \
      PKG##_copy_plane,                                                       \
      PKG##_seek,                                                             \
      PKG##_thumbnail,                                                        \
      PKG##_on_packet,                                                        \
      PKG##_on_end_of_input,                                                  \
      PKG##_on_workbuf_grown,                                                 \
      PKG##_on_copied,                                                        \
      PKG##_on_released,                                                      \
  }

DEFINE_SESSION_METHODS(deltasession);
DEFINE_SESSION_METHODS(paintsession);

typedef struct {
  wuffs_player__policy* policy;
  wuffs_base__video_decoder* dec;
  size_t sizeof_dec;
  wuffs_base__video_frame frame;
  uint32_t last_command;
} generic_player;

static wuffs_player__policy*  //
generic_policy(const void* s) {
  return ((const generic_player*)s)->policy;
}

// generic_step does in C what the step method of a session does in Wuffs. It
// only calls methods of base.video_decoder and base.parallel_worker.
static wuffs_base__status  //
generic_step(void* s,
             uint64_t now,
             wuffs_base__io_buffer* packet,
             wuffs_base__slice_u8 workbuf) {
  generic_player* g = (generic_player*)s;
  wuffs_player__policy* p = g->policy;
  while (true) {
    g->last_command = wuffs_player__policy__next(p, now);

    if (g->last_command == WUFFS_PLAYER__COMMAND_RESTART) {
      wuffs_base__video_decoder__restart(g->dec);

    } else if (g->last_command == WUFFS_PLAYER__COMMAND_DRAIN) {
      wuffs_base__video_decoder__drain(g->dec);

    } else if (g->last_command == WUFFS_PLAYER__COMMAND_DECODE) {
      // These are only hints. It does not matter if the codec ignores them.
      wuffs_base__video_decoder__set_quirk_u64(
          g->dec, WUFFS_BASE__QUIRK_SKIP_OUTPUT,
          wuffs_player__policy__skip_output(p));
      wuffs_base__parallel_worker__set_num_workers(
          (wuffs_base__parallel_worker*)g->dec,
          wuffs_player__policy__num_workers(p));

      wuffs_base__status status = wuffs_base__video_decoder__decode_video_frame(
          g->dec, packet, wuffs_player__policy__packet_tag(p), workbuf);
      if (status.repr == NULL) {
        g->frame = wuffs_base__video_decoder__video_frame(g->dec);
      }
      wuffs_player__policy__on_decoded(
          p, wuffs_player__policy__request(p),
          wuffs_player__policy__result_from_status(p, status), g->frame.tag,
          g->frame.frame_index);

    } else {
      return wuffs_base__make_status(NULL);
    }
  }
}

static uint32_t  //
generic_command(const void* s) {
  return ((const generic_player*)s)->last_command;
}

static uint64_t  //
generic_command_time(const void* s) {
  return wuffs_player__policy__command_time(generic_policy(s));
}

static uint32_t  //
generic_command_surface(const void* s) {
  return wuffs_player__policy__command_surface(generic_policy(s));
}

static uint64_t  //
generic_request(const void* s) {
  return wuffs_player__policy__request(generic_policy(s));
}

static uint32_t  //
generic_failure(const void* s) {
  return wuffs_player__policy__failure(generic_policy(s));
}

static wuffs_base__video_frame  //
generic_video_frame(const void* s) {
  return ((const generic_player*)s)->frame;
}

static wuffs_base__range_ii_u64  //
generic_workbuf_len(const void* s) {
  return wuffs_base__video_decoder__workbuf_len(
      ((const generic_player*)s)->dec);
}

static void  //
generic_copy_plane(void* s,
                   uint32_t p,
                   wuffs_base__slice_u8 dst,
                   uint32_t dst_stride,
                   wuffs_base__slice_u8 workbuf) {
  wuffs_base__table_u8 tab = wuffs_base__video_frame__plane(
      &((const generic_player*)s)->frame, p, workbuf);
  for (size_t y = 0; y < tab.height; y++) {
    size_t i = y * dst_stride;
    if ((i > dst.len) || (tab.width > (dst.len - i))) {
      fail(__LINE__, "the picture is too large");
      return;
    }
    memcpy(dst.ptr + i, tab.ptr + (y * tab.stride), tab.width);
  }
}

static void  //
generic_seek(void* s, uint64_t time) {
  wuffs_player__policy__seek(generic_policy(s), time);
}

static void  //
generic_thumbnail(void* s, uint64_t time) {
  wuffs_player__policy__thumbnail(generic_policy(s), time);
}

static void  //
generic_on_packet(void* s, uint64_t request, uint64_t time) {
  wuffs_player__policy__on_packet(generic_policy(s), request, time);
}

static void  //
generic_on_end_of_input(void* s, uint64_t request) {
  wuffs_player__policy__on_end_of_input(generic_policy(s), request);
}

static void  //
generic_on_workbuf_grown(void* s, uint64_t request, bool success) {
  wuffs_player__policy__on_workbuf_grown(generic_policy(s), request, success);
}

static void  //
generic_on_copied(void* s, uint64_t request) {
  wuffs_player__policy__on_copied(generic_policy(s), request);
}

static void  //
generic_on_released(void* s, uint64_t request) {
  wuffs_player__policy__on_released(generic_policy(s), request);
}

static const player_methods generic_methods = {
    generic_step,
    generic_command,
    generic_command_time,
    generic_command_surface,
    generic_request,
    generic_failure,
    generic_video_frame,
    generic_workbuf_len,
    generic_copy_plane,
    generic_seek,
    generic_thumbnail,
    generic_on_packet,
    generic_on_end_of_input,
    generic_on_workbuf_grown,
    generic_on_copied,
    generic_on_released,
};

// ---------------- A shell without devices

typedef struct {
  uint64_t time;
  bool is_key;
  const char* ptr;
  size_t len;
} input_packet;

#define SURFACE_STRIDE 32
#define SURFACE_PLANE_LEN (32 * 16)

typedef struct {
  wuffs_base__video_frame frame;
  uint8_t pixels[3 * SURFACE_PLANE_LEN];
} surface;

static int  //
surface_value(surface* f) {
  return picture_value(&f->frame,
                       wuffs_base__make_slice_u8(f->pixels, sizeof(f->pixels)));
}

typedef struct shell__struct {
  const player_methods* methods;
  void* player;
  const input_packet* packets;
  size_t num_packets;

  // How long the shell needs for a request.
  uint64_t latency;

  // After that many commands (if it is not zero), the user wants something
  // else.
  uint32_t seek_after;
  uint64_t seek_time;
  bool seek_is_thumbnail;

  // The display does not give back the first surface before the end.
  bool keeps_first_surface;

  // Refuse to grow or, for a negative test, pretend that growth succeeded.
  bool refuse_growth;
  bool never_grows;

  // This is only for codecs that have jobs. If the bit number i is set then
  // nobody runs the job number i.
  void (*run_jobs)(struct shell__struct*, uint64_t, wuffs_base__slice_u8);
  uint32_t jobs_left_out;
  uint32_t num_batches;

  trace t;
} shell;

static void  //
paintsession_run_jobs(shell* h,
                      uint64_t request,
                      wuffs_base__slice_u8 workbuf) {
  wuffs_paintsession__session* s = (wuffs_paintsession__session*)h->player;
  size_t len = sizeof__wuffs_paintsession__session();
  wuffs_paintsession__session* copy = NULL;
  for (uint32_t i = wuffs_paintsession__session__num_jobs(s); i > 0; i--) {
    if ((i > 32) || (((h->jobs_left_out >> (i - 1)) & 1) == 0)) {
      if (!copy) {
        copy = (wuffs_paintsession__session*)must_alloc(len);
        memcpy(copy, s, len);
      }
      require_job_success(
          wuffs_paintsession__session__run_job(copy, i - 1, workbuf));
    }
  }
  free(copy);
  wuffs_paintsession__session__on_jobs_done(s, request);
}

static void  //
generic_run_jobs(shell* h, uint64_t request, wuffs_base__slice_u8 workbuf) {
  generic_player* g = (generic_player*)h->player;
  void* copy = NULL;
  for (uint32_t i = wuffs_base__parallel_worker__num_jobs(
           (const wuffs_base__parallel_worker*)g->dec);
       i > 0; i--) {
    if ((i > 32) || (((h->jobs_left_out >> (i - 1)) & 1) == 0)) {
      if (!copy) {
        copy = must_alloc(g->sizeof_dec);
        memcpy(copy, g->dec, g->sizeof_dec);
      }
      require_job_success(wuffs_base__parallel_worker__run_job(
          (wuffs_base__parallel_worker*)copy, i - 1, workbuf));
    }
  }
  free(copy);
  wuffs_player__policy__on_jobs_done(g->policy, request);
}

// shell_run performs commands until there are no more. It has its own time,
// which only moves on when there is nothing else to do.
//
// For every frame that is shown, the trace has the time since the first one and
// the picture's value.
static void  //
shell_run(shell* h) {
  const player_methods* m = h->methods;
  void* s = h->player;
  uint64_t now = 1000000007;

  uint32_t pending_command = WUFFS_PLAYER__COMMAND_END;
  uint64_t pending_request = 0;
  uint64_t pending_until = 0;
  uint32_t pending_surface = 0;

  size_t next_packet = 0;
  buffer packet = {NULL, 0};
  buffer workbuf = {NULL, 0};
  wuffs_base__io_buffer src = wuffs_base__empty_io_buffer();

  surface* surfaces =
      (surface*)must_alloc(WUFFS_PLAYER__NUM_SURFACES * sizeof(surface));
  bool has_start = false;
  uint64_t start = 0;
  uint32_t shown_surface = 0;
  uint64_t shown_request = 0;
  int shown_value = 0;
  uint32_t kept_surface = 0;
  uint64_t kept_request = 0;
  int kept_value = 0;
  uint64_t released_request = 0;

  bool running = true;
  for (uint32_t i = 1; running; i++) {
    if (i > 10000) {
      fail(__LINE__, "there is no end");
      break;
    }

    if ((pending_command != WUFFS_PLAYER__COMMAND_END) &&
        (now >= pending_until)) {
      if (pending_command == WUFFS_PLAYER__COMMAND_READ_PACKET) {
        // Empty packets have no frames or timestamps to remember.
        while ((next_packet < h->num_packets) && !h->packets[next_packet].len) {
          next_packet++;
        }
        if (next_packet < h->num_packets) {
          const input_packet* p = &h->packets[next_packet++];
          buffer_free(&packet);
          buffer_grow(&packet, p->len);
          memcpy(packet.ptr, p->ptr, p->len);
          src = wuffs_base__ptr_u8__reader(packet.ptr, packet.len, true);
          m->on_packet(s, pending_request, p->time);
        } else {
          m->on_end_of_input(s, pending_request);
        }

      } else if (pending_command == WUFFS_PLAYER__COMMAND_RUN_JOBS) {
        if (h->run_jobs) {
          h->num_batches++;
          h->run_jobs(h, pending_request, buffer_slice(&workbuf));
        } else {
          fail(__LINE__, "unexpected jobs");
        }

      } else if (pending_command == WUFFS_PLAYER__COMMAND_GROW_WORKBUF) {
        wuffs_base__range_ii_u64 r = m->workbuf_len(s);
        bool success = !h->refuse_growth && can_grow(&workbuf, r);
        if (success && !h->never_grows) {
          buffer_grow(&workbuf, r.min_incl);
        }
        m->on_workbuf_grown(s, pending_request, success);

      } else {
        surface* dst = &surfaces[pending_surface];
        wuffs_base__video_frame f = m->video_frame(s);
        dst->frame = f;
        dst->frame.cell = 0;
        wuffs_base__video_frame__set_plane(&dst->frame, 3, 0, 0);
        for (uint32_t p = 0; p < 3; p++) {
          uint32_t offset = p * SURFACE_PLANE_LEN;
          wuffs_base__video_frame__set_plane(&dst->frame, p, offset,
                                             SURFACE_STRIDE);
          m->copy_plane(s, p,
                        wuffs_base__make_slice_u8(dst->pixels + offset,
                                                  SURFACE_PLANE_LEN),
                        SURFACE_STRIDE, buffer_slice(&workbuf));
        }
        m->on_copied(s, pending_request);
        // Saying it twice makes no difference.
        m->on_copied(s, pending_request);
      }
      pending_command = WUFFS_PLAYER__COMMAND_END;
    }

    CHECK_STATUS(m->step(s, now, &src, buffer_slice(&workbuf)), NULL);
    uint32_t command = m->command(s);
    switch (command) {
      case WUFFS_PLAYER__COMMAND_END: {
        if (m->failure(s) != WUFFS_PLAYER__FAILURE_NONE) {
          trace_add(&h->t, "failure%" PRIu32 " ", m->failure(s));
        }
        trace_add(&h->t, "end ");
        running = false;
        break;
      }

      case WUFFS_PLAYER__COMMAND_SEEK_INPUT: {
        next_packet = 0;
        for (size_t j = 0; j < h->num_packets; j++) {
          if (h->packets[j].is_key &&
              (h->packets[j].time <= m->command_time(s))) {
            next_packet = j;
          }
        }
        break;
      }

      case WUFFS_PLAYER__COMMAND_READ_PACKET:
      case WUFFS_PLAYER__COMMAND_RUN_JOBS:
      case WUFFS_PLAYER__COMMAND_GROW_WORKBUF:
      case WUFFS_PLAYER__COMMAND_COPY_FRAME: {
        CHECK(pending_command == WUFFS_PLAYER__COMMAND_END);
        pending_command = command;
        pending_request = m->request(s);
        pending_until = now + h->latency;
        pending_surface = m->command_surface(s);
        break;
      }

      case WUFFS_PLAYER__COMMAND_PRESENT: {
        if (shown_request != 0) {
          // Nobody has changed it while it was on the screen.
          CHECK(surface_value(&surfaces[shown_surface]) == shown_value);
          if (h->keeps_first_surface && (kept_request == 0)) {
            kept_surface = shown_surface;
            kept_request = shown_request;
            kept_value = shown_value;
          } else {
            m->on_released(s, shown_request);
          }
          // An old release arrives again.
          m->on_released(s, released_request);
          released_request = shown_request;
          if (released_request == kept_request) {
            released_request = 0;
          }
        }
        shown_surface = m->command_surface(s);
        shown_request = m->request(s);
        shown_value = surface_value(&surfaces[shown_surface]);

        if (!has_start) {
          has_start = true;
          start = now;
        }
        trace_add(&h->t, "%" PRIu64 "=%d ", now - start, shown_value);
        break;
      }

      case WUFFS_PLAYER__COMMAND_WAIT: {
        uint64_t t = m->command_time(s);
        if ((pending_command != WUFFS_PLAYER__COMMAND_END) &&
            (t > pending_until)) {
          t = pending_until;
        }
        if (t == UINT64_MAX) {
          fail(__LINE__, "nothing will ever happen");
          running = false;
        } else if (t > now) {
          now = t;
        }
        break;
      }

      default: {
        fail(__LINE__, "unexpected command");
        running = false;
        break;
      }
    }

    if (i == h->seek_after) {
      trace_add(&h->t, "seek ");
      has_start = false;
      running = true;
      if (h->seek_is_thumbnail) {
        m->thumbnail(s, h->seek_time);
      } else {
        m->seek(s, h->seek_time);
      }
    }
  }

  if (h->keeps_first_surface) {
    CHECK(kept_request != 0);
    CHECK(surface_value(&surfaces[kept_surface]) == kept_value);
  }
  free(surfaces);
  buffer_free(&workbuf);
  buffer_free(&packet);
}

// ---------------- Replays, with two codecs and two kinds of players

static void  //
open_generic(shell* h, wuffs_base__video_decoder* dec, size_t sizeof_dec) {
  generic_player* g = (generic_player*)must_alloc(sizeof(generic_player));
  g->policy = wuffs_player__policy__alloc();
  g->dec = dec;
  g->sizeof_dec = sizeof_dec;
  g->frame = wuffs_base__empty_video_frame();
  g->last_command = WUFFS_PLAYER__COMMAND_END;
  if (!g->policy || !g->dec) {
    exit(1);
  }
  CHECK_STATUS(wuffs_base__video_decoder__configure(
                   g->dec, wuffs_base__empty_slice_u8()),
               NULL);
  h->methods = &generic_methods;
  h->player = g;
}

static void  //
close_shell(shell* h) {
  if (h->methods == &generic_methods) {
    generic_player* g = (generic_player*)h->player;
    free(g->policy);
    free(g->dec);
  }
  free(h->player);
}

// The second picture in the input is the fourth one on the screen.
static const input_packet delta_packets[] = {
    {0, true, BYTES("I\x02\x02\x0A")},     //
    {3000, false, BYTES("P\x05")},         //
    {1000, false, BYTES("B\x01")},         //
    {2000, false, BYTES("B\x02")},         //
    {4000, true, BYTES("I\x02\x02\x32")},  //
    {5000, false, BYTES("P\x01")},
};

static void  //
open_delta(shell* h, bool is_generic, uint64_t latency) {
  memset(h, 0, sizeof(*h));
  if (is_generic) {
    open_generic(
        h, wuffs_deltavideo__decoder__alloc_as__wuffs_base__video_decoder(),
        sizeof__wuffs_deltavideo__decoder());
  } else {
    h->methods = &deltasession_methods;
    h->player = wuffs_deltasession__session__alloc();
    if (!h->player) {
      exit(1);
    }
    CHECK_STATUS(wuffs_deltasession__session__configure(
                     (wuffs_deltasession__session*)h->player,
                     wuffs_base__empty_slice_u8()),
                 NULL);
  }
  h->packets = delta_packets;
  h->num_packets = sizeof(delta_packets) / sizeof(delta_packets[0]);
  h->latency = latency;
}

// The first packet has two frames. The third one also has a hidden picture. The
// fourth one changes the format.
static const input_packet paint_packets[] = {
    {0, true,
     BYTES("F\x05\x03\x08"
           "P\x0A"
           "P\x14")},               //
    {1000, false, BYTES("P\x1E")},  //
    {1500, false,
     BYTES("H\x01"
           "P\x28")},  //
    {2000, true,
     BYTES("F\x0A\x07\x0A"
           "P\x32")},  //
    {2500, false, BYTES("P\x3C")},
};

static void  //
open_paint(shell* h, bool is_generic, uint64_t latency, uint32_t num_workers) {
  memset(h, 0, sizeof(*h));
  if (is_generic) {
    open_generic(
        h, wuffs_paintvideo__decoder__alloc_as__wuffs_base__video_decoder(),
        sizeof__wuffs_paintvideo__decoder());
    h->run_jobs = generic_run_jobs;
    wuffs_player__policy* p = generic_policy(h->player);
    wuffs_player__policy__set_frame_duration(p, 500);
    wuffs_player__policy__set_num_workers(p, num_workers);
  } else {
    wuffs_paintsession__session* s = wuffs_paintsession__session__alloc();
    if (!s) {
      exit(1);
    }
    h->methods = &paintsession_methods;
    CHECK_STATUS(
        wuffs_paintsession__session__configure(s, wuffs_base__empty_slice_u8()),
        NULL);
    h->player = s;
    h->run_jobs = paintsession_run_jobs;
    wuffs_paintsession__session__set_frame_duration(s, 500);
    wuffs_paintsession__session__set_num_workers(s, num_workers);
  }
  h->packets = paint_packets;
  h->num_packets = sizeof(paint_packets) / sizeof(paint_packets[0]);
  h->latency = latency;
}

static void  //
test_replay_delta(void) {
  for (uint32_t i = 0; i < 4; i++) {
    bool is_generic = (i & 1) != 0;
    uint64_t latency = (i & 2) ? 5 : 0;
    shell h;
    open_delta(&h, is_generic, latency);
    h.methods->seek(h.player, 0);
    shell_run(&h);
    CHECK_TEXT(h.t.text, "0=10 1000=13 2000=14 3000=15 4000=50 5000=51 end ");
    close_shell(&h);

    // Decoding starts at the first packet. The first frame that is shown comes
    // from the second one, although the third and the fourth one are skipped.
    open_delta(&h, is_generic, latency);
    h.methods->seek(h.player, 3000);
    shell_run(&h);
    CHECK_TEXT(h.t.text, "0=15 1000=50 2000=51 end ");
    close_shell(&h);
  }
}

static void  //
test_replay_empty_packets(void) {
  input_packet packets[258] = {0};
  packets[0] = delta_packets[0];
  packets[257] = delta_packets[1];
  for (uint32_t i = 0; i < 2; i++) {
    shell h;
    open_delta(&h, i != 0, 0);
    h.packets = packets;
    h.num_packets = 258;
    h.methods->seek(h.player, 0);
    shell_run(&h);
    CHECK_TEXT(h.t.text, "0=10 3000=15 end ");
    close_shell(&h);
  }
}

static void  //
test_replay_paint(void) {
  for (uint32_t i = 0; i < 32; i++) {
    shell h;
    open_paint(&h, (i & 16) != 0, (i & 1) ? 5 : 0, (i & 2) ? 4 : 1);
    h.jobs_left_out = (i & 4) ? 5 : 0;
    h.keeps_first_surface = (i & 8) != 0;
    h.methods->seek(h.player, 0);
    shell_run(&h);
    CHECK_TEXT(h.t.text, "0=10 500=20 1000=30 1500=40 2000=50 2500=60 end ");
    CHECK(h.num_batches == ((i & 2) ? 7u : 0u));
    close_shell(&h);
  }
}

// check_seeks has the user seek after each one of the commands. Whatever was
// going on, all that counts is where the seek went to.
static void  //
check_seeks(int line,
            bool is_paint,
            bool is_generic,
            uint64_t latency,
            uint64_t time,
            bool is_thumbnail,
            const char* want) {
  uint32_t n = 1;
  while (true) {
    shell h;
    if (is_paint) {
      open_paint(&h, is_generic, latency, 4);
    } else {
      open_delta(&h, is_generic, latency);
    }
    h.seek_after = n;
    h.seek_time = time;
    h.seek_is_thumbnail = is_thumbnail;
    h.methods->seek(h.player, 0);
    shell_run(&h);
    close_shell(&h);

    const char* got = strstr(h.t.text, "seek ");
    if (!got) {
      break;
    }
    check_text(line, got, want);
    n++;
  }
  if (n < 20) {
    fail(line, "that was too easy");
  }
}

static void  //
test_replay_seeks(void) {
  for (uint32_t i = 0; i < 4; i++) {
    bool g = (i & 1) != 0;
    uint64_t latency = (i & 2) ? 5 : 0;
    check_seeks(__LINE__, false, g, latency, 4000, false,
                "seek 0=50 1000=51 end ");
    check_seeks(__LINE__, false, g, latency, 3000, false,
                "seek 0=15 1000=50 2000=51 end ");
    check_seeks(__LINE__, false, g, latency, 5000, true, "seek 0=50 end ");
    check_seeks(__LINE__, false, g, latency, 3999, true, "seek 0=10 end ");
    check_seeks(__LINE__, true, g, latency, 2000, false,
                "seek 0=50 500=60 end ");
    check_seeks(__LINE__, true, g, latency, 2200, true, "seek 0=50 end ");
  }
}

static void  //
test_replay_packed(void) {
  static const input_packet packed[] = {
      {0, true, BYTES("I\x01\x01\x0A")},
      {500, false,
       BYTES("P\x06"
             "B\x01"
             "B\x02")},
  };
  for (uint32_t i = 0; i < 2; i++) {
    shell h;
    open_delta(&h, i != 0, 0);
    h.packets = packed;
    h.num_packets = 2;
    if (i) {
      wuffs_player__policy__set_frame_duration(generic_policy(h.player), 500);
    } else {
      wuffs_deltasession__session__set_frame_duration(
          (wuffs_deltasession__session*)h.player, 500);
    }
    h.methods->seek(h.player, 0);
    shell_run(&h);
    CHECK_TEXT(h.t.text, "0=10 500=14 1000=15 1500=16 end ");
    close_shell(&h);
  }
}

static void  //
test_replay_failure(void) {
  static const input_packet bad[] = {
      {0, true,
       BYTES("F\x05\x03\x08"
             "P\x0A"
             "P\x14"
             "F\x02\x02\x0C")},
  };
  for (uint32_t i = 0; i < 2; i++) {
    shell h;
    open_paint(&h, i != 0, 0, 2);
    h.packets = bad;
    h.num_packets = 1;
    h.methods->seek(h.player, 0);
    shell_run(&h);
    CHECK_TEXT(h.t.text, "0=10 500=20 failure1 end ");
    close_shell(&h);
  }
}

static void  //
test_replay_denied(void) {
  for (uint32_t i = 0; i < 2; i++) {
    shell h;
    open_delta(&h, i != 0, 0);
    h.refuse_growth = true;
    h.methods->seek(h.player, 0);
    shell_run(&h);
    CHECK_TEXT(h.t.text, "failure3 end ");
    h.refuse_growth = false;
    h.methods->seek(h.player, 0);
    shell_run(&h);
    CHECK_TEXT(
        h.t.text,
        "failure3 end 0=10 1000=13 2000=14 3000=15 4000=50 5000=51 end ");
    close_shell(&h);
  }
}

static void  //
test_replay_no_memory(void) {
  for (uint32_t i = 0; i < 2; i++) {
    shell h;
    open_delta(&h, i != 0, 0);
    h.never_grows = true;
    h.methods->seek(h.player, 0);
    shell_run(&h);
    CHECK_TEXT(h.t.text, "failure1 end ");
    close_shell(&h);
  }
}

// ----------------

static const struct {
  const char* name;
  void (*func)(void);
} tests[] = {
    {"planes", test_planes},
    {"video_frame_defaults", test_video_frame_defaults},
    {"audio_frame", test_audio_frame},

    {"reordered_frames", test_reordered_frames},
    {"packed_order", test_packed_order},
    {"reorder_limit", test_reorder_limit},
    {"several_frames_from_one_packet", test_several_frames_from_one_packet},
    {"reader_positions", test_reader_positions},
    {"suspend_and_grow", test_suspend_and_grow},
    {"suspend_and_restart", test_suspend_and_restart},
    {"delayed_before_growth", test_delayed_before_growth},
    {"suspend_and_do_nothing", test_suspend_and_do_nothing},
    {"tags", test_tags},
    {"configure", test_configure},
    {"drain", test_drain},
    {"drain_after_suspend", test_drain_after_suspend},
    {"restart", test_restart},
    {"damaged_packets", test_damaged_packets},
    {"skip_output", test_skip_output},

    {"workbuf_before_delayed_frame", test_workbuf_before_delayed_frame},
    {"wrong_workbuf", test_wrong_workbuf},
    {"picture_sizes", test_picture_sizes},
    {"formats", test_formats},
    {"held_frames", test_held_frames},
    {"restart_with_held_frame", test_restart_with_held_frame},
    {"exhausted_cells", test_exhausted_cells},
    {"held_frame_and_new_format", test_held_frame_and_new_format},

    {"jobs", test_jobs},
    {"jobs_are_separate", test_jobs_are_separate},
    {"release_during_jobs", test_release_during_jobs},
    {"worker_copy_id", test_worker_copy_id},
    {"independent_workers", test_independent_workers},
    {"independent_worker_bad_inputs", test_independent_worker_bad_inputs},
    {"restart_with_pending_jobs", test_restart_with_pending_jobs},
    {"drain_with_pending_jobs", test_drain_with_pending_jobs},

    {"audio_blocks", test_audio_blocks},
    {"audio_drain_after_suspend", test_audio_drain_after_suspend},
    {"audio_damaged_successor", test_audio_damaged_successor},
    {"audio_trim", test_audio_trim},
    {"audio_precision", test_audio_precision},
    {"audio_channels", test_audio_channels},
    {"audio_configure", test_audio_configure},
    {"audio_restart", test_audio_restart},

    {"policy_seek_during_decode", test_policy_seek_during_decode},
    {"policy_releases", test_policy_releases},
    {"policy_old_tags", test_policy_old_tags},
    {"policy_tag_epoch", test_policy_tag_epoch},
    {"policy_equal_times", test_policy_equal_times},
    {"policy_results", test_policy_results},
    {"policy_skip_output", test_policy_skip_output},

    {"replay_delta", test_replay_delta},
    {"replay_empty_packets", test_replay_empty_packets},
    {"replay_paint", test_replay_paint},
    {"replay_seeks", test_replay_seeks},
    {"replay_no_memory", test_replay_no_memory},
    {"replay_packed", test_replay_packed},
    {"replay_failure", test_replay_failure},
    {"replay_denied", test_replay_denied},
};

int  //
main(int argc, char** argv) {
  size_t n = sizeof(tests) / sizeof(tests[0]);
  for (size_t i = 0; i < n; i++) {
    test_name = tests[i].name;
    tests[i].func();
  }
  if (num_failures != 0) {
    printf("FAIL: %d\n", num_failures);
    return 1;
  }
  printf("PASS: %d tests\n", (int)n);
  return 0;
}
