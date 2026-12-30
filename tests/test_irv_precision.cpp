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
// File: test_irv_precision.cpp
//***************************************************************************/
// param_qcd::propose_precision derives the number of bits a sample of a
// component is held in from the quantization step sizes of its QCD or QCC
// marker segment, and a codeblock stores its samples in 64 bits when that
// number exceeds 32.  An irreversible component carries its samples in 32
// bit floats, from the subband line up, so a codestream whose quantization
// step sizes ask for more than 32 bits on an irreversible component has to
// be rejected.  The step sizes the library writes are well below that, so
// the QCD of an encoded codestream is edited here, the way another encoder
// may have written it.
//***************************************************************************/

#include <stdexcept>
#include <vector>

#include "ojph_mem.h"
#include "ojph_file.h"
#include "ojph_codestream.h"
#include "ojph_params.h"
#include "gtest/gtest.h"

using namespace ojph;

#define QCD_MARKER_HIGH  0xFF
#define QCD_MARKER_LOW   0x5C

namespace {

  const ui32 width = 1024, height = 8;

  ///////////////////////////////////////////////////////////////////////////
  // The samples of the test image, a pattern rather than a constant so that
  // the codeblocks of the image carry data.
  ///////////////////////////////////////////////////////////////////////////
  std::vector<si32> test_samples()
  {
    std::vector<si32> s((size_t)width * height);
    for (ui32 i = 0; i < width * height; ++i)
      s[i] = (si32)((i * 37 + (i >> 3)) & 0xFF);
    return s;
  }

  ///////////////////////////////////////////////////////////////////////////
  // Encodes a one component irreversible image into memory, with codeblocks
  // narrower than the image so that a subband line receives more than one
  // codeblock.
  ///////////////////////////////////////////////////////////////////////////
  void encode(mem_outfile& out, const std::vector<si32>& samples)
  {
    out.open();
    codestream cs;

    param_siz siz = cs.access_siz();
    siz.set_image_extent(point(width, height));
    siz.set_image_offset(point(0, 0));
    siz.set_tile_size(size(width, height));
    siz.set_tile_offset(point(0, 0));
    siz.set_num_components(1);
    siz.set_component(0, point(1, 1), 8, false);

    param_cod cod = cs.access_cod();
    cod.set_num_decomposition(0);
    cod.set_block_dims(4, 4);
    cod.set_color_transform(false);
    cod.set_reversible(false);

    cs.set_planar(false);
    cs.write_headers(&out);

    ui32 next_comp;
    line_buf* cur_line = cs.exchange(NULL, next_comp);
    for (ui32 y = 0; y < height; ++y)
    {
      for (ui32 x = 0; x < width; ++x)
        cur_line->i32[x] = samples[(size_t)y * width + x];
      cur_line = cs.exchange(cur_line, next_comp);
    }
    cs.flush();
    cs.close();
  }

  ///////////////////////////////////////////////////////////////////////////
  // Returns a copy of a codestream in which every quantization step size of
  // the QCD marker segment carries the exponent exp.  Kmax of a subband is
  // that exponent less one, plus the guard bits, and propose_precision adds
  // two to the largest Kmax of the component.
  ///////////////////////////////////////////////////////////////////////////
  std::vector<ui8> with_qcd_exponent(const mem_outfile& encoded, ui32 exp)
  {
    const ui8* p = encoded.get_data();
    std::vector<ui8> data(p, p + encoded.get_used_size());

    size_t qcd = data.size();
    for (size_t i = 0; i + 1 < data.size(); ++i)
      if (data[i] == QCD_MARKER_HIGH && data[i + 1] == QCD_MARKER_LOW)
      {
        qcd = i;
        break;
      }
    EXPECT_LT(qcd, data.size()) << "the encoder wrote no QCD marker segment";

    const ui32 Lqcd = ((ui32)data[qcd + 2] << 8) | data[qcd + 3];
    EXPECT_EQ(data[qcd + 4] & 0x1F, 2) << "the QCD is not scalar expounded";
    EXPECT_EQ(data[qcd + 4] >> 5, 1) << "the QCD has no single guard bit";
    const ui32 num_subbands = (Lqcd - 3) / 2;
    for (ui32 i = 0; i < num_subbands; ++i)
    {
      const size_t o = qcd + 5 + 2 * (size_t)i;
      const ui32 step = ((ui32)data[o] << 8) | data[o + 1];
      const ui32 t = (exp << 11) | (step & 0x7FF);
      data[o] = (ui8)(t >> 8);
      data[o + 1] = (ui8)(t & 0xFF);
    }
    return data;
  }

}

///////////////////////////////////////////////////////////////////////////////
// An exponent of 31 and one guard bit give a Kmax of 31, so the component
// asks for 33 bit samples, which the irreversible path cannot carry
TEST(IrvPrecisionTest, MoreThan32BitsOnIrreversibleIsRejected) {
  mem_outfile out;
  encode(out, test_samples());

  std::vector<ui8> data = with_qcd_exponent(out, 31);
  mem_infile in;
  in.open(&data[0], data.size());
  codestream cs;
  ASSERT_NO_THROW(cs.read_headers(&in));
  cs.set_planar(false);
  EXPECT_THROW(cs.create(), std::runtime_error);
}

///////////////////////////////////////////////////////////////////////////////
// An exponent of 30 asks for 32 bit samples, the widest the irreversible
// path carries, and still decodes
TEST(IrvPrecisionTest, ThirtyTwoBitsOnIrreversibleIsAccepted) {
  const std::vector<si32> samples = test_samples();
  mem_outfile out;
  encode(out, samples);

  std::vector<ui8> data = with_qcd_exponent(out, 30);
  mem_infile in;
  in.open(&data[0], data.size());
  codestream cs;
  ASSERT_NO_THROW(cs.read_headers(&in));
  cs.set_planar(false);
  ASSERT_NO_THROW(cs.create());
  for (ui32 y = 0; y < height; ++y)
  {
    ui32 comp_num;
    ASSERT_NO_THROW(cs.pull(comp_num));
  }
  cs.close();
}

///////////////////////////////////////////////////////////////////////////////
// The step sizes the library writes keep an irreversible component on the 32
// bit path, so an unedited codestream round trips
TEST(IrvPrecisionTest, EncodedIrreversibleImageDecodes) {
  const std::vector<si32> samples = test_samples();
  mem_outfile out;
  encode(out, samples);

  mem_infile in;
  in.open(out.get_data(), out.get_used_size());
  codestream cs;
  ASSERT_NO_THROW(cs.read_headers(&in));
  cs.set_planar(false);
  ASSERT_NO_THROW(cs.create());
  for (ui32 y = 0; y < height; ++y)
  {
    ui32 comp_num;
    line_buf* line = cs.pull(comp_num);
    for (ui32 x = 0; x < width; ++x)
      ASSERT_NEAR(line->i32[x], samples[(size_t)y * width + x], 2)
        << "at (" << x << ", " << y << ")";
  }
  cs.close();
}

////////////////////////////////////////////////////////////////////////////////
int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
