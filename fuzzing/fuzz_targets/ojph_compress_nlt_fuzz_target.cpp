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
// File: ojph_compress_nlt_fuzz_target.cpp
//
// Fuzz target for the encode-side nonlinear transformation (NLT) and
// quantization option machinery, which no other target exercises: the
// encoder-side LUT derivation (nlt_rec::prepare_for_encoding_approx and
// _precise), param_nlt::check_validity, the multi-segment param_nlt::write
// path, and the visual-weighting / qfactor quantization derivation
// (make_quant_steps, propose_precision, encode_SPqcd, get_MAGB).
// All of these run on encoder settings derived from untrusted bytes here.
//***************************************************************************/

#include <cstdint>
#include <vector>

#include "ojph_mem.h"
#include "ojph_file.h"
#include "ojph_codestream.h"
#include "ojph_params.h"

// Input layout (7 control bytes + pixel data):
//   byte 0: [5:0] width-1  (1..64)
//   byte 1: [5:0] height-1 (1..64)
//   byte 2: [1:0] num_components-1 (1..4)
//           [3:2] bit_depth selector (8, 12, 16, 32)
//           [4]   is_signed
//           [5]   reversible
//           [6]   colour transform (3+ components only)
//           [7]   per-component decomposition counts (comp 0 keeps 2, the
//                 rest encode at 1), which makes the encoder write COC
//                 marker segments
//   byte 3: [1:0] quantization mode
//             0 irrev delta, 1 irrev delta + subband weights,
//             2 global qfactor, 3 per-component qfactor
//           [4]   planar
//           [5]   COM comment marker carrying fuzz-derived payload
//   byte 4: [2:0] NLT selector
//             0 none
//             1 type3 (binary complement), ALL_COMPS
//             2 type3, set per component (multi-segment write)
//             3 type2 (LUT style), bent 3-point LUT, pt_val 8
//             4 type2, identity N-point LUT, pt_val 32
//             5 type4 (binary complement + LUT), identity LUT, pt_val 32
//             6 type4, bent 3-point LUT, pt_val 16
//             7 type2 LUT with the approximated inverse search
//   byte 5: [1:0] qfactor selector (25, 50, 75, 95)
//           [3:2] delta exponent selector (1e-2 .. 1e-5)
//           [4]   mixed signedness (comp 0 keeps the sign, rest flip;
//                 with NLT this produces multi-segment markers)
//           [5]   mixed bit depth (comp 0 keeps the depth, rest depth-2,
//                 minimum 8)
//           [7:6] identity LUT point-count selector (3, 5, 9, 17)
//   bytes 7+: pixel data (each byte becomes one sample)
//
// Constraints applied before encoding (to keep most inputs productive
// rather than aborting in early validation):
//   - LUT-style NLT implies irreversible filtering (a LUT is not
//     reversible), so reversible is cleared for selectors 3..7;
//   - 32-bit depth is forced for LUT selectors, matching the domain the
//     encoder LUT derivation is designed for.

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *Data, size_t Size)
{
  if (Size < 8) {
    return 0;
  }

  ojph::ui32 width     = (Data[0] & 0x3F) + 1;
  ojph::ui32 height    = (Data[1] & 0x3F) + 1;
  ojph::ui32 num_comps = (Data[2] & 0x03) + 1;
  ojph::ui32 tmp_arr[4]= {8, 12, 16, 32};
  ojph::ui32 bit_depth = tmp_arr[(Data[2] >> 2) & 0x03];
  bool is_signed       = (Data[2] >> 4) & 1;
  bool reversible      = (Data[2] >> 5) & 1;
  bool colour          = (Data[2] >> 6) & 1;
  ojph::ui32 quant_sel =  Data[3]       & 0x03;
  bool planar          = (Data[3] >> 4) & 1;
  ojph::ui32 nlt_sel   = (Data[4]      ) & 0x07;
  ojph::ui32 qf_sel    =  Data[5]       & 0x03;
  ojph::ui32 delta_sel = (Data[5] >> 2) & 0x03;
  bool mixed_sign      = (Data[5] >> 4) & 1;
  bool mixed_depth     = (Data[5] >> 5) & 1;
  ojph::ui32 pts_sel   = (Data[5] >> 6) & 0x03;
  bool per_comp_coc    = (Data[2] >> 7) & 1;
  bool com_marker      = (Data[3] >> 5) & 1;

  if (num_comps < 3) colour = false;
  if (nlt_sel >= 3) {          // LUT-style NLT
    reversible = false;        // a LUT is not reversible
    bit_depth = 32;            // the LUT domain
    is_signed = true;
    mixed_sign = false;
    mixed_depth = false;
  }

  static const ojph::ui32 qfactors[4] = {25, 50, 75, 95};
  static const float deltas[4] = {1.0e-2f, 1.0e-3f, 1.0e-4f, 1.0e-5f};
  static const ojph::ui32 point_counts[4] = {3, 5, 9, 17};
  ojph::ui32 qfactor = qfactors[qf_sel];
  float delta = deltas[delta_sel];
  ojph::ui32 num_points = point_counts[pts_sel];

  const uint8_t *pixels = Data + 7;
  size_t pixels_len = Size - 7;
  size_t pix_idx = 0;

    // small identity LUT over the full 32-bit pattern range
  static ojph::ui32 identity_lut[17];
  static bool identity_ready = false;
  if (!identity_ready) {
    for (ojph::ui32 i = 0; i < 17; ++i)
      identity_lut[i] = (ojph::ui32)(((double)i / 16.0) * 4294967295.0);
    identity_ready = true;
  }
  static const ojph::ui8 bent_lut8[3] = {0x40u, 0x50u, 0xC0u};
  static const ojph::ui16 bent_lut16[3] = {0x4000u, 0x5000u, 0xC000u};

  try
  {
    ojph::codestream cs;

    ojph::param_siz siz = cs.access_siz();
    siz.set_image_extent(ojph::point(width, height));
    siz.set_num_components(num_comps);
    for (ojph::ui32 c = 0; c < num_comps; ++c) {
      ojph::ui32 depth = bit_depth;
      bool sign = is_signed;
      if (c > 0 && mixed_sign) sign = !sign;
      if (c > 0 && mixed_depth) depth = depth > 8 ? depth - 2 : 8;
      siz.set_component(c, ojph::point(1, 1), depth, sign);
    }

    ojph::param_cod cod = cs.access_cod();
    cod.set_num_decomposition(2);
    cod.set_block_dims(64, 64);
    cod.set_color_transform(colour);
    cod.set_reversible(reversible);
    if (per_comp_coc) {
      // components 1.. carry their own COD segment (COC write path)
      for (ojph::ui32 c = 1; c < num_comps; ++c)
        cod.set_num_decomposition(c, 1);
    }

    if (!reversible) {
      ojph::param_qcd qcd = cs.access_qcd();
      if (quant_sel == 0) {
        qcd.set_irrev_quant(delta);
      } else if (quant_sel == 1) {
        // subband-order weights {LH1, HL1, HH1, LH2, HL2, HH2, LL2}
        ojph::ui32 num_weights = 7;
        float weights[7];
        for (ojph::ui32 i = 0; i < num_weights; ++i)
          weights[i] = 1.0f / (1.0f + (i % 4));
        qcd.set_irrev_quant(delta, num_weights, weights);
      } else if (quant_sel == 2) {
        qcd.set_qfactor((float)qfactor);
      } else {
        for (ojph::ui32 c = 0; c < num_comps; ++c) {
          ojph::param_qcd::comp_type ctype =
              (c == 1) ? ojph::param_qcd::OJPH_COMP_CB
                       : ((c == 2) ? ojph::param_qcd::OJPH_COMP_CR
                                   : ojph::param_qcd::OJPH_COMP_Y);
          qcd.set_qfactor(c, ctype, (float)qfactor);
        }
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
        ojph::ui8 nl_type =
            (nlt_sel == 5 || nlt_sel == 6)
                ? ojph::param_nlt::OJPH_NLT_BINARY_COMPLEMENT_PLUS_LUT
                : ojph::param_nlt::OJPH_NLT_LUT_STYLE_NLT;
        bool approx = (nlt_sel == 7);
        ojph::ui8 pt_val;
        ojph::ui16 num_points16;
        void *points;
        if (nlt_sel == 3 || nlt_sel == 6) {
          pt_val = (nlt_sel == 3) ? 8 : 16;
          num_points16 = 3;
          points = (nlt_sel == 3) ? (void *)bent_lut8
                                  : (void *)bent_lut16;
        } else {
          pt_val = 32;
          num_points16 = (ojph::ui16)num_points;
          points = (void *)identity_lut;
        }
        nlt.set_nonlinear_transform(ojph::param_nlt::ALL_COMPS,
          (ojph::ui8)bit_depth, is_signed, 0u, 0xFFFFFFFFu,
          pt_val, num_points16, points, (ojph::ui8)nl_type,
          approx, 0);
      }
    }

    cs.set_planar(planar);

    ojph::mem_outfile outfile;
    outfile.open();
    if (com_marker) {
      ojph::comment_exchange com;
      com.set_data((const char *)pixels,
                   (ojph::ui16)(pixels_len < 32 ? pixels_len : 32));
      cs.write_headers(&outfile, &com, 1);
    } else {
      cs.write_headers(&outfile);
    }

    ojph::ui32 total_rows = num_comps * height;
    ojph::ui32 next_comp;
    ojph::line_buf *line = cs.exchange(NULL, next_comp);
    for (ojph::ui32 r = 0; r < total_rows; ++r) {
      ojph::si32 *dp = line->i32;
      for (ojph::ui32 x = 0; x < width; ++x) {
        ojph::si32 val = (ojph::si32)pixels[pix_idx % pixels_len];
        pix_idx++;
        dp[x] = is_signed ? val - 128 : val;
      }
      line = cs.exchange(line, next_comp);
    }

    cs.flush();
    cs.close();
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
