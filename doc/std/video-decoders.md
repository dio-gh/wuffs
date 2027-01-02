# Video Decoders

Regardless of the video format, every Wuffs video decoder implements the
`base.video_decoder` interface. This document gives
`wuffs_base__video_decoder__foo_bar` examples. Callers that know the format in
advance can also call the `wuffs_etc__decoder__foo_bar` functions directly.

This interface is new and not stable yet.

A video decoder turns packets into frames. A packet is what a container format
(e.g. Matroska or MP4) stores as one unit. It usually holds one compressed
picture. A frame is a decoded picture, together with a description of it.

Packets and frames do not match one-to-one. A packet can contain several
pictures, or a hidden picture that only exists because later pictures refer to
it. Some formats store pictures in an order that differs from the order that
they are shown in. Decoders return frames in presentation order. A presentation
can have several layers. Their order within a presentation is unspecified.

Parsing containers is not part of a video decoder. Neither are time, sound,
color conversion or threads.

Like image decoders, video decoders reject a width or height that is above
`0xFF_FFFF = 16_777215` pixels.


## Decoding

This loop decodes a whole stream, whatever the format is:

```
wuffs_base__video_decoder* dec = etc;
wuffs_base__slice_u8 config = etc;  // Empty if the format permits it.
if (wuffs_base__video_decoder__configure(dec, config).repr != NULL) {
  return;  // Report the configuration error.
}
wuffs_base__slice_u8 workbuf = wuffs_base__empty_slice_u8();
wuffs_base__io_buffer src = wuffs_base__empty_io_buffer();
uint64_t tag = 0;

while (true) {
  wuffs_base__status status = wuffs_base__video_decoder__decode_video_frame(
      dec, &src, tag, workbuf);

  if (status.repr == NULL) {
    wuffs_base__video_frame f = wuffs_base__video_decoder__video_frame(dec);
    // Convert or copy the frame's planes. Its pixels are in the workbuf. The
    // next decode_video_frame call might overwrite them.

  } else if ((status.repr == wuffs_base__note__no_frame_yet) ||
             (status.repr == wuffs_base__note__bad_data_skipped)) {
    // Call again.

  } else if (status.repr == wuffs_base__note__end_of_packet) {
    // Load the next non-empty packet into src. If there is none, leave src
    // empty and call wuffs_base__video_decoder__drain(dec).
    if (src.meta.ri < src.meta.wi) {
      tag++;
      // Remember the packet's time under this tag.
    }

  } else if (status.repr == wuffs_base__note__end_of_data) {
    break;

  } else if (status.repr == wuffs_base__suspension__short_workbuf) {
    wuffs_base__range_ii_u64 r = wuffs_base__video_decoder__workbuf_len(dec);
    if ((r.min_incl > r.max_incl) || (r.min_incl <= workbuf.len)) {
      break;
    }
    // Grow to r.min_incl bytes and keep the contents. Stop if that exceeds
    // the allocation limit or the allocation fails.

  } else {
    // This is an error or something that this program does not know. Calling
    // again does not help.
    break;
  }
}
```

An empty read between packets usually gives `"@end of packet"`. It can also
return delayed frames or, while draining, `"@end of data"`. Skip empty packets
from the container without assigning a new tag.

The `src` argument holds exactly one packet or, after the first call, what is
left of it. A decoder never asks for the rest of a packet. If something is
missing then the packet is damaged. It does not matter whether `src` is closed
or what its position in the stream is.

A non-empty packet starts on the first call, even if it suspends before
consuming a byte. Keep using its tag until `"@end of packet"`, or until
`"@end of data"` if draining in the middle of the packet. Even with an empty
`src`, there might be another frame. Changing the tag too early is an error.


## Statuses

These are all of the possible results of a `decode_video_frame` call:

- `ok` means that there is a frame. The `video_frame` method returns it.
- `"@no frame yet"` means that a picture was decoded or passed over, but that
  there is no frame to return, e.g. because the picture is hidden.
- `"@bad data skipped"` means that something was damaged. Decoding continues.
- `"@end of packet"` means that the packet is used up.
- `"@end of data"` means that all frames were returned. This only happens after
  calling `drain`.
- `"$short workbuf"` means that the work buffer is too short.
- `"$pending jobs"` and `"$too many held frames"` only happen if the caller has
  opted in to jobs or to held frames, see below.
- An error is permanent, like for every other
  [coroutine](/doc/note/coroutines.md). The decoder has to be
  [re-initialized](/doc/note/initialization.md) and configured before it can
  be used again. A new decoder has no record of existing readers. Give it a
  separate buffer if any are still using the old one.

A call decodes at most one picture. A decoder can offer consecutive batches
of jobs. It cannot keep asking for the same resources without progress. For
example,
passing the same work buffer again after a `"$short workbuf"` leads to a `"#bad
workbuf length"` error.


## Frames

A `wuffs_base__video_frame` consists of numbers. It has no pointers and it can
be copied and kept. The pixels themselves are in the work buffer, until the next
`decode_video_frame` call. `wuffs_base__video_frame__plane(&f, p, workbuf)`
returns a view of the p'th plane.

Every frame describes itself, since anything can change in the middle of a
stream:

- The pixel format and the chroma subsampling. The [Pixel
  Formats](/doc/note/pixel-formats.md) note says how samples with more than 8
  bits are stored.
- The width and height of the visible part, in pixels. A plane's width is in
  bytes, and it is rounded up if the plane is subsampled.
- The shape of a pixel, as a ratio. It is 1:1 if it is not known.
- The `cicp` number holds four Coding-Independent Code Points (ITU-T H.273):
  color primaries, transfer function, matrix coefficients and, in the low byte,
  the full range flag.

These flags can be set. Callers should ignore those that they do not know.

- `WUFFS_BASE__VIDEO_FRAME_FLAGS__DEGRADED` means that the picture differs from
  what the encoder intended. It, or something that it depends on, was damaged or
  comes from before a `restart`.
- `WUFFS_BASE__VIDEO_FRAME_FLAGS__INTERLACED` means that the odd and the even
  rows were captured at different times. Both fields are in the same frame.
- `WUFFS_BASE__VIDEO_FRAME_FLAGS__BOTTOM_FIELD_FIRST` means that the bottom field
  is the earlier one.
- `WUFFS_BASE__VIDEO_FRAME_FLAGS__RANGE_PRESENT` means that the video itself says
  whether it uses the full range. Otherwise, a full range flag of zero is just a
  default and the container might know better.


## Tags and Time

The caller gives each non-empty packet a distinct tag. A frame's `tag` says
which packet it came from. Its `frame_index` counts presentations from that
packet, starting at zero in display order. Hidden pictures do not count.
Skipping output preserves the indices of the remaining pictures. For example,
if a packet holds a reference picture followed by two B pictures that must
be shown before it, the two B pictures have indices 0 and 1, the reference
picture 2. A player with a fixed frame duration can multiply that duration by
the index and add the packet's presentation time. Check for overflow.

Several layers of one presentation from the same packet share the same tag
and index. Each has a distinct `layer`, an opaque 32-bit number assigned by
the decoder. A single-layer decoder can leave it at zero. Calling `set`
clears it. Use `set_layer` afterwards. Leave `reserved` zero. Neither a layer
number nor return order implies which eye a view is for. Grouping across
packets or streams requires more information. See
[Grouping Video Views](/doc/std/spatial-video.md).

The recommended tag increases by one per non-empty packet. A decoder must
return a delayed frame no later than the end of the 128th subsequent non-empty
packet. Count even damaged packets. Empty input, including a continuation or
drain call, never gets a new tag. If a format cannot meet this bound, its
decoder must report the unsupported stream before exceeding it.

The example player stores the last 256 timestamps, indexed by the low 8 bits
of each tag. It also tracks how many entries are valid, up to 256. At a
`restart`, clear this count and keep numbering packets. Before looking up a
frame, subtract its tag from the current tag with unsigned 64-bit arithmetic.
Reject a difference greater than or equal to the count. Otherwise a stale
frame from a previous seek can look like a current one.

Two packets can have the same time. Keep a packet's time and a snapshot of
its container and side data together, keyed by source and tag. Save them
when reading the packet. By the time a delayed frame comes out, the current
values can belong to a newer packet. Start a new lifetime for these tables
and any side parser on a seek. Keep old results out by checking the source,
instance and tag, including the full tag when using a table with gaps.


## Work Buffer

For most other decoders, a [work buffer](/doc/glossary.md#work-buffer) is just
scratch space. Here, it also holds the pictures that later pictures refer to and
the frames that are returned.

The caller therefore has to pass the same contents to every call. Between two
calls, the buffer can be moved or be made longer if its contents are kept, like
`realloc` does. Do not write to it and do not share it between decoders. As a
debugging aid, a decoder might return `"#bad workbuf contents"` if it notices
that something is wrong. It does not always notice.

How long the buffer has to be is not known in advance and can change with every
packet. The `workbuf_len` method can be called at any time. Its `min_incl` is
what the next call needs, as far as the decoder knows. It can be very large for
a malicious input, so compare it with a limit before allocating anything.
Keep the old contents even across `configure`. A delayed frame can still
need them, even if the new format is smaller. Given the previous buffer, the
decoder returns finished frames that are due before asking for more space
for a later picture. Before a fatal stream error, return all finished frames.
This does not apply to caller errors such as a corrupted work buffer.


## Beginning, Seeking and Ending

- `configure` starts a new stream. It takes the configuration record that some
  containers store separately from the packets. The decoder's documentation says
  what it accepts. Passing an empty slice means that there is none. This is not
  allowed in the middle of a packet. If it fails, nothing changes. Call it
  before the first packet. A successful call can leave a delayed frame of the
  preceding stream to be returned on the next decode.
- `restart` says that the next packet does not follow the previous one, e.g.
  after seeking. Join all workers first. Drop pending frames, the current
  packet and any outstanding request for more memory or free cells. This is
  how to abandon a suspended decode if allocation fails. Keep the last
  successful configuration, quirks, worker count and held cells. Parameter
  changes from packets after that configuration do not carry over. Worker
  copy IDs must still be fresh.
- `drain` says that there are no more packets for now. The decoder finishes the
  current packet, returns all of the frames that it still holds back and then
  returns `"@end of data"`. Keep passing the remainder of an open packet,
  even after a suspension. When draining between packets, pass empty input.
  Further empty calls still give `"@end of data"` until the next non-empty
  packet, successful `configure` or `restart`. Draining closes the current
  presentation group. A later packet cannot insert a picture before one
  already returned. For example, deltavideo reports `"@bad data skipped"`
  for a late B picture and can still use the last P picture as a reference.

After a `restart`, frames that depend on something that is missing are either
not returned or marked as degraded.


## Skipping Output

If `WUFFS_BASE__QUIRK_SKIP_OUTPUT` is non-zero then the caller does not want the
frames of the packets that it passes. This can be faster, e.g. between a key
frame and the frame that a user is seeking to. Other packets' frames do not
change.

Only set it for a packet if you know that all of its frames are unwanted, e.g.
because of the packet's time. Counting packets is not enough, since frames can
be returned in a different order.

This is only a hint. Decoders that do not support it return `"#unsupported
option"`, which can be ignored.


## Held Frames

A frame's pixels are usually valid until the next `decode_video_frame` call. If
that is not enough and copying them is too slow, set
`WUFFS_BASE__QUIRK_HELD_FRAMES` to a bit set of cells. A cell is a part of the
work buffer that has room for one picture. A frame's `cell` is a number between
0 and 63. If the n'th bit is set then the decoder does not write to cell number
n. Another thread can read it while decoding goes on.

If there is no cell left, `decode_video_frame` returns `"$too many held
frames"`. Check both ends of `workbuf_len`. If `min_incl > max_incl` then no
work buffer is long enough. Wait until a reader releases a cell, update the
mask, then resume with the same tag and remaining input. If the range is
non-empty, growing the buffer is another option. A format change may require
several releases followed by growth.
If the display only gives back a cell when it receives another picture,
waiting for it can deadlock. Copy or grow instead, or abandon the decode.

Count readers separately for each allocation and cell. Clear a bit only
after the last reader of that cell has finished. To grow while readers are
active, copy to a new buffer and keep the old allocation alive until its last
reader finishes. Never move a buffer or change the mask while jobs run.
After the join, update the mask before resuming the decoder. Only hold
cells of returned frames that are still valid. A restart preserves all
such holds. Identify each release by the presentation that acquired it.

Decoders that do not support this return `"#unsupported option"`. Copy the frame
instead.


## Jobs

Wuffs has no threads, but a decoder can divide its work into jobs, for the
caller to run on several threads. Such a decoder also implements the
`base.parallel_worker` interface. For a decoder without this interface,
`num_jobs` returns zero. Only call `run_job` for a pending job.

- Call `set_num_workers` with the number of threads. Without this call, there
  are no jobs.
- Each `"$pending jobs"` starts a new batch. Ask the original decoder for
  `num_jobs` every time. Number jobs from zero for this batch.
- Keep the original unchanged through the join. Copy the complete decoder
  with `memcpy` once per participating thread before its first job. An idle
  thread needs no copy.
- Each thread calls `run_job` on its own copy, with the original work buffer.
  Each job number is used at most once, in any order.
- Join all workers, including on failure or cancellation. On success, resume
  `decode_video_frame` on the original. It finishes any jobs that were never
  started, even if all jobs were omitted. Only the original can deliver a frame.

Close dispatch before joining. Count threads still copying the original as
participants. A late worker must not start a copy or a job for a closed
batch. Use a distinct batch number for queued work. A decoder using job
completion marks must clear or invalidate old marks before every batch,
including the first batch with a reused buffer.

A job that started and failed is different from an omitted job. Stop
dispatching and join all workers. The safe default is to abandon the packet
with `restart`. If a decoder supports recovery, follow its instructions.
After a partial in-place write, the decoder must discard the affected result
or mark it invalid and report failure when resumed. Never repeat an in-place
filter on a partially filtered region or use its contents for a frame.

Calling another method, changing the packet or changing the work buffer
while a job is running has undefined behavior, as for any other
[data race](/doc/note/memory-safety.md).

### Optional worker copy reuse

A fresh copy always works. To save copies across consecutive batches, ask the
original decoder for `get_quirk_u64(WUFFS_BASE__QUIRK_WORKER_COPY_ID)` at
each `"$pending jobs"`. This is a read-only hint. Zero, including an unknown
key, means to make fresh copies for this batch and discard them after joining.
Callers that always do this can skip the query.

A non-zero ID identifies a set of compatible copies. It says nothing about
the current job numbers or their results. In particular, two consecutive
batches with the same ID can have different jobs. A caller that queues work
must track each batch separately and reject stale completions.

- Keep a copy only for this live decoder, packet and work buffer. Check the
  ID at **every** intervening batch, including one where no worker runs.
  If the ID is unchanged and non-zero, a worker can reuse its own copy even
  if it sat out one or more batches. Copy on first use. Never run two jobs
  simultaneously on the same copy.
- Discard all copies after joining if a job failed or was cancelled. Discard
  output from abandoned work. A decoder error still requires re-initialization.
- Also discard on a missed query, a changed or zero ID, any decode result
  other than `"$pending jobs"`, `drain`, `restart`, `configure`, a worker count
  or quirk change (including the held mask), or a change to the work buffer's
  address or length. Re-initializing or replacing a decoder starts a new
  lifetime even at the same address. No copy crosses that boundary.

Decoder authors must ensure that every permitted copy can run any current
job exactly as a fresh copy would, regardless of earlier assignments.
Publish all changing inputs before dispatch and keep them read-only until
the join. When older copies become incompatible, issue a new ID. Never
reissue a retired non-zero ID during the decoder's lifetime, even after
restart. Return zero permanently if the counter runs out.

The `M` unit in [paintvideo](/example/media/paintvideo) uses one batch per
plane. The decoder writes the copy ID and plane number into the work buffer.
Even a copy from the first plane can paint the third without having painted
the second. The example detects some stale copies, but callers must still
follow the lifetime rules above.

### Optional independent workers

Some decoders can describe a whole job in the work buffer. At
`"$pending jobs"`, ask the original decoder for
`get_quirk_u64(WUFFS_BASE__QUIRK_INDEPENDENT_WORKERS)`. Only the value
**1** permits an independently initialized worker for this batch.
Other values, including an unknown key, give no such permission. The
ordinary fresh-copy path always works. A caller using that path can
skip both queries.

- Use the exact same concrete decoder type and library build as the
  original. Allocate a separate object per participating thread with
  that type's `alloc`, or initialize it with the default flags. Do not copy
  the original into this object. If a caller does not know how to construct
  the concrete type, it cannot use this option.
- Dedicate each object to this original decoder and work buffer. Call only
  `run_job` on it. It needs no packet, configuration, worker count or quirk
  settings. Obtain the job count and the permission from the original for
  each batch you dispatch. A worker can sit out any number of jobs, batches
  or pictures. It can resume at a later batch that grants permission, even
  after a format change.
- Join every batch as usual. Discard these workers after any failure or
  cancellation, before `restart`, `configure`, re-initializing or replacing
  the original, or changing the work buffer's allocation or length. Update
  held cells only after joining. New permissions must reflect those changes.
  Keep independently initialized workers separate from copies. A copy ID
  never grants this permission.

The decoder must make each job independent of previous assignments. A
worker can keep private scratch but must obtain all changing inputs from
the current batch. Publish them before dispatch, keep them read-only until
the join and check their bounds before use. The caller is responsible for
batch identity and for keeping stale jobs out, even when reusing the same
address. Only the original publishes a frame.

The `I` unit in [paintvideo](/example/media/paintvideo) grants permission
only when using cell zero. Its location is fixed, so the original needs
just four bytes to describe the format, width, height and sample value.
If the caller holds cell zero, use a copy or let the original do the work.


## Writing a Decoder

Two examples decode made-up formats:
[example/media/deltavideo](/example/media/deltavideo) has pictures that depend
on each other and are returned in a different order,
[example/media/paintvideo](/example/media/paintvideo) has planar and high bit
depth pictures, held frames and jobs. They share a structure:

- `decode_video_frame` is a loop. The only thing that follows a `yield?` is a
  `continue`. The next call can have a different packet, tag and work buffer, and
  `restart` might have been called in between.
- Each iteration checks the packet tag and the work buffer length. It
  then returns a frame that is due, decodes a picture, reads some input or
  reports the end of the packet, in that order.
- Reading a picture's compressed data and decoding it are separate steps. A
  picture that is waiting for a longer work buffer is not lost, even if there is
  no more input.
- A suspended private coroutine cannot be cancelled. Do not call one with a
  truncated packet unless its receiver is a separate struct that can be reset.
- Never return pixels that the decoder did not write. Fill in what is missing.
- A job writes only to bytes that no other job reads or writes. Explain in a
  comment why this is so. If a job might have been interrupted, only run it again
  if it gives the same result regardless of what it has already written. A filter
  that works in-place does not.


## API Listing

In Wuffs syntax, the `base.video_decoder` methods are:

- `configure!(config: roslice u8) status`
- `decode_video_frame?(src: io_reader, tag: u64, workbuf: slice u8)`
- `drain!()`
- `get_quirk_u64(key: u32) u64`
- `restart!()`
- `set_quirk_bytes!(key: u32, value: roslice u8) status`
- `set_quirk_u64!(key: u32, value: u64) status`
- `video_frame() video_frame`
- `workbuf_len() range_ii_u64`

The `base.parallel_worker` methods are:

- `num_jobs() u32`
- `run_job!(job: u32, workbuf: slice u8) status`
- `set_num_workers!(n: u32)`


## Implementations

There are none in the standard library yet.


## Examples

- [example/media/deltavideo](/example/media/deltavideo)
- [example/media/paintvideo](/example/media/paintvideo)
- [example/media/player](/example/media/player) decides what a video player does
  next. It is written in Wuffs and does not know what the video format is.
- [example/media/deltasession](/example/media/deltasession) and
  [example/media/paintsession](/example/media/paintsession) connect that player
  with one of the decoders.
- [test/c/example/media/player.c](/test/c/example/media/player.c) has a C program
  that does the same for any `wuffs_base__video_decoder`.


## Related Documentation

- [Audio Decoders](/doc/std/audio-decoders.md)
- [Grouping Video Views](/doc/std/spatial-video.md)
- [I/O (Input / Output)](/doc/note/io-input-output.md)
- [Pixel Formats](/doc/note/pixel-formats.md)
- [Pixel Subsampling](/doc/note/pixel-subsampling.md)
- [Quirks](/doc/note/quirks.md)

See also the general remarks on [Wuffs' standard library](/doc/std/README.md).
