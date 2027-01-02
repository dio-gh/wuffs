# Audio Decoders

Regardless of the audio format, every Wuffs audio decoder implements the
`base.audio_decoder` interface. It works like the one for [video
decoders](/doc/std/video-decoders.md), including the loop, the statuses, tags,
the work buffer and the `configure`, `restart` and `drain` methods. This document
only lists what is different.

This interface is new and not stable yet.

The key method is called `decode_audio_frame` instead of `decode_video_frame`. It
returns a block of samples at a time, whose length depends on the format. A
packet can contain several blocks. The `audio_frame` method returns a description
of the newest one.


## Samples

There is only one sample format: signed 32-bit integers, stored as little-endian
regardless of the CPU. The channels are interleaved.

The full range is always used, whatever the original bit depth is. For example, a
16-bit source's samples are multiplied by 65536. No precision is lost.
`bits_per_sample` says how many of the high bits are meaningful. A caller that
only wants 16 bits can drop the low half of each sample, but should think about
dithering if `bits_per_sample` is greater than 16.

Lossy formats can produce samples that are louder than the maximum. These are
clipped.

`wuffs_base__audio_frame__samples(&f, workbuf)` returns the samples as a slice of
bytes. It is valid until the next `decode_audio_frame` call. It contains
`(num_channels * num_samples)` samples. `num_samples` counts them per channel.


## Channels

The `channel_mask` has a bit for every channel, with the same meaning as in a
`WAVEFORMATEXTENSIBLE`. For example, 0x1 is the front left speaker and 0x2 is the
front right one. The channels are in the order of these bits, from the least to
the most significant one.

The mask can also be zero. The decoder then doesn't know what the channels mean,
even if there are two of them. The container might.


## Time and Trimming

As with video, a frame's `tag` is that of its packet. The time of its first
sample is the packet's time plus `(sample_index / sample_rate)` seconds.
Check that `sample_rate` is non-zero before dividing. An empty frame, for
example, has a zero rate. Adding up the lengths of earlier packets instead
can accumulate rounding errors.

Some formats start with samples that are not part of the recording. If the
decoder knows about them then `num_priming_samples` says how many samples at the
start of this frame should be left out. The decoder does not leave them out
itself, because containers can have their own idea of where the sound starts and
ends. If they contradict each other then the caller has to choose.


## Quirks

- `WUFFS_BASE__QUIRK_IGNORE_CHECKSUM` configures decoders to skip checksum
  verification, if the format has checksums.
- `WUFFS_BASE__QUIRK_SKIP_OUTPUT` means that the caller does not need the samples
  of the packets that it passes. Many formats need a few packets of history
  before their output is right, e.g. after seeking.

`WUFFS_BASE__AUDIO_FRAME_FLAGS__DEGRADED` marks frames that were affected by
damaged data or by missing history.


## API Listing

In Wuffs syntax, the `base.audio_decoder` methods are:

- `audio_frame() audio_frame`
- `configure!(config: roslice u8) status`
- `decode_audio_frame?(src: io_reader, tag: u64, workbuf: slice u8)`
- `drain!()`
- `get_quirk_u64(key: u32) u64`
- `restart!()`
- `set_quirk_bytes!(key: u32, value: roslice u8) status`
- `set_quirk_u64!(key: u32, value: u64) status`
- `workbuf_len() range_ii_u64`


## Implementations

There are none in the standard library yet.


## Examples

- [example/media/toyaudio](/example/media/toyaudio) decodes a made-up format.


## Related Documentation

- [I/O (Input / Output)](/doc/note/io-input-output.md)
- [Quirks](/doc/note/quirks.md)
- [Video Decoders](/doc/std/video-decoders.md)

See also the general remarks on [Wuffs' standard library](/doc/std/README.md).
