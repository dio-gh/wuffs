// Copyright 2026 The Wuffs Authors.
//
// Licensed under the Apache License, Version 2.0 <LICENSE-APACHE or
// https://www.apache.org/licenses/LICENSE-2.0> or the MIT license
// <LICENSE-MIT or https://opensource.org/licenses/MIT>, at your
// option. This file may not be copied, modified, or distributed
// except according to those terms.
//
// SPDX-License-Identifier: Apache-2.0 OR MIT

package check

import (
	"fmt"
	"strings"
	"testing"

	"github.com/google/wuffs/lang/parse"

	a "github.com/google/wuffs/lang/ast"
	t "github.com/google/wuffs/lang/token"
)

// mediaCodec is the source code of a minimal base.video_decoder. If "audio"
// replaces every "video" then it is a base.audio_decoder.
const mediaCodec = `
pub struct decoder? implements base.video_decoder(
	frame : base.video_frame,
	tag   : base.u64,
	util  : base.utility,
)

pub func decoder.configure!(config: roslice base.u8) base.status {
	return ok
}

pub func decoder.decode_video_frame?(src: base.io_reader, tag: base.u64, workbuf: slice base.u8) {
	this.tag = args.tag
	while args.src.length() > 0 {
		args.src.skip_u32_fast!(actual: 1, worst_case: 1)
	}
	return base."@end of packet"
}

pub func decoder.drain!() {
}

pub func decoder.get_quirk_u64(key: base.u32) base.u64 {
	return 0
}

pub func decoder.restart!() {
}

pub func decoder.set_quirk_bytes!(key: base.u32, value: roslice base.u8) base.status {
	return base."#unsupported option"
}

pub func decoder.set_quirk_u64!(key: base.u32, value: base.u64) base.status {
	return base."#unsupported option"
}

pub func decoder.video_frame() base.video_frame {
	return this.frame
}

pub func decoder.workbuf_len() base.range_ii_u64 {
	return this.util.make_range_ii_u64(min_incl: 0, max_incl: 0)
}
`

// mediaWorker has the methods that make mediaCodec a base.parallel_worker too.
const mediaWorker = `
pub func decoder.num_jobs() base.u32 {
	return 0
}

pub func decoder.run_job!(job: base.u32, workbuf: slice base.u8) base.status {
	return base."#bad argument"
}

pub func decoder.set_num_workers!(n: base.u32) {
}
`

// mediaStub is what other packages see of mediaCodec. It has the form of the
// files that "wuffs gen" writes to the gen/wuffs directory.
const mediaStub = `
pub struct decoder? implements base.video_decoder()
pub func decoder.configure!(config: roslice base.u8) base.status { }
pub func decoder.decode_video_frame?(src: base.io_reader, tag: base.u64, workbuf: slice base.u8) { }
pub func decoder.drain!() { }
pub func decoder.get_quirk_u64(key: base.u32) base.u64 { }
pub func decoder.restart!() { }
pub func decoder.set_quirk_bytes!(key: base.u32, value: roslice base.u8) base.status { }
pub func decoder.set_quirk_u64!(key: base.u32, value: base.u64) base.status { }
pub func decoder.video_frame() base.video_frame { }
pub func decoder.workbuf_len() base.range_ii_u64 { }
`

// mediaCaller is a program that is written in Wuffs. It decodes with a codec
// from another package and looks at the samples.
const mediaCaller = `
use "example/one"

pub struct session?(
	codec : one.decoder,
	frame : base.video_frame,
	sum   : base.u32,
)

pub func session.step?(src: base.io_reader, tag: base.u64, workbuf: slice base.u8) {
	var status : base.status

	status =? this.codec.decode_video_frame?(src: args.src, tag: args.tag, workbuf: args.workbuf)
	if status.is_ok() {
		this.frame = this.codec.video_frame()
		this.look!(workbuf: args.workbuf)
	}
	return status
}

pri func session.look!(workbuf: roslice base.u8) {
	var tab : rotable base.u8
	var row : roslice base.u8
	var y   : base.u32

	tab = this.frame.plane(p: 0, workbuf: args.workbuf)
	while (y as base.u64) < tab.height() {
		row = tab.row_u32(y: y)
		if row.length() >= 1 {
			this.sum ~mod+= row[0] as base.u32
		}
		y ~mod+= 1
	}
}
`

func checkMedia(src string) error {
	const filename = "test.wuffs"
	tm := &t.Map{}

	tokens, _, err := t.Tokenize(tm, filename, []byte(src))
	if err != nil {
		return err
	}
	file, err := parse.Parse(tm, filename, tokens, nil)
	if err != nil {
		return err
	}
	_, err = Check(tm, []*a.File{file}, func(usePath string) ([]byte, error) {
		switch usePath {
		case "example/one.wuffs", "example/two.wuffs":
			return []byte(mediaStub), nil
		}
		return nil, fmt.Errorf("unexpected use path %q", usePath)
	})
	return err
}

type mediaTestCase struct {
	name string

	// edits are pairs of old and new strings. Every old string has to exist.
	edits []string

	// want is a part of the error message. It is empty if there is no error.
	want string
}

func testMedia(tt *testing.T, src string, testCases []mediaTestCase) {
	for _, tc := range testCases {
		s := src
		for i := 0; i < len(tc.edits); i += 2 {
			if !strings.Contains(s, tc.edits[i]) {
				tt.Fatalf("%s: could not find %q", tc.name, tc.edits[i])
			}
			s = strings.Replace(s, tc.edits[i], tc.edits[i+1], -1)
		}

		err := checkMedia(s)
		if tc.want == "" {
			if err != nil {
				tt.Errorf("%s: %v", tc.name, err)
			}
		} else if err == nil {
			tt.Errorf("%s: got no error, want %q", tc.name, tc.want)
		} else if !strings.Contains(err.Error(), tc.want) {
			tt.Errorf("%s: got %q, want %q", tc.name, err.Error(), tc.want)
		}
	}
}

func TestMediaInterfaces(tt *testing.T) {
	testMedia(tt, mediaCodec+mediaWorker, []mediaTestCase{{
		name: "video",
	}, {
		name:  "audio",
		edits: []string{"video", "audio"},
	}, {
		name:  "both interfaces",
		edits: []string{"implements ", "implements base.parallel_worker, "},
	}, {
		name:  "missing method",
		edits: []string{"decoder.drain!", "decoder.drain_all!"},
		want:  `does not implement "base.video_decoder": no matching "drain" method`,
	}, {
		name:  "private method",
		edits: []string{"pub func decoder.restart!", "pri func decoder.restart!"},
		want:  `does not implement "base.video_decoder": no matching "restart" method`,
	}, {
		name:  "coroutine instead of impure method",
		edits: []string{"decoder.restart!", "decoder.restart?"},
		want:  `does not implement "base.video_decoder": no matching "restart" method`,
	}, {
		name:  "missing argument",
		edits: []string{" tag: base.u64,", "", "args.tag", "0"},
		want:  `does not implement "base.video_decoder": no matching "decode_video_frame" method`,
	}, {
		name:  "read-only work buffer",
		edits: []string{"tag: base.u64, workbuf: slice", "tag: base.u64, workbuf: roslice"},
		want:  `does not implement "base.video_decoder": no matching "decode_video_frame" method`,
	}, {
		name:  "video methods for the audio interface",
		edits: []string{"base.video_decoder(", "base.audio_decoder("},
		want:  `does not implement "base.audio_decoder"`,
	}, {
		name: "jobs without a way to run them",
		edits: []string{
			"implements ", "implements base.parallel_worker, ",
			"decoder.run_job!", "decoder.run!",
		},
		want: `does not implement "base.parallel_worker": no matching "run_job" method`,
	}, {
		name:  "unknown interface",
		edits: []string{"base.video_decoder(", "base.video_encoder("},
		want:  `invalid interface type "base.video_encoder"`,
	}})
}

func TestMediaCallers(tt *testing.T) {
	testMedia(tt, mediaCaller, []mediaTestCase{{
		name: "one codec",
	}, {
		// This is all that is different for another codec.
		name:  "another codec",
		edits: []string{`"example/one"`, `"example/two"`, "one.decoder", "two.decoder"},
	}, {
		name: "both codecs",
		edits: []string{
			`use "example/one"`, "use \"example/one\"\nuse \"example/two\"",
			"frame : base.video_frame,", "frame : base.video_frame,\n\tother : two.decoder,",
		},
	}, {
		// Wuffs code cannot be written for any codec. Only C code can.
		name:  "interface as a field",
		edits: []string{"one.decoder", "base.video_decoder"},
		want:  `"base.video_decoder" is not a type`,
	}, {
		name:  "interface as an argument",
		edits: []string{"look!(workbuf: roslice", "look!(codec: ptr base.video_decoder, workbuf: roslice"},
		want:  `"base.video_decoder" is not a type`,
	}, {
		name:  "codec as an argument",
		edits: []string{"look!(workbuf: roslice", "look!(codec: ptr one.decoder, workbuf: roslice"},
		want:  `non-base type "ptr one.decoder" not allowed for field "codec"`,
	}, {
		// A frame has no pointers, so it can be kept. Its samples cannot.
		name:  "keep the samples",
		edits: []string{"sum   : base.u32", "sum   : roslice base.u8"},
		want:  `pointer-containing type "roslice base.u8" not allowed for field "sum"`,
	}, {
		name:  "keep the source",
		edits: []string{"sum   : base.u32", "sum   : base.io_reader"},
		want:  `pointer-containing type "base.io_reader" not allowed for field "sum"`,
	}, {
		name:  "write to the samples",
		edits: []string{"var tab : rotable", "var tab : table"},
		want:  `of type "rotable base.u8" to "tab" of type "table base.u8"`,
	}, {
		name:  "plane number out of bounds",
		edits: []string{"plane(p: 0,", "plane(p: 4,"},
		want:  `is not within bounds`,
	}, {
		name:  "sample out of bounds",
		edits: []string{"row[0]", "row[1]"},
		want:  `cannot prove "1 < row.length()"`,
	}, {
		name: "return the samples",
		edits: []string{
			"pri func session.look!(workbuf: roslice base.u8) {",
			"pub func session.look!(workbuf: roslice base.u8) rotable base.u8 {",
		},
		want: `returns a pointery type`,
	}})
}

func TestMediaFrames(tt *testing.T) {
	testMedia(tt, `
pri struct foo(
	video : base.video_frame,
	audio : base.audio_frame,
)

pri func foo.bar!() {
	this.video.set!(
		tag: 0xFFFF_FFFF_FFFF_FFFF,
		frame_index: 1,
		pixfmt: base.PIXEL_FORMAT__YCBCR,
		pixsub: base.PIXEL_SUBSAMPLING__420,
		width: 0xFF_FFFF,
		height: 1,
		flags: base.VIDEO_FRAME_FLAGS__INTERLACED)
	this.video.set_plane!(p: 3, offset: 0xFFFF_FFFF_FFFF_FFFF, stride: 0xFFFF_FFFF)
	this.video.set_cell!(cell: 63)
	this.video.set_layer!(layer: 0xFFFF_FFFF)
	this.video.set_layer!(layer: this.video.layer())
	this.audio.set!(
		tag: 0,
		sample_index: 0,
		sample_rate: 48000,
		num_channels: 255,
		channel_mask: 0,
		bits_per_sample: 32,
		num_samples: 0xFF_FFFF,
		offset: 0,
		flags: 0)
	this.audio.set_num_priming_samples!(n: 0xFF_FFFF)
}
`, []mediaTestCase{{
		name: "largest values",
	}, {
		name:  "width",
		edits: []string{"width: 0xFF_FFFF", "width: 0x100_0000"},
		want:  `is not within bounds`,
	}, {
		name:  "plane",
		edits: []string{"p: 3", "p: 4"},
		want:  `is not within bounds`,
	}, {
		name:  "cell",
		edits: []string{"cell: 63", "cell: 64"},
		want:  `is not within bounds`,
	}, {
		name:  "layer",
		edits: []string{"layer: 0xFFFF_FFFF", "layer: 0x1_0000_0000"},
		want:  `is not within bounds`,
	}, {
		name:  "channels",
		edits: []string{"num_channels: 255", "num_channels: 256"},
		want:  `is not within bounds`,
	}, {
		name:  "bits",
		edits: []string{"bits_per_sample: 32", "bits_per_sample: 33"},
		want:  `is not within bounds`,
	}, {
		name:  "samples",
		edits: []string{"num_samples: 0xFF_FFFF", "num_samples: 0x100_0000"},
		want:  `is not within bounds`,
	}})
}
