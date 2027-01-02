// Copyright 2027 The Wuffs Authors.
//
// Licensed under the Apache License, Version 2.0 <LICENSE-APACHE or
// https://www.apache.org/licenses/LICENSE-2.0> or the MIT license
// <LICENSE-MIT or https://opensource.org/licenses/MIT>, at your
// option. This file may not be copied, modified, or distributed
// except according to those terms.
//
// SPDX-License-Identifier: Apache-2.0 OR MIT

// From the root of the repository:
//   wuffs gen base example/media/spatial
//   cc -Wall -std=c99 test/c/example/media/spatial.c && ./a.out

#include <stdio.h>
#include <stdlib.h>

#define WUFFS_IMPLEMENTATION
#define WUFFS_CONFIG__MODULES
#define WUFFS_CONFIG__MODULE__BASE__CORE
#define WUFFS_CONFIG__MODULE__SPATIAL
#include "../../../../gen/c/wuffs-example-media-spatial.c"

#define CHECK(expr)                        \
  do {                                     \
    if (!(expr)) {                         \
      printf("FAIL: line %d\n", __LINE__); \
      return 1;                            \
    }                                      \
  } while (0)

#define POLICY(name) wuffs_spatial__policy__##name

int  //
main(void) {
  wuffs_spatial__policy* p = POLICY(alloc)();
  CHECK(p && POLICY(is_empty)(p));

  // Two views share one frame. Only its description is needed here.
  wuffs_base__video_frame f;
  wuffs_base__video_frame__set(&f, 19, 0, WUFFS_BASE__PIXEL_FORMAT__YCBCR,
                               WUFFS_BASE__PIXEL_SUBSAMPLING__420, 10, 4, 0);
  wuffs_base__video_frame__set_cell(&f, 3);
  uint64_t epoch = POLICY(epoch)(p);
  uint64_t g = POLICY(begin)(p, epoch, 2, 1000, 10, 73);
  CHECK(g);
  CHECK(POLICY(expect)(p, g, 0, 7, 19, 0, 0, WUFFS_SPATIAL__VIEW_RIGHT,
                       WUFFS_SPATIAL__ORIGIN_CONTAINER, 0,
                       WUFFS_SPATIAL__CONTENT_COLOR, 0, 0, 5, 4));
  CHECK(POLICY(expect)(p, g, 1, 7, 19, 0, 0, WUFFS_SPATIAL__VIEW_LEFT,
                       WUFFS_SPATIAL__ORIGIN_CONTAINER, 0,
                       WUFFS_SPATIAL__CONTENT_COLOR, 5, 0, 10, 4));
  CHECK(POLICY(accept)(p, g, 1, 7, 42, 91, f));
  CHECK(!POLICY(present)(p, g));
  CHECK(POLICY(held_cells)(p, 42) == 8);

  // A different source and a different version of the same cell both fail.
  CHECK(!POLICY(accept)(p, g, 0, 8, 42, 91, f));
  CHECK(!POLICY(accept)(p, g, 0, 7, 42, 92, f));
  CHECK(POLICY(accept)(p, g, 0, 7, 42, 91, f));
  uint64_t ticket = POLICY(present)(p, g);
  CHECK(ticket && (POLICY(count)(p, ticket) == 2));
  CHECK(POLICY(bounds)(p, ticket, 1).min_incl_x == 5);

  // A seek retires outstanding requests and preserves published views.
  CHECK(POLICY(restart)(p));
  CHECK(!POLICY(begin)(p, epoch, 1, 1000, 0, 0));
  CHECK(POLICY(projection)(p, ticket) == 73);
  CHECK(POLICY(held_cells)(p, 42) == 8);

  // Two layers of one packet share a source, tag, frame index and time.
  // Layer 9 arrives before layer 2. Neither number assigns an eye.
  g = POLICY(begin)(p, POLICY(epoch)(p), 2, 1000, 10, 0);
  CHECK(g);
  CHECK(POLICY(expect)(p, g, 0, 7, 20, 0, 2, WUFFS_SPATIAL__VIEW_UNSPECIFIED,
                       WUFFS_SPATIAL__ORIGIN_NONE, 0,
                       WUFFS_SPATIAL__CONTENT_COLOR, 0, 0, 10, 4));
  CHECK(POLICY(expect)(p, g, 1, 7, 20, 0, 9, WUFFS_SPATIAL__VIEW_NAMED,
                       WUFFS_SPATIAL__ORIGIN_VIDEO, 21,
                       WUFFS_SPATIAL__CONTENT_COLOR, 0, 0, 10, 4));
  wuffs_base__video_frame__set(&f, 20, 0, WUFFS_BASE__PIXEL_FORMAT__YCBCR,
                               WUFFS_BASE__PIXEL_SUBSAMPLING__420, 10, 4, 0);
  wuffs_base__video_frame__set_cell(&f, 3);
  wuffs_base__video_frame__set_layer(&f, 9);
  CHECK(!POLICY(accept)(p, g, 0, 7, 43, 92, f));
  CHECK(!POLICY(held_cells)(p, 43));
  CHECK(POLICY(accept)(p, g, 1, 7, 43, 92, f));
  CHECK(!POLICY(present)(p, g));
  wuffs_base__video_frame__set_layer(&f, 2);
  wuffs_base__video_frame__set_cell(&f, 4);
  CHECK(POLICY(accept)(p, g, 0, 7, 43, 93, f));
  uint64_t next = POLICY(present)(p, g);
  CHECK(next && (next != ticket) && (POLICY(count)(p, next) == 2));
  CHECK(POLICY(time)(p, next) == POLICY(time)(p, ticket));
  CHECK(POLICY(duration)(p, next) == 10);
  CHECK(POLICY(frame)(p, next, 0).layer == 2);
  CHECK(POLICY(frame)(p, next, 1).layer == 9);
  CHECK(POLICY(role)(p, next, 0) == WUFFS_SPATIAL__VIEW_UNSPECIFIED);
  CHECK(POLICY(view_id)(p, next, 1) == 21);
  CHECK(POLICY(frame)(p, ticket, 0).layer == 0);
  POLICY(release)(p, ticket);
  POLICY(release)(p, ticket);
  CHECK(!POLICY(count)(p, ticket));
  CHECK(!POLICY(held_cells)(p, 42));
  CHECK(POLICY(held_cells)(p, 43) == 24);
  POLICY(release)(p, next);
  CHECK(POLICY(is_empty)(p));
  free(p);
  puts("PASS");
  return 0;
}
