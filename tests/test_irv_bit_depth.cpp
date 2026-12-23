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
// File: test_irv_bit_depth.cpp
//***************************************************************************/
// Tests of the component bit depth a SIZ marker segment declares, against
// the wavelet the COD marker segment selects.  SIZ holds a bit depth of up
// to 38, and the reversible path carries those samples in 64 bit lines.  An
// irreversible component is reconstructed into a 32 bit integer line
// instead, and irv_convert_to_integer derives the limits it clamps to by
// shifting INT_MIN and INT_MAX right by 32 - bit_depth, so a bit depth
// above 32 has to be refused rather than wrap that shift amount.  Built
// with -fsanitize=shift -fno-sanitize-recover=shift these tests also check
// that no such shift is reached.
//
// The library writes the bit depth it is given, so the Ssiz field is
// rewritten in a codestream the library encoded, the way another encoder
// may have produced it.
//***************************************************************************/

#include <vector>

#include "ojph_mem.h"
#include "ojph_message.h"
#include "ojph_file.h"
#include "ojph_codestream.h"
#include "ojph_params.h"
#include "gtest/gtest.h"

using namespace ojph;

// the marker of the image and tile size marker segment; see JP2K_MARKER::SIZ
#define SIZ_MARKER_HIGH  0xFF
#define SIZ_MARKER_LOW   0x51

// Lsiz, Rsiz, the eight 32 bit extents and offsets, and Csiz precede the
// first Ssiz field
#define FIRST_SSIZ_OFFSET  (2 + 2 + 2 + 8 * 4 + 2)

namespace {
  const ui32 width = 32, height = 32;

  ///////////////////////////////////////////////////////////////////////////
  // Encodes a one component image into memory.
  ///////////////////////////////////////////////////////////////////////////
  void encode(mem_outfile& out, bool reversible)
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
    cod.set_num_decomposition(1);
    cod.set_block_dims(64, 64);
    cod.set_color_transform(false);
    cod.set_reversible(reversible);

    cs.set_planar(false);
    cs.write_headers(&out);

    ui32 next_comp;
    line_buf* cur_line = cs.exchange(NULL, next_comp);
    for (ui32 y = 0; y < height; ++y)
    {
      for (ui32 x = 0; x < width; ++x)
        cur_line->i32[x] = (si32)((x * 7 + y * 13) & 0xFF);
      cur_line = cs.exchange(cur_line, next_comp);
    }
    cs.flush();
    cs.close();
  }

  ///////////////////////////////////////////////////////////////////////////
  // Returns a copy of a codestream in which the first component of the SIZ
  // marker segment carries the given bit depth.
  ///////////////////////////////////////////////////////////////////////////
  std::vector<ui8> with_bit_depth(const mem_outfile& encoded, ui32 bit_depth)
  {
    const ui8* p = encoded.get_data();
    std::vector<ui8> data(p, p + encoded.get_used_size());

    size_t siz = data.size();
    for (size_t i = 0; i + 1 < data.size(); ++i)
      if (data[i] == SIZ_MARKER_HIGH && data[i + 1] == SIZ_MARKER_LOW)
      {
        siz = i;
        break;
      }
    EXPECT_LT(siz, data.size()) << "the encoder wrote no SIZ marker segment";
    if (siz == data.size())
      return data;

    // Ssiz holds the bit depth less one; the most significant bit, which
    // marks signed samples, is left clear
    data[siz + FIRST_SSIZ_OFFSET] = (ui8)(bit_depth - 1);
    return data;
  }

  ///////////////////////////////////////////////////////////////////////////
  // Decodes a codestream held in memory; returns false when the library
  // refuses it.
  ///////////////////////////////////////////////////////////////////////////
  bool decode(const std::vector<ui8>& data)
  {
    try
    {
      mem_infile in;
      in.open(data.data(), data.size());
      codestream cs;
      cs.read_headers(&in);
      cs.create();
      param_siz siz = cs.access_siz();
      for (ui32 y = siz.get_recon_height(0); y > 0; --y)
      {
        ui32 comp_num;
        cs.pull(comp_num);
      }
      cs.close();
      return true;
    }
    catch (...)
    {
      return false;
    }
  }
}

///////////////////////////////////////////////////////////////////////////
// An irreversible component is reconstructed into a 32 bit integer line,
// and so a bit depth that does not fit that line must be refused.
///////////////////////////////////////////////////////////////////////////
TEST(irv_bit_depth, above_32_is_refused)
{
  for (ui32 bit_depth = 33; bit_depth <= 38; ++bit_depth)
  {
    mem_outfile encoded;
    encode(encoded, false);
    EXPECT_FALSE(decode(with_bit_depth(encoded, bit_depth)))
      << "an irreversible component of bit depth " << bit_depth
      << " was accepted";
  }
}

///////////////////////////////////////////////////////////////////////////
// The largest bit depth that line holds is still decoded.
///////////////////////////////////////////////////////////////////////////
TEST(irv_bit_depth, bit_depth_32_is_decoded)
{
  mem_outfile encoded;
  encode(encoded, false);
  EXPECT_TRUE(decode(with_bit_depth(encoded, 32)));
}

///////////////////////////////////////////////////////////////////////////
// A reversible component holds the whole range SIZ allows, and none of
// these bit depths reach the conversion that clamps to a 32 bit line.
///////////////////////////////////////////////////////////////////////////
TEST(irv_bit_depth, reversible_above_32_is_decoded)
{
  for (ui32 bit_depth = 33; bit_depth <= 38; ++bit_depth)
  {
    mem_outfile encoded;
    encode(encoded, true);
    EXPECT_TRUE(decode(with_bit_depth(encoded, bit_depth)))
      << "a reversible component of bit depth " << bit_depth
      << " was refused";
  }
}
