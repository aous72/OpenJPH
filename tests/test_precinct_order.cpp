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
// File: test_precinct_order.cpp
//***************************************************************************/
// The RPCL, PCRL and CPRL progression orders pick the next precinct to
// parse by comparing the image point of the top left precinct of every
// candidate component/resolution.  The codestream below is a 16x16, three
// component, 8 bit reversible image whose image offset is 0x80000000, so
// every one of those image points is larger than INT_MAX.  It carries one
// decomposition level, 8x8 precincts, and a tile part made of empty
// packets.
//***************************************************************************/

#include <cstring>
#include <stdexcept>

#include "ojph_mem.h"
#include "ojph_file.h"
#include "ojph_codestream.h"
#include "ojph_params.h"
#include "gtest/gtest.h"

namespace {

  const ojph::ui8 codestream_data[] = {
    0xFF, 0x4F, 0xFF, 0x51, 0x00, 0x2F, 0x40, 0x00, 0x80, 0x00, 0x00, 0x10,
    0x80, 0x00, 0x00, 0x10, 0x80, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x10, 0x01, 0x00, 0x00, 0x10, 0x7F, 0x00, 0x00, 0x00,
    0x7F, 0x00, 0x00, 0x00, 0x00, 0x03, 0x07, 0x01, 0x01, 0x07, 0x01, 0x01,
    0x07, 0x01, 0x01, 0xFF, 0x50, 0x00, 0x08, 0x00, 0x02, 0x00, 0x00, 0x00,
    0x01, 0xFF, 0x52, 0x00, 0x0E, 0x01, 0x02, 0x00, 0x01, 0x00, 0x01, 0x04,
    0x04, 0x40, 0x01, 0x33, 0x33, 0xFF, 0x5C, 0x00, 0x07, 0x40, 0x40, 0x40,
    0x40, 0x40, 0xFF, 0x90, 0x00, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1E,
    0x00, 0x01, 0xFF, 0x93, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xD9,
  };

  const ojph::ui32 width = 16, height = 16, num_comps = 3;
  // SGcod progression order, the sixth byte of the COD marker segment
  const ojph::ui32 prog_order_loc = 66;

  ///////////////////////////////////////////////////////////////////////////
  // Decodes the codestream above with the given progression order.  All of
  // its packets are empty, so every sample must be the mid level of an
  // unsigned 8 bit component.
  ///////////////////////////////////////////////////////////////////////////
  void decode(ojph::ui8 prog_order)
  {
    ojph::ui8 data[sizeof(codestream_data)];
    memcpy(data, codestream_data, sizeof(codestream_data));
    ASSERT_EQ(data[prog_order_loc], 2);
    data[prog_order_loc] = prog_order;

    ojph::mem_infile in;
    in.open(data, sizeof(data));

    ojph::codestream codestream;
    codestream.read_headers(&in);
    ASSERT_EQ(codestream.access_siz().get_num_components(), 3u);
    codestream.create();

    for (ojph::ui32 c = 0; c < num_comps; ++c)
      for (ojph::ui32 y = 0; y < height; ++y)
      {
        ojph::ui32 comp_num;
        ojph::line_buf* line = codestream.pull(comp_num);
        ASSERT_EQ(comp_num, c);
        for (ojph::ui32 x = 0; x < width; ++x)
          ASSERT_EQ(line->i32[x], 128);
      }
    codestream.close();
  }

}

///////////////////////////////////////////////////////////////////////////////
TEST(TestPrecinctOrder, LargeImagePointRPCL) {
  decode(2);
}

///////////////////////////////////////////////////////////////////////////////
TEST(TestPrecinctOrder, LargeImagePointPCRL) {
  decode(3);
}

///////////////////////////////////////////////////////////////////////////////
TEST(TestPrecinctOrder, LargeImagePointCPRL) {
  decode(4);
}

////////////////////////////////////////////////////////////////////////////////
int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
