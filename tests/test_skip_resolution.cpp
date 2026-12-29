//***************************************************************************/
// This software is released under the 2-Clause BSD license, included
// below.
//
// Copyright (c) 2019, Aous Naman
// Copyright (c) 2019, Kakadu Software Pty Ltd, Australia
// Copyright (c) 2019, The University of New South Wales, Australia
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
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS
// IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
// TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
// PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
// TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
// PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
// LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
// NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
// SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
//***************************************************************************/
// This file is part of the OpenJPH software implementation.
// File: test_skip_resolution.cpp
//***************************************************************************/
// Tests of codestreams decoded at a reduced resolution, through
// codestream::restrict_input_resolution.  The reconstruction downsampling of
// a component is two raised to the number of skipped resolutions, times the
// component downsampling of the SIZ marker segment, and it divides the image
// extent.  A codestream may carry up to 32 decomposition levels, so that
// product can reach or pass 2^32, where it wraps to zero and the division
// faults; built with -fsanitize=shift,integer-divide-by-zero
// -fno-sanitize-recover these tests also check that the shift by the number
// of skipped resolutions stays in range.
//***************************************************************************/

#include <vector>

#include "ojph_mem.h"
#include "ojph_message.h"
#include "ojph_file.h"
#include "ojph_codestream.h"
#include "ojph_params.h"
#include "gtest/gtest.h"

using namespace ojph;

namespace {

  const ui32 image_width = 64;
  const ui32 image_height = 64;

  ///////////////////////////////////////////////////////////////////////////
  // The samples of one component of the test image, a pattern rather than a
  // constant so that a round trip that is not exact would be caught.
  ///////////////////////////////////////////////////////////////////////////
  std::vector<si32> test_samples(ui32 width, ui32 height, ui32 comp_num)
  {
    std::vector<si32> s((size_t)width * height);
    for (ui32 i = 0; i < width * height; ++i)
      s[i] = (si32)((i * 37 + comp_num * 11) & 0xFF);
    return s;
  }

  ///////////////////////////////////////////////////////////////////////////
  // Encodes a three component reversible image into memory, where the second
  // and the third component are downsampled by two in both directions, the
  // way a chroma subsampled image is carried.
  ///////////////////////////////////////////////////////////////////////////
  void encode(mem_outfile& out, ui32 num_decomps,
              std::vector<si32> samples[3])
  {
    out.open();
    codestream cs;

    param_siz siz = cs.access_siz();
    siz.set_image_extent(point(image_width, image_height));
    siz.set_image_offset(point(0, 0));
    siz.set_tile_size(size(image_width, image_height));
    siz.set_tile_offset(point(0, 0));
    siz.set_num_components(3);
    siz.set_component(0, point(1, 1), 8, false);
    siz.set_component(1, point(2, 2), 8, false);
    siz.set_component(2, point(2, 2), 8, false);

    param_cod cod = cs.access_cod();
    cod.set_num_decomposition(num_decomps);
    cod.set_block_dims(64, 64);
    cod.set_color_transform(false);
    cod.set_reversible(true);

    cs.set_planar(true);
    cs.write_headers(&out);

    ui32 next_comp;
    line_buf* cur_line = cs.exchange(NULL, next_comp);
    for (ui32 c = 0; c < 3; ++c)
    {
      ui32 w = siz.get_recon_width(c), h = siz.get_recon_height(c);
      samples[c] = test_samples(w, h, c);
      for (ui32 y = 0; y < h; ++y)
      {
        for (ui32 x = 0; x < w; ++x)
          cur_line->i32[x] = samples[c][(size_t)y * w + x];
        cur_line = cs.exchange(cur_line, next_comp);
      }
    }
    cs.flush();
    cs.close();
  }

  ///////////////////////////////////////////////////////////////////////////
  // Decodes every line of a codestream held in memory, after asking for the
  // given number of resolutions to be skipped, and returns the reconstructed
  // size of each component.
  ///////////////////////////////////////////////////////////////////////////
  void decode(const mem_outfile& out, ui32 skipped_resolutions,
              size recon[3], std::vector<si32> samples[3])
  {
    mem_infile in;
    in.open(out.get_data(), out.get_used_size());

    codestream cs;
    cs.read_headers(&in);
    cs.restrict_input_resolution(skipped_resolutions, skipped_resolutions);
    cs.set_planar(true);
    cs.create();

    param_siz siz = cs.access_siz();
    for (ui32 c = 0; c < 3; ++c)
    {
      recon[c].w = siz.get_recon_width(c);
      recon[c].h = siz.get_recon_height(c);
      samples[c].clear();
    }
    for (ui32 c = 0; c < 3; ++c)
      for (ui32 y = 0; y < recon[c].h; ++y)
      {
        ui32 comp_num;
        line_buf* line = cs.pull(comp_num);
        ASSERT_EQ(comp_num, c);
        for (ui32 x = 0; x < recon[c].w; ++x)
          samples[c].push_back(line->i32[x]);
      }
    cs.close();
  }
}

///////////////////////////////////////////////////////////////////////////////
// A component downsampled by two, in a codestream that carries the largest
// number of decomposition levels the format allows, puts the reconstruction
// downsampling at 2^32.  Decoding must still reach the end of the image.
///////////////////////////////////////////////////////////////////////////////
TEST(TestSkipResolution, DownsampledComponentAt31Decompositions) {
  mem_outfile out;
  std::vector<si32> enc[3], dec[3];
  encode(out, 31, enc);

  size recon[3];
  decode(out, 31, recon, dec);
  for (ui32 c = 0; c < 3; ++c)
  {
    EXPECT_LE(recon[c].w, 1u) << "component " << c;
    EXPECT_LE(recon[c].h, 1u) << "component " << c;
    EXPECT_EQ(dec[c].size(), (size_t)recon[c].w * recon[c].h);
  }
}

///////////////////////////////////////////////////////////////////////////////
// Skipping all 32 decomposition levels of a codestream shifts one by 32.
///////////////////////////////////////////////////////////////////////////////
TEST(TestSkipResolution, All32DecompositionsSkipped) {
  mem_outfile out;
  std::vector<si32> enc[3], dec[3];
  encode(out, 32, enc);

  size recon[3];
  decode(out, 32, recon, dec);
  for (ui32 c = 0; c < 3; ++c)
  {
    EXPECT_LE(recon[c].w, 1u) << "component " << c;
    EXPECT_LE(recon[c].h, 1u) << "component " << c;
  }
}

///////////////////////////////////////////////////////////////////////////////
// The resolutions that a reader actually asks for are unaffected: nothing
// skipped round trips exactly, and two skipped halves each dimension twice.
///////////////////////////////////////////////////////////////////////////////
TEST(TestSkipResolution, FineResolutionsUnchanged) {
  mem_outfile out;
  std::vector<si32> enc[3], dec[3];
  encode(out, 31, enc);

  size recon[3];
  decode(out, 0, recon, dec);
  EXPECT_EQ(recon[0].w, image_width);
  EXPECT_EQ(recon[0].h, image_height);
  EXPECT_EQ(recon[1].w, image_width / 2);
  EXPECT_EQ(recon[1].h, image_height / 2);
  for (ui32 c = 0; c < 3; ++c)
    EXPECT_EQ(dec[c], enc[c]) << "component " << c;

  decode(out, 2, recon, dec);
  EXPECT_EQ(recon[0].w, image_width / 4);
  EXPECT_EQ(recon[0].h, image_height / 4);
  EXPECT_EQ(recon[1].w, image_width / 8);
  EXPECT_EQ(recon[1].h, image_height / 8);
  for (ui32 c = 0; c < 3; ++c)
    EXPECT_EQ(dec[c].size(), (size_t)recon[c].w * recon[c].h);
}

////////////////////////////////////////////////////////////////////////////////
int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
