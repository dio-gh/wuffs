# Grouping Video Views

A player showing one picture at a time can use the [video decoder](video-decoders.md)
directly. The [spatial example](../../example/media/spatial/policy.wuffs) adds
an optional description of which pictures to show together. It has no renderer.

## Which pictures go together?

Each output is identified within its stream by `tag`, `frame_index` and
`layer`. Simultaneous layers from the same packet share the first two
numbers. A layer number is codec-specific. It says nothing about which eye
a view is for or in which order the decoder returns the views.

For example, one stream might return layer 9 and then layer 2, both with
tag 20 and frame index 0. If the container declares layer 2 to be the left
view, the player can put layer 2 first. Without a declaration both roles
remain unspecified. Independent streams have distinct source numbers even
when their tags agree. A decoder of dependent layers handles prediction
before the player groups its outputs.

Save each packet's view descriptions when reading it. A delayed frame needs
the description associated with its source and tag, which may have changed
since then. Use the container's grouping and ordering rules to pair tracks.
Equal times alone cannot identify a pair. This example leaves packet lookup
and track synchronization to its caller.

## One presentation

1. Call `begin` with the current epoch, number of views, presentation time,
   duration and projection number. Time and duration are in flicks, as in the
   [example player](../../example/media/player/policy.wuffs). A duration of
   zero means unknown. The projection number names immutable metadata held
   by the caller, or zero for none. Save the returned request number.
2. Call `expect` for each index. Supply a non-zero source number, packet tag,
   frame index, layer, role, origin, view ID, content and rectangle. A role
   other than unspecified needs an origin identifying the container, coded
   video or user. A named view can have ID zero. The first entry is the
   default color view. An auxiliary entry, such as depth, must match exactly
   one color entry by role and view ID.
3. Call `accept` with that request, index, source, allocation number, picture
   number and decoded frame. Frames can arrive in any order. A mismatched
   source, tag, frame index or layer fails without replacing a view.
4. Call `present`. A non-zero result identifies one complete presentation.
   Schedule the entire group once at its `time`. Read the description using
   the presentation number. Keep it until the last reader finishes, then call
   `release`. A second presentation needs a new request even when it shows
   the same pixels. Releasing a number twice has no effect.

For two views packed side by side in a 10 by 4 frame, use the same frame and
pixel storage for both entries. The rectangles run from (0, 0) to (5, 4)
and from (5, 0) to (10, 4). Coordinates refer to the visible frame and exclude
the end point. These are display rectangles. An odd boundary need not fall on
a chroma sample boundary. Access pixels through the original frame's checked
planes. Recompute the rectangles when the dimensions change. The caller
handles any orientation or change of pixel aspect ratio required by packing.

## Lifetime and limits

Use one controller thread. Give each work buffer a unique non-zero allocation
number. Assign a non-zero picture number each time a cell is written. Keep
that number for repeated displays of the same pixels. The caller must ensure
the frame really belongs to the allocation and that the numbers identify the
promised contents.

After accepting a frame and before decoding again, pass `held_cells(allocation)`
to that decoder as `QUIRK_HELD_FRAMES`. Refresh it after a release or cancellation.
This includes unfinished groups. When sending commands to another process,
include the mask with the decode command. Check the allocation and plane
bounds against the recipient's mapping. If the decoder cannot hold frames, copy them
into player-owned storage first. Keep each allocation alive until its mask
is zero and all decoder work using it has finished.

At most four groups can be live, one unfinished. Zero from `begin` or `present`
means failure. Wait for a release if full. If a partner is missing or the
decoder needs a cell held by the unfinished group, use `cancel` to drop that
group. Never fill in a missing view with one from an earlier group.

On a seek or change of configuration call `restart` to
cancel unfinished work and advance the epoch. Finish any wanted delayed output
of the old configuration first. Published groups retain their original
metadata. Keep the policy until `is_empty` and discard stale messages before
starting a new policy. Numbers are local to one policy lifetime.

The [portable test](../../test/c/example/media/spatial.c) exercises packed
views, separate layers and a seek with a live presentation.
