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
// File: test_rct_precision.cpp
//***************************************************************************/
// The reversible colour transform reads one line of each of the first three
// components and writes the three lines of the tile, so the three components
// must hold their samples in the same number of bits; rct_backward picks the
// width from the first component only.  The width follows from the largest
// K_max of the quantization marker segment that serves a component, so a QCC
// that serves one colour component alone can move that component to 64 bit
// samples while the other two stay at 32 bit.  The library writes one QCC per
// component at most, so the segments here are assembled byte by byte and
// spliced into the main header of a codestream the library encoded.
//***************************************************************************/

#include <vector>

#include "ojph_mem.h"
#include "ojph_file.h"
#include "ojph_codestream.h"
#include "ojph_params.h"
#include "gtest/gtest.h"

using namespace ojph;

#define QCD_MARKER_HIGH  0xFF
#define QCD_MARKER_LOW   0x5C
#define QCC_MARKER_HIGH  0xFF
#define QCC_MARKER_LOW   0x5D

namespace {

  const ui32 cs_width = 32, cs_height = 32;
  const ui32 cs_num_comps = 3, cs_num_decomps = 1;

  ///////////////////////////////////////////////////////////////////////////
  // The samples of the test image, a pattern rather than a constant so that
  // a colour transform that does not invert exactly would be caught.
  ///////////////////////////////////////////////////////////////////////////
  si32 test_sample(ui32 comp_num, ui32 x, ui32 y)
  { return (si32)((x * 7 + y * 13 + comp_num * 29) & 0xFF); }

  ///////////////////////////////////////////////////////////////////////////
  // Encodes a three component reversible image that employs the colour
  // transform into memory.
  ///////////////////////////////////////////////////////////////////////////
  void encode(mem_outfile& out)
  {
    out.open();
    codestream cs;

    param_siz siz = cs.access_siz();
    siz.set_image_extent(point(cs_width, cs_height));
    siz.set_image_offset(point(0, 0));
    siz.set_tile_size(size(cs_width, cs_height));
    siz.set_tile_offset(point(0, 0));
    siz.set_num_components(cs_num_comps);
    for (ui32 c = 0; c < cs_num_comps; ++c)
      siz.set_component(c, point(1, 1), 8, false);

    param_cod cod = cs.access_cod();
    cod.set_num_decomposition(cs_num_decomps);
    cod.set_block_dims(64, 64);
    cod.set_color_transform(true);
    cod.set_reversible(true);

    cs.set_planar(false);
    cs.write_headers(&out);

    ui32 next_comp;
    line_buf* cur_line = cs.exchange(NULL, next_comp);
    for (ui32 y = 0; y < cs_height; ++y)
      for (ui32 c = 0; c < cs_num_comps; ++c)
      {
        for (ui32 x = 0; x < cs_width; ++x)
          cur_line->i32[x] = test_sample(next_comp, x, y);
        cur_line = cs.exchange(cur_line, next_comp);
      }
    cs.flush();
    cs.close();
  }

  ///////////////////////////////////////////////////////////////////////////
  // Returns the codestream with a QCC for one component spliced after the
  // QCD.  The QCC repeats the step sizes of the QCD, so every subband the
  // component has keeps the K_max it had, and then carries three more
  // entries, for a decomposition level the component does not have, whose
  // exponent is the largest a 32 bit sample admits.  Those entries raise the
  // largest K_max of the component, and with it the number of bits its
  // samples are held in, and nothing else.
  ///////////////////////////////////////////////////////////////////////////
  std::vector<ui8> with_qcc(const mem_outfile& encoded, ui8 comp_num)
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
    const ui8 Sqcd = data[qcd + 4];
    const ui32 num_steps = Lqcd - 3;  // reversible, one byte per subband

    std::vector<ui8> m;
    m.push_back(QCC_MARKER_HIGH);
    m.push_back(QCC_MARKER_LOW);
    // Lqcc itself, Cqcc, Sqcc, and one byte for every step size
    const ui16 Lqcc = (ui16)(2 + 1 + 1 + num_steps + 3);
    m.push_back((ui8)(Lqcc >> 8));
    m.push_back((ui8)(Lqcc & 0xFF));
    m.push_back(comp_num);
    m.push_back(Sqcd);
    for (ui32 i = 0; i < num_steps; ++i)
      m.push_back(data[qcd + 5 + i]);
    for (ui32 i = 0; i < 3; ++i)
      m.push_back((ui8)(31 << 3));

    data.insert(data.begin() + (long)(qcd + 2 + Lqcd), m.begin(), m.end());
    return data;
  }

}

///////////////////////////////////////////////////////////////////////////////
// A QCC that serves one colour component alone must not leave that component
// holding its samples in a different number of bits than the other two, so a
// reversible image still comes back exactly as it was encoded
TEST(RctPrecisionTest, QccOnOneColourComponentStillRoundTrips) {
  mem_outfile out;
  encode(out);

  for (ui8 comp_num = 0; comp_num < 3; ++comp_num)
  {
    std::vector<ui8> data = with_qcc(out, comp_num);
    mem_infile in;
    in.open(&data[0], data.size());

    codestream cs;
    cs.read_headers(&in);
    cs.set_planar(false);
    cs.create();

    for (ui32 y = 0; y < cs_height; ++y)
      for (ui32 c = 0; c < cs_num_comps; ++c)
      {
        ui32 decoded_comp = 0;
        line_buf* line = cs.pull(decoded_comp);
        ASSERT_EQ(decoded_comp, c);
        for (ui32 x = 0; x < cs_width; ++x)
          ASSERT_EQ(line->i32[x], test_sample(c, x, y))
            << "QCC on component " << (int)comp_num << ", component " << c
            << " line " << y << " sample " << x;
      }
    cs.close();
  }
}
