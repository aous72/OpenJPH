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
// File: test_sigprop_bin_center64.cpp
//***************************************************************************/
// The 32 bit and the 64 bit block decoders place a magnitude the SigProp
// pass discovers at the same distance below K_max, so the same codeblock
// must decode to the same samples on either path.
//
// The codestream below is a 64x1, single component, signed 29 bit
// reversible image with one decomposition, whose LL codeblock signals two
// coding passes and 27 missing MSBs.  Its height of one leaves the LH and
// HH subbands empty, so the SPqcd exponent of the HH subband, the last byte
// of the QCD segment, changes nothing but the largest K_max of the
// component: 0xF0 keeps it at 30 and the component on 32 bit codeblock
// buffers, and 0xF8 lifts it to 31, which takes the component to 64 bit
// buffers and the 64 bit block decoder.
//***************************************************************************/

#include <cstring>

#include "ojph_mem.h"
#include "ojph_file.h"
#include "ojph_codestream.h"
#include "ojph_params.h"
#include "gtest/gtest.h"

namespace {

  const ojph::ui8 codestream_data[] = {
    0xFF, 0x4F, 0xFF, 0x51, 0x00, 0x29, 0x40, 0x00, 0x00, 0x00, 0x00, 0x40,
    0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x9C, 0x01, 0x01, 0xFF, 0x50, 0x00,
    0x08, 0x00, 0x02, 0x00, 0x00, 0x00, 0x14, 0xFF, 0x52, 0x00, 0x0C, 0x00,
    0x02, 0x00, 0x01, 0x00, 0x01, 0x04, 0x04, 0x40, 0x01, 0xFF, 0x5C, 0x00,
    0x07, 0x20, 0xF0, 0xF0, 0xF0, 0xF8, 0xFF, 0x90, 0x00, 0x0A, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x5A, 0x00, 0x01, 0xFF, 0x93, 0xC0, 0x00, 0x00, 0x06,
    0xDC, 0x30, 0x6A, 0x17, 0x97, 0x7A, 0x4F, 0x65, 0x24, 0x34, 0xEF, 0x73,
    0x00, 0xF4, 0x6B, 0x35, 0xAE, 0xBE, 0xDA, 0x6E, 0xB3, 0x75, 0x4E, 0x7E,
    0xB3, 0x5D, 0x52, 0x8D, 0x33, 0x01, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0xC0, 0x00, 0x00, 0x01, 0x6F, 0x00, 0xA1, 0xD1, 0x36, 0xE5, 0x33, 0x1C,
    0x0C, 0xAE, 0x06, 0x8C, 0xF2, 0x5C, 0x81, 0xC7, 0x6F, 0x35, 0xAE, 0xD4,
    0xD4, 0xEB, 0x9B, 0x3D, 0x35, 0x9A, 0xEB, 0xD4, 0x7C, 0xB6, 0x33, 0x01,
    0xFF, 0xD9,
  };

  // the SPqcd exponent of the (empty) HH subband
  const ojph::ui32 hh_exponent_offset = 77;

  const ojph::ui32 width = 64;

  ///////////////////////////////////////////////////////////////////////////
  // Decodes the codestream above with the given HH subband exponent, and
  // stores the one row of decoded samples in samples.
  ///////////////////////////////////////////////////////////////////////////
  void decode(ojph::ui8 hh_exponent, ojph::si32* samples)
  {
    ojph::ui8 data[sizeof(codestream_data)];
    memcpy(data, codestream_data, sizeof(data));
    data[hh_exponent_offset] = hh_exponent;

    ojph::mem_infile in;
    in.open(data, sizeof(data));

    ojph::codestream codestream;
    codestream.read_headers(&in);
    ASSERT_EQ(codestream.access_siz().get_bit_depth(0), 29u);
    codestream.create();

    ojph::ui32 comp_num;
    ojph::line_buf* line = codestream.pull(comp_num);
    ASSERT_EQ(comp_num, 0u);
    for (ojph::ui32 x = 0; x < width; ++x)
      samples[x] = line->i32[x];
    codestream.close();
  }

}

///////////////////////////////////////////////////////////////////////////////
// The same codeblock has to decode to the same samples whether the component
// uses 32 bit or 64 bit codeblock buffers
TEST(TestSigPropBinCenter64, MatchesThe32BitPath) {
  ojph::si32 buf32[width] = {0}, buf64[width] = {0};
  decode(0xF0, buf32);
  decode(0xF8, buf64);

  bool any = false;
  for (ojph::ui32 x = 0; x < width; ++x)
    any |= buf32[x] != 0;
  ASSERT_TRUE(any); // guard against both paths failing to decode

  for (ojph::ui32 x = 0; x < width; ++x)
    EXPECT_EQ(buf64[x], buf32[x]) << "sample " << x;
}

////////////////////////////////////////////////////////////////////////////////
int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
