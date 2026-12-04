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
// File: test_pull_end_of_image.cpp
//***************************************************************************/
// Tests of the end of image condition of ojph::codestream::pull().
//
// pull() hands back one reconstructed line per call and reports the
// component it belongs to; once every line of every component has been
// handed back it must report the end of the image by returning NULL.  A
// caller that keeps pulling past the last line otherwise walks the
// codestream machinery past the end of its per-component state: the
// component index runs to num_comps, which indexes the arrays of line
// buffers, of reconstructed sizes and of line counters one element past
// their ends, and the line buffer at that index is handed to the tile for
// the wavelet output to be written through.
//
// The two tests below pull exactly as many lines as the image holds, check
// that the last of them still carries the right samples, and then pull once
// more; both the planar and the interleaved sequencing are covered.

#include <cstring>
#include <vector>

#include "ojph_mem.h"
#include "ojph_file.h"
#include "ojph_codestream.h"
#include "ojph_params.h"
#include "gtest/gtest.h"

namespace {

  const ojph::ui32 width = 5;
  const ojph::ui32 height = 3;
  const ojph::ui32 num_comps = 3;
  const ojph::ui32 bit_depth = 8;

  ////////////////////////////////////////////////////////////////////////////
  // the sample at (x, y) of component c; reversible coding without a colour
  // transform carries these through the codestream unchanged
  ojph::si32 sample_of(ojph::ui32 c, ojph::ui32 x, ojph::ui32 y)
  {
    return (ojph::si32)((7 * c + 13 * x + 29 * y) & 0xFF);
  }

  ////////////////////////////////////////////////////////////////////////////
  // writes a small reversible codestream, one component after the other
  void encode(const char* filename)
  {
    ojph::codestream cs;

    ojph::param_siz siz = cs.access_siz();
    siz.set_image_extent(ojph::point(width, height));
    siz.set_num_components(num_comps);
    for (ojph::ui32 c = 0; c < num_comps; ++c)
      siz.set_component(c, ojph::point(1, 1), bit_depth, false);
    siz.set_image_offset(ojph::point(0, 0));
    siz.set_tile_size(ojph::size(width, height));
    siz.set_tile_offset(ojph::point(0, 0));

    ojph::param_cod cod = cs.access_cod();
    cod.set_num_decomposition(1);
    cod.set_block_dims(64, 64);
    cod.set_color_transform(false);
    cod.set_reversible(true);

    cs.set_planar(true);

    ojph::j2c_outfile j2c_file;
    j2c_file.open(filename);
    cs.write_headers(&j2c_file);

    ojph::ui32 next_comp;
    ojph::line_buf* cur_line = cs.exchange(NULL, next_comp);
    for (ojph::ui32 c = 0; c < num_comps; ++c)
      for (ojph::ui32 y = 0; y < height; ++y)
      {
        ASSERT_EQ(next_comp, c);
        for (ojph::ui32 x = 0; x < width; ++x)
          cur_line->i32[x] = sample_of(c, x, y);
        cur_line = cs.exchange(cur_line, next_comp);
      }

    cs.flush();
    cs.close();
  }
}

///////////////////////////////////////////////////////////////////////////////
// Planar sequencing: all the lines of one component, then the next.
TEST(TestPullEndOfImage, PlanarPullPastTheLastLine) {
  const char* filename = "pull_end_of_image_planar.j2c";
  ASSERT_NO_FATAL_FAILURE(encode(filename));

  ojph::codestream cs;
  ojph::j2c_infile j2c_file;
  j2c_file.open(filename);
  cs.read_headers(&j2c_file);
  cs.set_planar(true);
  cs.create();

  for (ojph::ui32 c = 0; c < num_comps; ++c)
    for (ojph::ui32 y = 0; y < height; ++y)
    {
      ojph::ui32 comp_num = num_comps;
      ojph::line_buf* line = cs.pull(comp_num);
      ASSERT_NE(line, (ojph::line_buf*)NULL)
        << "no line for component " << c << " row " << y;
      ASSERT_EQ(comp_num, c);
      for (ojph::ui32 x = 0; x < width; ++x)
        EXPECT_EQ(line->i32[x], sample_of(c, x, y))
          << "sample mismatch at component " << c
          << " (" << x << ", " << y << ")";
    }

  // the image is exhausted, so this call and every call after it reports
  // the end of the image rather than a line of a component that does not
  // exist
  for (int i = 0; i < 2; ++i)
  {
    ojph::ui32 comp_num = num_comps;
    EXPECT_EQ(cs.pull(comp_num), (ojph::line_buf*)NULL);
    EXPECT_LT(comp_num, num_comps);
  }

  cs.close();
}

///////////////////////////////////////////////////////////////////////////////
// Interleaved sequencing: one line of every component, then the next line.
TEST(TestPullEndOfImage, InterleavedPullPastTheLastLine) {
  const char* filename = "pull_end_of_image_interleaved.j2c";
  ASSERT_NO_FATAL_FAILURE(encode(filename));

  ojph::codestream cs;
  ojph::j2c_infile j2c_file;
  j2c_file.open(filename);
  cs.read_headers(&j2c_file);
  cs.set_planar(false);
  cs.create();

  for (ojph::ui32 y = 0; y < height; ++y)
    for (ojph::ui32 c = 0; c < num_comps; ++c)
    {
      ojph::ui32 comp_num = num_comps;
      ojph::line_buf* line = cs.pull(comp_num);
      ASSERT_NE(line, (ojph::line_buf*)NULL)
        << "no line for row " << y << " component " << c;
      ASSERT_EQ(comp_num, c);
      for (ojph::ui32 x = 0; x < width; ++x)
        EXPECT_EQ(line->i32[x], sample_of(c, x, y))
          << "sample mismatch at component " << c
          << " (" << x << ", " << y << ")";
    }

  for (int i = 0; i < 2; ++i)
  {
    ojph::ui32 comp_num = num_comps;
    EXPECT_EQ(cs.pull(comp_num), (ojph::line_buf*)NULL);
    EXPECT_LT(comp_num, num_comps);
  }

  cs.close();
}

///////////////////////////////////////////////////////////////////////////////
int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
