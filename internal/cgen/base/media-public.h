// Copyright 2026 The Wuffs Authors.
//
// Licensed under the Apache License, Version 2.0 <LICENSE-APACHE or
// https://www.apache.org/licenses/LICENSE-2.0> or the MIT license
// <LICENSE-MIT or https://opensource.org/licenses/MIT>, at your
// option. This file may not be copied, modified, or distributed
// except according to those terms.
//
// SPDX-License-Identifier: Apache-2.0 OR MIT

// ---------------- Video and Audio Frames

// wuffs_base__video_frame describes one decoded picture: which packet it came
// from, what its samples look like and where they are. It consists of plain
// numbers. It has no pointers and can be copied and kept.
//
// The samples themselves are in the work buffer that was passed to the
// decoder. wuffs_base__video_frame__plane makes a view of them. They usually
// stay valid until the decoder's next decode_video_frame call.
//
// See https://github.com/google/wuffs/blob/main/doc/std/video-decoders.md
//
// The fields are public and there is no padding, so that programs that are
// written in other languages (and that therefore cannot call static inline
// functions) can declare the same struct.
typedef struct wuffs_base__video_frame__struct {
  uint64_t tag;
  uint64_t offsets[4];
  uint32_t strides[4];
  uint32_t pixfmt;
  uint32_t pixsub;
  uint32_t width;
  uint32_t height;
  uint32_t flags;
  uint32_t cicp;
  uint32_t pixel_aspect_ratio_num;
  uint32_t pixel_aspect_ratio_den;
  uint32_t frame_index;
  uint32_t cell;
  uint32_t layer;
  uint32_t reserved;

#ifdef __cplusplus
  inline wuffs_base__pixel_format pixel_format() const;
  inline wuffs_base__pixel_subsampling pixel_subsampling() const;
  inline wuffs_base__table_u8 plane(uint32_t p,
                                    wuffs_base__slice_u8 workbuf) const;
#endif  // __cplusplus

} wuffs_base__video_frame;

// Callers should ignore flags that they do not know.
//
//  - DEGRADED means that the picture is not what the encoder intended, because
//    some of its data was damaged or because it depends on something from
//    before a restart or from before damaged data.
//  - INTERLACED means that the odd and the even rows show different times. Both
//    fields are always woven into the one picture.
//  - BOTTOM_FIELD_FIRST says which rows are the earlier ones. The top row is
//    row number zero and belongs to the top field.
//  - RANGE_PRESENT means the coded video specifies its range. Set it for
//    both limited and full range. Leave it clear if the range is unspecified,
//    so that a caller can distinguish a default from an explicit value when
//    reconciling the video with a container.
#define WUFFS_BASE__VIDEO_FRAME_FLAGS__DEGRADED 0x01
#define WUFFS_BASE__VIDEO_FRAME_FLAGS__INTERLACED 0x02
#define WUFFS_BASE__VIDEO_FRAME_FLAGS__BOTTOM_FIELD_FIRST 0x04
#define WUFFS_BASE__VIDEO_FRAME_FLAGS__RANGE_PRESENT 0x08

// The cicp field holds four Coding-Independent Code Points (ITU-T H.273), from
// the most to the least significant byte: Color Primaries, Transfer Function,
// Matrix Coefficients and Video Full Range Flag.
//
// It is what the coded video itself says. A container might say something else.
#define WUFFS_BASE__VIDEO_FRAME_CICP__UNSPECIFIED 0x02020200

static inline wuffs_base__video_frame  //
wuffs_base__empty_video_frame(void) {
  wuffs_base__video_frame ret;
  ret.tag = 0;
  ret.offsets[0] = 0;
  ret.offsets[1] = 0;
  ret.offsets[2] = 0;
  ret.offsets[3] = 0;
  ret.strides[0] = 0;
  ret.strides[1] = 0;
  ret.strides[2] = 0;
  ret.strides[3] = 0;
  ret.pixfmt = 0;
  ret.pixsub = 0;
  ret.width = 0;
  ret.height = 0;
  ret.flags = 0;
  ret.cicp = 0;
  ret.pixel_aspect_ratio_num = 0;
  ret.pixel_aspect_ratio_den = 0;
  ret.frame_index = 0;
  ret.cell = 0;
  ret.layer = 0;
  ret.reserved = 0;
  return ret;
}

// wuffs_base__video_frame__set also clears everything that it has no argument
// for: no planes, unspecified colors, square pixels, cell and layer zero.
// Dimensions beyond 24 bits leave the frame empty.
static inline void  //
wuffs_base__video_frame__set(wuffs_base__video_frame* f,
                             uint64_t tag,
                             uint32_t frame_index,
                             uint32_t pixfmt_repr,
                             uint32_t pixsub_repr,
                             uint32_t width,
                             uint32_t height,
                             uint32_t flags) {
  if (!f) {
    return;
  }
  *f = wuffs_base__empty_video_frame();
  if ((width > 0xFFFFFF) || (height > 0xFFFFFF)) {
    return;
  }
  f->tag = tag;
  f->pixfmt = pixfmt_repr;
  f->pixsub = pixsub_repr;
  f->width = width;
  f->height = height;
  f->flags = flags;
  f->cicp = WUFFS_BASE__VIDEO_FRAME_CICP__UNSPECIFIED;
  f->pixel_aspect_ratio_num = 1;
  f->pixel_aspect_ratio_den = 1;
  f->frame_index = frame_index;
}

static inline void  //
wuffs_base__video_frame__set_cell(wuffs_base__video_frame* f, uint32_t cell) {
  if (f) {
    f->cell = (cell <= 63) ? cell : 0;
  }
}

static inline void  //
wuffs_base__video_frame__set_cicp(wuffs_base__video_frame* f, uint32_t cicp) {
  if (f) {
    f->cicp = cicp;
  }
}

// The layer identifies one constituent of a multi-layer picture. Its meaning
// depends on the codec. The default is zero for a single layer.
static inline void  //
wuffs_base__video_frame__set_layer(wuffs_base__video_frame* f, uint32_t layer) {
  if (f) {
    f->layer = layer;
  }
}

// wuffs_base__video_frame__set_pixel_aspect_ratio sets the ratio of a pixel's
// width to its height. A zero argument means that the ratio is unknown, which
// is the same as square pixels.
static inline void  //
wuffs_base__video_frame__set_pixel_aspect_ratio(wuffs_base__video_frame* f,
                                                uint32_t numerator,
                                                uint32_t denominator) {
  if (f) {
    bool known = (numerator != 0) && (denominator != 0);
    f->pixel_aspect_ratio_num = known ? numerator : 1;
    f->pixel_aspect_ratio_den = known ? denominator : 1;
  }
}

// wuffs_base__video_frame__set_plane says where the p'th plane's first visible
// sample is, as an offset from the start of the work buffer, and how many
// bytes lie between the starts of two consecutive rows.
static inline void  //
wuffs_base__video_frame__set_plane(wuffs_base__video_frame* f,
                                   uint32_t p,
                                   uint64_t offset,
                                   uint32_t stride) {
  if (f && (p < 4)) {
    f->offsets[p] = offset;
    f->strides[p] = stride;
  }
}

static inline uint32_t  //
wuffs_base__video_frame__cell(const wuffs_base__video_frame* f) {
  return (f && (f->cell <= 63)) ? f->cell : 0;
}

static inline uint32_t  //
wuffs_base__video_frame__cicp(const wuffs_base__video_frame* f) {
  return f ? f->cicp : 0;
}

static inline uint32_t  //
wuffs_base__video_frame__flags(const wuffs_base__video_frame* f) {
  return f ? f->flags : 0;
}

static inline uint32_t  //
wuffs_base__video_frame__frame_index(const wuffs_base__video_frame* f) {
  return f ? f->frame_index : 0;
}

static inline uint32_t  //
wuffs_base__video_frame__layer(const wuffs_base__video_frame* f) {
  return f ? f->layer : 0;
}

static inline uint32_t  //
wuffs_base__video_frame__height(const wuffs_base__video_frame* f) {
  return (f && (f->height <= 0xFFFFFF)) ? f->height : 0;
}

// wuffs_base__video_frame__pixel_aspect_ratio_denominator never returns zero.
static inline uint32_t  //
wuffs_base__video_frame__pixel_aspect_ratio_denominator(
    const wuffs_base__video_frame* f) {
  return (f && f->pixel_aspect_ratio_num && f->pixel_aspect_ratio_den)
             ? f->pixel_aspect_ratio_den
             : 1;
}

// wuffs_base__video_frame__pixel_aspect_ratio_numerator never returns zero.
static inline uint32_t  //
wuffs_base__video_frame__pixel_aspect_ratio_numerator(
    const wuffs_base__video_frame* f) {
  return (f && f->pixel_aspect_ratio_num && f->pixel_aspect_ratio_den)
             ? f->pixel_aspect_ratio_num
             : 1;
}

static inline wuffs_base__pixel_format  //
wuffs_base__video_frame__pixel_format(const wuffs_base__video_frame* f) {
  return wuffs_base__make_pixel_format(f ? f->pixfmt : 0);
}

// wuffs_base__video_frame__pixel_subsampling returns the numerical
// representation, which wuffs_base__make_pixel_subsampling takes.
static inline uint32_t  //
wuffs_base__video_frame__pixel_subsampling(const wuffs_base__video_frame* f) {
  return f ? f->pixsub : 0;
}

static inline uint64_t  //
wuffs_base__video_frame__tag(const wuffs_base__video_frame* f) {
  return f ? f->tag : 0;
}

static inline uint32_t  //
wuffs_base__video_frame__width(const wuffs_base__video_frame* f) {
  return (f && (f->width <= 0xFFFFFF)) ? f->width : 0;
}

// wuffs_base__video_frame__plane returns a view of the p'th plane's visible
// samples. The table's width is in bytes, not in samples.
//
// In a planar format, every sample takes a whole number of bytes. Samples of
// 10 or 12 bits take two bytes, like those of 16 bits. The value is in the low
// bits. The bytes are little-endian unless the pixel format says otherwise.
//
// A subsampled plane's width and height are rounded up. The last row does not
// need a full stride's worth of bytes.
//
// The table is empty if there is no such plane, if the pixel format is indexed
// or if any part of the plane would be outside of the workbuf.
static inline wuffs_base__table_u8  //
wuffs_base__video_frame__plane(const wuffs_base__video_frame* f,
                               uint32_t p,
                               wuffs_base__slice_u8 workbuf) {
  if (!f || !workbuf.ptr) {
    return wuffs_base__empty_table_u8();
  }
  wuffs_base__pixel_format pixfmt = wuffs_base__make_pixel_format(f->pixfmt);
  if (wuffs_base__pixel_format__is_indexed(&pixfmt) ||
      (p >= wuffs_base__pixel_format__num_planes(&pixfmt))) {
    return wuffs_base__empty_table_u8();
  }

  uint64_t bytes_per_sample = 0;
  if (wuffs_base__pixel_format__is_planar(&pixfmt)) {
    uint32_t bits = wuffs_private_impl__pixel_format__bits_per_channel
        [0x0F & (f->pixfmt >> (4 * p))];
    bytes_per_sample = (bits + 7) / 8;
  } else {
    uint32_t bits = wuffs_base__pixel_format__bits_per_pixel(&pixfmt);
    bytes_per_sample = ((bits % 8) == 0) ? (bits / 8) : 0;
  }

  uint64_t num_cols = wuffs_base__video_frame__width(f);
  uint64_t num_rows = wuffs_base__video_frame__height(f);
  if ((bytes_per_sample == 0) || (num_cols == 0) || (num_rows == 0)) {
    return wuffs_base__empty_table_u8();
  }

  // Interleaved pixels are never subsampled. The offset names the first
  // visible sample, so a planar bias must be a phase within that sample.
  wuffs_base__pixel_subsampling pixsub =
      wuffs_base__make_pixel_subsampling(
          wuffs_base__pixel_format__is_planar(&pixfmt) ? f->pixsub : 0);
  uint32_t bx = wuffs_base__pixel_subsampling__bias_x(&pixsub, p);
  uint32_t by = wuffs_base__pixel_subsampling__bias_y(&pixsub, p);
  uint32_t dx = wuffs_base__pixel_subsampling__denominator_x(&pixsub, p);
  uint32_t dy = wuffs_base__pixel_subsampling__denominator_y(&pixsub, p);
  if ((bx >= dx) || (by >= dy)) {
    return wuffs_base__empty_table_u8();
  }
  num_cols = 1 + ((num_cols - 1 + bx) / dx);
  num_rows = 1 + ((num_rows - 1 + by) / dy);

  // These products cannot overflow a uint64_t. The number of columns or rows
  // is at most (1 << 24) + 2, there are at most 32 bytes per sample and a
  // stride is a uint32_t.
  uint64_t width = num_cols * bytes_per_sample;
  uint64_t stride = f->strides[p];
  uint64_t offset = f->offsets[p];
  uint64_t length = ((num_rows - 1) * stride) + width;
  if ((stride < width) || (offset > workbuf.len) ||
      (length > (workbuf.len - offset))) {
    return wuffs_base__empty_table_u8();
  }
  return wuffs_base__make_table_u8(workbuf.ptr + ((size_t)offset),
                                   (size_t)width, (size_t)num_rows,
                                   (size_t)stride);
}

#ifdef __cplusplus

inline wuffs_base__pixel_format  //
wuffs_base__video_frame::pixel_format() const {
  return wuffs_base__video_frame__pixel_format(this);
}

inline wuffs_base__pixel_subsampling  //
wuffs_base__video_frame::pixel_subsampling() const {
  return wuffs_base__make_pixel_subsampling(this->pixsub);
}

inline wuffs_base__table_u8  //
wuffs_base__video_frame::plane(uint32_t p, wuffs_base__slice_u8 workbuf) const {
  return wuffs_base__video_frame__plane(this, p, workbuf);
}

#endif  // __cplusplus

// --------

// wuffs_base__audio_frame describes a block of decoded sound: which packet it
// came from, what its samples mean and where they are. Like a
// wuffs_base__video_frame, it consists of plain numbers, has public fields and
// has no padding. The samples themselves are in the work buffer.
//
// There is only one sample format: interleaved channels of signed, 32-bit,
// little-endian integers. The loudest possible sound uses all 32 bits,
// regardless of what bits_per_sample is.
//
// See https://github.com/google/wuffs/blob/main/doc/std/audio-decoders.md
typedef struct wuffs_base__audio_frame__struct {
  uint64_t tag;
  uint64_t offset;
  uint64_t channel_mask;
  uint64_t sample_index;
  uint32_t sample_rate;
  uint32_t num_channels;
  uint32_t bits_per_sample;
  uint32_t num_samples;
  uint32_t num_priming_samples;
  uint32_t flags;

#ifdef __cplusplus
  inline wuffs_base__slice_u8 samples(wuffs_base__slice_u8 workbuf) const;
#endif  // __cplusplus

} wuffs_base__audio_frame;

// Callers should ignore flags that they do not know.
//
//  - DEGRADED means that the sound is not what the encoder intended, because
//    some of its data was damaged or because it depends on something from
//    before a restart or from before damaged data.
#define WUFFS_BASE__AUDIO_FRAME_FLAGS__DEGRADED 0x01

static inline wuffs_base__audio_frame  //
wuffs_base__empty_audio_frame(void) {
  wuffs_base__audio_frame ret;
  ret.tag = 0;
  ret.offset = 0;
  ret.channel_mask = 0;
  ret.sample_index = 0;
  ret.sample_rate = 0;
  ret.num_channels = 0;
  ret.bits_per_sample = 0;
  ret.num_samples = 0;
  ret.num_priming_samples = 0;
  ret.flags = 0;
  return ret;
}

static inline uint64_t  //
wuffs_private_impl__audio_frame__mask(uint64_t mask, uint32_t channels) {
  uint32_t n = 0;
  uint64_t m = mask;
  for (; m != 0; m &= m - 1) {
    n++;
  }
  return (n == channels) ? mask : 0;
}

// wuffs_base__audio_frame__set also clears the number of priming samples.
// More than 255 channels, 32 bits or 0xFFFFFF samples leave the frame empty.
//
// The bits of the channel_mask mean the same as in a WAVEFORMATEXTENSIBLE and
// are in the order of the channels, starting with the least significant bit. A
// mask that does not have exactly num_channels bits is replaced by zero, which
// means that the channels are not known.
//
// The offset is that of the first sample, from the start of the work buffer.
static inline void  //
wuffs_base__audio_frame__set(wuffs_base__audio_frame* f,
                             uint64_t tag,
                             uint64_t sample_index,
                             uint32_t sample_rate,
                             uint32_t num_channels,
                             uint64_t channel_mask,
                             uint32_t bits_per_sample,
                             uint32_t num_samples,
                             uint64_t offset,
                             uint32_t flags) {
  if (!f) {
    return;
  }

  if ((num_channels > 255) || (bits_per_sample > 32) ||
      (num_samples > 0xFFFFFF)) {
    *f = wuffs_base__empty_audio_frame();
    return;
  }

  f->tag = tag;
  f->offset = offset;
  f->channel_mask =
      wuffs_private_impl__audio_frame__mask(channel_mask, num_channels);
  f->sample_index = sample_index;
  f->sample_rate = sample_rate;
  f->num_channels = num_channels;
  f->bits_per_sample = bits_per_sample;
  f->num_samples = num_samples;
  f->num_priming_samples = 0;
  f->flags = flags;
}

// wuffs_base__audio_frame__num_samples returns the number of samples for each
// channel.
static inline uint32_t  //
wuffs_base__audio_frame__num_samples(const wuffs_base__audio_frame* f) {
  return (f && (f->num_samples <= 0xFFFFFF)) ? f->num_samples : 0;
}

// wuffs_base__audio_frame__set_num_priming_samples says how many samples at
// the start of this frame come before the start of the sound. There cannot be
// more of them than there are samples in the frame.
static inline void  //
wuffs_base__audio_frame__set_num_priming_samples(wuffs_base__audio_frame* f,
                                                 uint32_t n) {
  if (f) {
    f->num_priming_samples =
        wuffs_base__u32__min(n, wuffs_base__audio_frame__num_samples(f));
  }
}

static inline uint32_t  //
wuffs_base__audio_frame__bits_per_sample(const wuffs_base__audio_frame* f) {
  return (f && (f->bits_per_sample <= 32)) ? f->bits_per_sample : 0;
}

static inline uint64_t  //
wuffs_base__audio_frame__channel_mask(const wuffs_base__audio_frame* f) {
  return f ? wuffs_private_impl__audio_frame__mask(f->channel_mask,
                                                   f->num_channels)
           : 0;
}

static inline uint32_t  //
wuffs_base__audio_frame__flags(const wuffs_base__audio_frame* f) {
  return f ? f->flags : 0;
}

static inline uint32_t  //
wuffs_base__audio_frame__num_channels(const wuffs_base__audio_frame* f) {
  return (f && (f->num_channels <= 255)) ? f->num_channels : 0;
}

static inline uint32_t  //
wuffs_base__audio_frame__num_priming_samples(const wuffs_base__audio_frame* f) {
  return f ? wuffs_base__u32__min(f->num_priming_samples,
                                  wuffs_base__audio_frame__num_samples(f))
           : 0;
}

static inline uint64_t  //
wuffs_base__audio_frame__sample_index(const wuffs_base__audio_frame* f) {
  return f ? f->sample_index : 0;
}

static inline uint32_t  //
wuffs_base__audio_frame__sample_rate(const wuffs_base__audio_frame* f) {
  return f ? f->sample_rate : 0;
}

static inline uint64_t  //
wuffs_base__audio_frame__tag(const wuffs_base__audio_frame* f) {
  return f ? f->tag : 0;
}

// wuffs_base__audio_frame__samples returns a view of the samples, which is
// (4 * num_channels * num_samples) bytes long.
//
// It is empty if any part of the samples would be outside of the workbuf.
static inline wuffs_base__slice_u8  //
wuffs_base__audio_frame__samples(const wuffs_base__audio_frame* f,
                                 wuffs_base__slice_u8 workbuf) {
  if (!f || !workbuf.ptr || (f->bits_per_sample > 32)) {
    return wuffs_base__empty_slice_u8();
  }
  uint64_t length = 4 * ((uint64_t)wuffs_base__audio_frame__num_channels(f)) *
                    wuffs_base__audio_frame__num_samples(f);
  if ((length == 0) || (f->offset > workbuf.len) ||
      (length > (workbuf.len - f->offset))) {
    return wuffs_base__empty_slice_u8();
  }
  return wuffs_base__make_slice_u8(workbuf.ptr + ((size_t)f->offset),
                                   (size_t)length);
}

#ifdef __cplusplus

inline wuffs_base__slice_u8  //
wuffs_base__audio_frame::samples(wuffs_base__slice_u8 workbuf) const {
  return wuffs_base__audio_frame__samples(this, workbuf);
}

#endif  // __cplusplus
