//***************************************************************************/
// This software is released under the 2-Clause BSD license, included
// below.
//
// Copyright (c) 2026, The OpenJPH fuzzing contributors
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
// 1. Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//
// 2. Redistributions in binary form must reproduce the above copyright
// notice, this list of conditions and the following disclaimer in the
// documentation and/or other materials provided with the distribution.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
//***************************************************************************/
// This file is part of the OpenJPH software implementation.
// File: ojph_roundtrip_fuzz_target.cpp
//
// Round-trip fuzz target: encodes a tiny image with exotic-but-legal
// option compositions (small precincts, multi-tile, TLM, per-component
// COD/QCD, NLT markers), optionally splices ATK/DFS/derived-QCD segments
// into the produced codestream in memory, then decodes the result with
// fuzzer-chosen resilience options. The composition of features across
// the encode/decode boundary is what no other target exercises.
//***************************************************************************/

#include <cstdint>
#include <vector>

#include "ojph_mem.h"
#include "ojph_file.h"
#include "ojph_codestream.h"
#include "ojph_params.h"

// Input layout (8 control bytes + pixel data):
//   byte 0: [4:0] width-1  (1..32)
//   byte 1: [4:0] height-1 (1..32)
//   byte 2: [1:0] num_components-1 (1..4)
//           [3:2] bit_depth selector (8, 10, 12, 16)
//           [4]   is_signed
//           [5]   reversible
//           [6]   colour transform (3+ comps)
//           [7]   per-component decompositions (comp 0 = 2, rest = 1; COC)
//   byte 3: [2:0] decompositions (0..5)
//           [3]   planar
//           [4]   per-component qfactor (QCC write)
//           [5]   TLM marker
//           [6]   COM comment marker
//           [7]   tilepart divisions at resolutions
//   byte 4: [1:0] tile divisor selector (1, 2, 4, 8)
//           [3:2] precinct PPx selector (7, 5, 3, 1)
//           [4]   global qfactor (50) instead of fixed delta
//   byte 5: [2:0] NLT selector (0 none, 1 type3, 2 type3 per-comp,
//             3 type2 bent8, 4 type2 clustered, 5 type4 identity,
//             6 type4 bent16)
//           [3]   reversible seeds force reversible even with lossy sel
//   byte 6: [1:0] decode resolution skip (0..2)
//           [2]   decode forced planar
//           [3]   decode forced interleaved
//           [4]   splice a reversible ATK kernel (index 2) before decode
//           [5]   splice a DFS marker (levels bidirectional)
//           [6]   splice a scalar-derived QCD (style 1)
//   byte 7: reserved
//   bytes 8+: pixel data
//
// Tiny images keep an encode+decode round trip well inside the time
// budget; the decode side always enables resilience, matching the
// library's untrusted-input posture.

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *Data, size_t Size)
{
  if (Size < 9) {
    return 0;
  }

  ojph::ui32 width     = (Data[0] & 0x1F) + 1;
  ojph::ui32 height    = (Data[1] & 0x1F) + 1;
  ojph::ui32 num_comps = (Data[2] & 0x03) + 1;
  ojph::ui32 tmp_arr[4]= {8, 10, 12, 16};
  ojph::ui32 bit_depth = tmp_arr[(Data[2] >> 2) & 0x03];
  bool is_signed       = (Data[2] >> 4) & 1;
  bool reversible      = (Data[2] >> 5) & 1;
  bool colour          = (Data[2] >> 6) & 1;
  bool per_comp_coc    = (Data[2] >> 7) & 1;
  ojph::ui32 decomps   =  Data[3]       & 0x07;
  bool planar          = (Data[3] >> 3) & 1;
  bool per_comp_qf     = (Data[3] >> 4) & 1;
  bool tlm_marker      = (Data[3] >> 5) & 1;
  bool com_marker      = (Data[3] >> 6) & 1;
  bool tpart_res       = (Data[3] >> 7) & 1;
  static const ojph::ui32 tile_divs[4] = {1, 2, 4, 8};
  ojph::ui32 tile_div  = tile_divs[Data[4] & 0x03];
  static const ojph::ui32 ppx_vals[4] = {7, 5, 3, 1};
  ojph::ui32 ppx       = ppx_vals[(Data[4] >> 2) & 0x03];
  bool global_qf       = (Data[4] >> 4) & 1;
  ojph::ui32 nlt_sel   =  Data[5]       & 0x07;
  ojph::ui32 skip_sel  =  Data[6]       & 0x03;
  bool dec_planar      = (Data[6] >> 2) & 1;
  bool dec_interleaved = (Data[6] >> 3) & 1;
  bool atk_splice      = (Data[6] >> 4) & 1;
  bool dfs_splice      = (Data[6] >> 5) & 1;
  bool qcd_splice      = (Data[6] >> 6) & 1;

  if (decomps > 5) decomps = 5;
  if (num_comps < 3) colour = false;

  const uint8_t *pixels = Data + 8;
  size_t pixels_len = Size - 8;
  size_t pix_idx = 0;

  // small helpers for the in-memory splices and a gappy LUT
  static ojph::ui32 gappy_lut[5] =
      {0x10000000u, 0x10010000u, 0x10100000u, 0x50000000u, 0xF0000000u};

  auto find_cod = [](std::vector<uint8_t> &v) -> size_t {
    for (size_t i = 0; i + 1 < v.size(); ++i)
      if (v[i] == 0xFF && v[i + 1] == 0x52)
        return i;
    return v.size();
  };
  auto insert_before_cod = [&](std::vector<uint8_t> &v,
                               const uint8_t *seg, size_t seg_len) {
    size_t cod = find_cod(v);
    if (cod == v.size())
      return;
    v.insert(v.begin() + (long)cod, seg, seg + seg_len);
  };

  try
  {
    // ---- encode with an exotic-but-legal option composition ----
    ojph::mem_outfile outfile;
    outfile.open();
    {
      ojph::codestream cs;
      ojph::param_siz siz = cs.access_siz();
      siz.set_image_extent(ojph::point(width, height));
      siz.set_num_components(num_comps);
      for (ojph::ui32 c = 0; c < num_comps; ++c)
        siz.set_component(c, ojph::point(1, 1), bit_depth, is_signed);
      ojph::ui32 tw = width / tile_div, th = height / tile_div;
      siz.set_tile_size(ojph::size(tw ? tw : 1, th ? th : 1));

      ojph::param_cod cod = cs.access_cod();
      cod.set_num_decomposition(decomps);
      cod.set_block_dims(64, 64);
      cod.set_color_transform(colour);
      cod.set_reversible(reversible);
      if (per_comp_coc)
        for (ojph::ui32 c = 1; c < num_comps; ++c)
          cod.set_num_decomposition(c, decomps > 1 ? 1u : 0u);
      ojph::size psizes[8];
      for (ojph::ui32 i = 0; i <= decomps && i < 8; ++i)
        psizes[i] = ojph::size(1u << ppx, 1u << ppx);
      cod.set_precinct_size((int)decomps + 1, psizes);
      cod.set_progression_order("RPCL");

      if (!reversible) {
        ojph::param_qcd qcd = cs.access_qcd();
        if (global_qf) {
          qcd.set_qfactor(50.0f);
        } else if (per_comp_qf) {
          for (ojph::ui32 c = 0; c < num_comps; ++c) {
            ojph::param_qcd::comp_type ct =
                (c == 1) ? ojph::param_qcd::OJPH_COMP_CB
                         : ((c == 2) ? ojph::param_qcd::OJPH_COMP_CR
                                     : ojph::param_qcd::OJPH_COMP_Y);
            qcd.set_qfactor(c, ct, 50.0f);
          }
        } else {
          qcd.set_irrev_quant(0.004f);
        }
      }

      if (nlt_sel != 0) {
        ojph::param_nlt nlt = cs.access_nlt();
        if (nlt_sel == 1) {
          nlt.set_nonlinear_transform(ojph::param_nlt::ALL_COMPS,
            ojph::param_nlt::OJPH_NLT_BINARY_COMPLEMENT_NLT);
        } else if (nlt_sel == 2) {
          for (ojph::ui32 c = 0; c < num_comps; ++c)
            nlt.set_nonlinear_transform(c,
              ojph::param_nlt::OJPH_NLT_BINARY_COMPLEMENT_NLT);
        } else {
          static const ojph::ui8 bent8[3] = {0x40u, 0x50u, 0xC0u};
          static const ojph::ui16 bent16[3] = {0x4000u, 0x5000u, 0xC000u};
          ojph::ui8 pt_val;
          ojph::ui16 npts;
          void *pts;
          if (nlt_sel == 3) {
            pt_val = 8; npts = 3; pts = (void *)bent8;
          } else if (nlt_sel == 4 || nlt_sel == 5) {
            pt_val = 32; npts = 5; pts = (void *)gappy_lut;
          } else {
            pt_val = 16; npts = 3; pts = (void *)bent16;
          }
          ojph::ui8 nt = (nlt_sel == 5)
              ? ojph::param_nlt::OJPH_NLT_BINARY_COMPLEMENT_PLUS_LUT
              : ojph::param_nlt::OJPH_NLT_LUT_STYLE_NLT;
          nlt.set_nonlinear_transform(ojph::param_nlt::ALL_COMPS,
            (ojph::ui8)bit_depth, is_signed, 0u, 0xFFFFFFFFu,
            pt_val, npts, pts, nt, false, 0);
        }
      }

      cs.set_tilepart_divisions(tpart_res, false);
      cs.request_tlm_marker(tlm_marker);
      cs.set_planar(planar);

      if (com_marker) {
        ojph::comment_exchange com;
        com.set_data((const char *)pixels,
                     (ojph::ui16)(pixels_len < 32 ? pixels_len : 32));
        cs.write_headers(&outfile, &com, 1);
      } else {
        cs.write_headers(&outfile);
      }

      ojph::ui32 next_comp;
      ojph::line_buf *line = cs.exchange(NULL, next_comp);
      for (ojph::ui32 r = 0; r < num_comps * height; ++r) {
        for (ojph::ui32 x = 0; x < width; ++x) {
          ojph::si32 v = (ojph::si32)pixels[pix_idx % pixels_len];
          if (is_signed) v -= 128;
          line->i32[x] = v;
          pix_idx++;
        }
        line = cs.exchange(line, next_comp);
      }
      cs.flush();
      cs.close();
    }

    std::vector<uint8_t> buf(outfile.get_data(),
                             outfile.get_data() + outfile.get_used_size());

    // ---- in-memory splices on the produced codestream ----
    if (atk_splice && find_cod(buf) != buf.size()) {
      // reversible ATK kernel index 2, steps (2,2,+1) and (1,1,+1); the
      // final payload byte is deliberately not 0xFF
      buf[find_cod(buf) + 13] = 2;
      uint8_t seg[] = {0xFF, 0x69, 0x00, 0x0F, 0x58, 0x02, 0x02,
                       0x02, 0x00, 0x02, 0x01, 0x01,
                       0x01, 0x00, 0x01, 0x01};
      insert_before_cod(buf, seg, sizeof(seg));
    }
    if (dfs_splice) {
      uint8_t seg[] = {0xFF, 0x66, 0x00, 0x06, 0x00, 0x00, 0x02, 0x40};
      insert_before_cod(buf, seg, sizeof(seg));
    }
    if (qcd_splice) {
      size_t qcd = buf.size();
      for (size_t i = 0; i + 1 < buf.size(); ++i)
        if (buf[i] == 0xFF && buf[i + 1] == 0x5C) { qcd = i; break; }
      if (qcd != buf.size()) {
        uint32_t old_len = 2 + (((uint32_t)buf[qcd + 2] << 8) | buf[qcd + 3]);
        uint8_t seg[] = {0xFF, 0x5C, 0x00, 0x05, 0x41, 0x60, 0x00};
        buf.erase(buf.begin() + (long)qcd,
                  buf.begin() + (long)(qcd + old_len));
        buf.insert(buf.begin() + (long)qcd, seg, seg + 7);
      }
    }

    // ---- decode the produced (possibly spliced) codestream ----
    ojph::mem_infile infile;
    infile.open(buf.data(), buf.size());
    ojph::codestream cs2;
    cs2.enable_resilience();
    cs2.read_headers(&infile);
    if (skip_sel) {
      ojph::ui32 skip = skip_sel;
      ojph::param_cod c2 = cs2.access_cod();
      ojph::ui32 nd = c2.get_num_decompositions();
      if (skip > nd) skip = nd;
      cs2.restrict_input_resolution(skip, skip);
    }
    if (dec_planar)
      cs2.set_planar(true);
    else if (dec_interleaved)
      cs2.set_planar(false);
    cs2.create();
    ojph::param_siz s2 = cs2.access_siz();
    if (cs2.is_planar()) {
      for (ojph::ui32 c = 0; c < s2.get_num_components(); ++c) {
        ojph::ui32 h = s2.get_recon_height(c);
        for (ojph::ui32 i = h; i > 0; --i) {
          ojph::ui32 cn;
          cs2.pull(cn);
        }
      }
    } else {
      ojph::ui32 h = s2.get_recon_height(0);
      for (ojph::ui32 i = 0; i < h; ++i)
        for (ojph::ui32 c = 0; c < s2.get_num_components(); ++c) {
          ojph::ui32 cn;
          cs2.pull(cn);
        }
    }
    cs2.close();
  }
  catch (const std::exception &)
  {
  }
  return 0;
}

#ifdef OJPH_FUZZ_TARGET_MAIN
int main(int argc, char **argv) {
  if (argc != 2) {
    return -1;
  }
  FILE *f = fopen(argv[1], "rb");
  if (!f) { return -1; }
  fseek(f, 0, SEEK_END);
  long len = ftell(f);
  if (len < 0) {
    return -1;
  }
  rewind(f);
  std::vector<uint8_t> buf(len);
  size_t n = fread(buf.data(), 1, len, f);
  if(n != static_cast<size_t>(len)) {
    return -1;
  }
  fclose(f);
  LLVMFuzzerTestOneInput(buf.data(), buf.size());
  return 0;
}
#endif
