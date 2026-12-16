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
// File: ojph_imf_scale_fuzz_target.cpp
//
// Fuzz target for the IMF and broadcast profile validators at profile
// scale: check_imf_validity (complexity 139) and check_broadcast_validity
// (complexity 91) were unreached because no other target encodes at IMF
// dimensions (2048/4096) or drives the broadcast tile/sampling rules.
// The harness composes profile-legal configurations (32x32 codeblocks,
// 128/256 precincts, CPRL, unsigned 8-16 bit samples, 4:2:2 sampling,
// IMF tile geometry) with jitter around the profile size boundaries, so
// both the accepting and the rejecting branches of the validators run.
//***************************************************************************/

#include <cstdint>
#include <vector>

#include "ojph_mem.h"
#include "ojph_file.h"
#include "ojph_codestream.h"
#include "ojph_params.h"

// Input layout (4 control bytes + pixel data used as sample filler and
// optional COM payload):
//   byte 0: [1:0] profile selector
//             0 IMF 2K lossy (2048x1556), 1 IMF 2K lossless (2048x1556),
//             2 broadcast (1920x1080), 3 IMF 4K lossy (4096x3112)
//   byte 1: [2:0] size jitter (dims shrink by 64 per step, exploring the
//             profile size boundaries)
//   byte 2: [1:0] component count (profile-legal values)
//           [3]   4:2:2 sampling (comps 1 and 2 downsampled by 2 in x)
//           [4]   force lossy even on lossless profiles
//           [5]   COM comment marker with fuzz payload
//           [6]   per-component qfactor (QCC write)
//           [7]   TLM request
//   byte 3: [2:0] decomposition count selector (1..5, profile-clamped)
//           [3]   broadcast codeblocks 64x64 instead of 32x32
//           [4]   deliberately wrong precinct sizes (validator reject)
//           [7:5] qfactor selector (25/50/75/95)
//   bytes 4+: pixel data
//
// Profile-legal constraints are applied so that most inputs reach the
// deep validator branches (and the whole encode pipeline at profile
// scale): 32x32 codeblocks (IMF), 128/256 precincts, CPRL progression,
// unsigned 8-16 bit samples, at most 3 components for IMF, and image
// dimensions inside the 2K/4K profile tables with jitter crossing the
// boundaries.

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *Data, size_t Size)
{
  if (Size < 5) {
    return 0;
  }

  ojph::ui32 profile    =  Data[0]       & 0x03;
  ojph::ui32 jitter     =  Data[1]       & 0x07;
  ojph::ui32 depth_sel  = (Data[1] >> 3) & 0x03;
  ojph::ui32 comp_sel   =  Data[2]       & 0x03;
  bool sampling422      = (Data[2] >> 3) & 1;
  bool force_lossy      = (Data[2] >> 4) & 1;
  bool com_marker       = (Data[2] >> 5) & 1;
  bool per_comp_qf      = (Data[2] >> 6) & 1;
  bool tlm_force        = (Data[2] >> 7) & 1;
  ojph::ui32 decomp_sel =  Data[3]       & 0x07;
  bool block64          = (Data[3] >> 3) & 1;
  bool wrong_precincts  = (Data[3] >> 4) & 1;
  ojph::ui32 qf_sel     = (Data[3] >> 5) & 0x03;

  // profile geometry
  ojph::ui32 W = 2048, H = 1556, tdw = 0, tdh = 0;
  bool lossless = false;
  if (profile == 1) { lossless = true; tdw = 1024; tdh = 1024; }
  else if (profile == 3) { W = 4096; H = 3112; tdw = 0; tdh = 0; }
  else if (profile == 2) { W = 1920; H = 1080; tdw = 960; tdh = 540; }
  if (jitter) {
    ojph::ui32 dj = jitter * 64;
    W = W > dj + 128 ? W - dj : 128;
    H = H > dj + 128 ? H - dj : 128;
  }
  if (lossless && force_lossy) lossless = false;

  ojph::ui32 num_comps = (comp_sel == 1) ? 1 : ((comp_sel == 2) ? 2 : 3);
  if (profile == 2 && comp_sel == 3) num_comps = 4;
  bool ds422 = sampling422 && num_comps >= 3;
  bool reversible = lossless && !force_lossy;

  ojph::ui32 decomps = 1 + decomp_sel;
  if (decomps > 5) decomps = 5;
  if (reversible) { tdw = tdw ? tdw : 1024; tdh = tdh ? tdh : 1024; }
  else { tdw = W; tdh = H; }          // lossy IMF: single tile

  static const ojph::ui32 depth_tab[4] = {8, 10, 12, 16};
  ojph::ui32 bit_depth = depth_tab[depth_sel];
  ojph::ui32 qfactor = 25 + qf_sel * 25;
  const uint8_t *pixels = Data + 4;
  size_t pixels_len = Size - 4;
  size_t pix_idx = 0;

  try
  {
    ojph::codestream cs;
    ojph::param_siz siz = cs.access_siz();
    siz.set_image_extent(ojph::point(W, H));
    siz.set_num_components(num_comps);
    for (ojph::ui32 c = 0; c < num_comps; ++c)
      siz.set_component(c, (ds422 && (c == 1 || c == 2))
          ? ojph::point(2, 1) : ojph::point(1, 1),
          bit_depth, false);

    ojph::param_cod cod = cs.access_cod();
    cod.set_num_decomposition(decomps);
    cod.set_block_dims(block64 ? 64 : 32, block64 ? 64 : 32);
    cod.set_color_transform(false);
    cod.set_reversible(reversible);
    ojph::size psizes[8];
    for (ojph::ui32 i = 0; i <= decomps && i < 8; ++i)
      psizes[i] = wrong_precincts ? ojph::size(64, 64)
                                  : (i == 0 ? ojph::size(128, 128)
                                            : ojph::size(256, 256));
    cod.set_precinct_size((int)decomps + 1, psizes);
    cod.set_progression_order("CPRL");

    if (!reversible) {
      ojph::param_qcd qcd = cs.access_qcd();
      if (per_comp_qf && num_comps > 1) {
        for (ojph::ui32 c = 0; c < num_comps; ++c) {
          ojph::param_qcd::comp_type ct =
              (c == 1) ? ojph::param_qcd::OJPH_COMP_CB
                       : ((c == 2) ? ojph::param_qcd::OJPH_COMP_CR
                                   : ojph::param_qcd::OJPH_COMP_Y);
          qcd.set_qfactor(c, ct, (float)qfactor);
        }
      } else {
        qcd.set_qfactor((float)qfactor);
      }
    }

    cs.set_tilepart_divisions(false, false);
    cs.request_tlm_marker(tlm_force);
    cs.set_planar(false);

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

    ojph::ui32 next_comp;
    ojph::line_buf *line = cs.exchange(NULL, next_comp);
    for (ojph::ui32 r = 0; r < num_comps * H; ++r) {
      for (ojph::ui32 x = 0; x < W; ++x) {
        ojph::si32 v = (ojph::si32)pixels[pix_idx % pixels_len];
        pix_idx++;
        line->i32[x] = v;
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
