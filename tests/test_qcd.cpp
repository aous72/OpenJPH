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
// File: test_qcd.cpp
//***************************************************************************/
// Tests of the quantization step sizes a QCD marker segment carries.  In the
// scalar expounded form, SPqcd holds a five bit exponent and an eleven bit
// mantissa per subband, and Kmax of a subband is built from that exponent
// and the guard bits of Sqcd.  An exponent of zero is a legal field value,
// so Kmax has to stay in range for it; the segments used here are assembled
// byte by byte and spliced into a codestream the library encoded, the way
// another encoder may have produced it.
//***************************************************************************/

#include <cstdlib>
#include <vector>

#include "ojph_mem.h"
#include "ojph_message.h"
#include "ojph_file.h"
#include "ojph_codestream.h"
#include "ojph_params.h"
#include "gtest/gtest.h"

using namespace ojph;

#define QCD_MARKER_HIGH  0xFF
#define QCD_MARKER_LOW   0x5C

namespace {

  const ui32 width = 64, height = 32;
  const ui32 num_decomps = 2;

  ///////////////////////////////////////////////////////////////////////////
  // The samples of the test image, a pattern rather than a constant so that
  // a quantizer that is off by a factor of two would be caught.
  ///////////////////////////////////////////////////////////////////////////
  std::vector<si32> test_samples()
  {
    std::vector<si32> s((size_t)width * height);
    for (ui32 i = 0; i < width * height; ++i)
      s[i] = (si32)((i * 37 + (i >> 3)) & 0xFF);
    return s;
  }

  ///////////////////////////////////////////////////////////////////////////
  // Encodes a one component irreversible image into memory, so that the QCD
  // the encoder writes is the scalar expounded one.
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
    cod.set_num_decomposition(num_decomps);
    cod.set_block_dims(64, 64);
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
  // Returns a copy of a codestream whose QCD segment is a scalar expounded
  // one with the given number of guard bits, and the given exponent and a
  // zero mantissa on every subband of a bi-directional wavelet.
  ///////////////////////////////////////////////////////////////////////////
  std::vector<ui8> with_qcd(const mem_outfile& encoded, ui8 guard_bits,
                            ui8 exponent)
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
    const ui32 old_len =
      2 + (((ui32)data[qcd + 2] << 8) | data[qcd + 3]);

    const ui32 num_subbands = 3 * num_decomps + 1;
    // Lqcd itself, Sqcd, and two bytes for every subband
    const ui16 Lqcd = (ui16)(2 + 1 + 2 * num_subbands);

    std::vector<ui8> m;
    m.push_back(QCD_MARKER_HIGH);
    m.push_back(QCD_MARKER_LOW);
    m.push_back((ui8)(Lqcd >> 8));
    m.push_back((ui8)(Lqcd & 0xFF));
    m.push_back((ui8)((guard_bits << 5) | 2));  // scalar expounded
    for (ui32 s = 0; s < num_subbands; ++s)
    {
      const ui16 SPqcd = (ui16)(exponent << 11);
      m.push_back((ui8)(SPqcd >> 8));
      m.push_back((ui8)(SPqcd & 0xFF));
    }

    data.erase(data.begin() + (long)qcd, data.begin() + (long)(qcd + old_len));
    data.insert(data.begin() + (long)qcd, m.begin(), m.end());
    return data;
  }

  ///////////////////////////////////////////////////////////////////////////
  // Decodes a whole codestream held in memory.
  ///////////////////////////////////////////////////////////////////////////
  void decode(const std::vector<ui8>& data, std::vector<si32>& samples)
  {
    samples.resize((size_t)width * height);
    mem_infile in;
    in.open(&data[0], data.size());
    codestream cs;
    cs.read_headers(&in);
    cs.set_planar(false);
    cs.create();
    for (ui32 y = 0; y < height; ++y)
    {
      ui32 comp_num;
      line_buf* line = cs.pull(comp_num);
      for (ui32 x = 0; x < width; ++x)
        samples[(size_t)y * width + x] = line->i32[x];
    }
    cs.close();
  }

}

///////////////////////////////////////////////////////////////////////////////
// With no guard bits, an exponent of zero puts Kmax one below zero.  Kmax is
// unsigned, so it has to be left at zero, rather than wrapped to 0xFFFFFFFF,
// which passes the check against the missing MSBs of a codeblock and then
// shifts a 32 bit value by 32 while the subband step size is scaled.
TEST(QcdTest, ZeroExponentWithNoGuardBitsDoesNotWrapKmax) {
  mem_outfile out;
  encode(out, test_samples());

  std::vector<ui8> data = with_qcd(out, 0, 0);
  std::vector<si32> samples;
  EXPECT_THROW(decode(data, samples), std::runtime_error)
    << "a Kmax of zero accepted a codeblock with missing MSBs";
}

///////////////////////////////////////////////////////////////////////////////
// An exponent of one with no guard bits also puts Kmax at zero, and is the
// smallest exponent that needs no clamping, so the two have to agree
TEST(QcdTest, ExponentOfOneWithNoGuardBitsBehavesTheSameWay) {
  mem_outfile out;
  encode(out, test_samples());

  std::vector<ui8> data = with_qcd(out, 0, 1);
  std::vector<si32> samples;
  EXPECT_THROW(decode(data, samples), std::runtime_error)
    << "a Kmax of zero accepted a codeblock with missing MSBs";
}

///////////////////////////////////////////////////////////////////////////////
// The step sizes the encoder writes are untouched, so an irreversible
// codestream still decodes to the samples that went in
TEST(QcdTest, EncodedStepSizesStillDecode) {
  const std::vector<si32> source = test_samples();
  mem_outfile out;
  encode(out, source);

  const ui8* p = out.get_data();
  std::vector<ui8> data(p, p + out.get_used_size());
  std::vector<si32> samples;
  ASSERT_NO_THROW(decode(data, samples));
  for (size_t i = 0; i < source.size(); ++i)
    ASSERT_LE(abs(samples[i] - source[i]), 4)
      << "at sample " << i;
}

////////////////////////////////////////////////////////////////////////////////
int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
