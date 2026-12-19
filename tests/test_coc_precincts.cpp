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
// File: test_coc_precincts.cpp
//***************************************************************************/
// A COC marker segment whose SPcoc-num_decomp selects a DFS kernel takes its
// number of decompositions, and therefore the number of PPx/PPy bytes it
// carries, from the COD.  These tests splice such a segment into an encoded
// codestream, once before the COD and once after it, and check that the
// first is refused while the second still decodes to the samples that were
// encoded.
//***************************************************************************/

#include <vector>

#include "ojph_mem.h"
#include "ojph_message.h"
#include "ojph_file.h"
#include "ojph_codestream.h"
#include "ojph_params.h"
#include "gtest/gtest.h"

using namespace ojph;

// the marker segments this file works with; see JP2K_MARKER
#define COD_MARKER_HIGH  0xFF
#define COD_MARKER_LOW   0x52
#define COC_MARKER_HIGH  0xFF
#define COC_MARKER_LOW   0x53
#define DFS_MARKER_HIGH  0xFF
#define DFS_MARKER_LOW   0x72

namespace {

  const ui32 width = 64, height = 64, num_decomps = 8;

  ///////////////////////////////////////////////////////////////////////////
  // The samples of the test image, a pattern rather than a constant so that
  // a decode that does not reproduce them would be caught.
  ///////////////////////////////////////////////////////////////////////////
  std::vector<si32> test_samples()
  {
    std::vector<si32> s((size_t)width * height);
    for (ui32 i = 0; i < width * height; ++i)
      s[i] = (si32)((i * 37 + (i >> 3)) & 0xFF);
    return s;
  }

  ///////////////////////////////////////////////////////////////////////////
  // Encodes a one component reversible image into memory.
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
    cod.set_num_decomposition((ui8)num_decomps);
    cod.set_block_dims(64, 64);
    cod.set_color_transform(false);
    cod.set_reversible(true);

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
  // A DFS marker segment of index 0 that makes every one of num_decomps
  // decomposition sub-levels a bidirectional DWT, which is what the
  // codestream was encoded with.
  ///////////////////////////////////////////////////////////////////////////
  std::vector<ui8> dfs_marker()
  {
    const ui32 num_Ddfs = (num_decomps + 3) / 4;
    const ui16 Ldfs = (ui16)(5 + num_Ddfs);

    std::vector<ui8> m;
    m.push_back(DFS_MARKER_HIGH);
    m.push_back(DFS_MARKER_LOW);
    m.push_back((ui8)(Ldfs >> 8));
    m.push_back((ui8)(Ldfs & 0xFF));
    m.push_back(0);                   // Sdfs, the index of this segment
    m.push_back(0);
    m.push_back((ui8)num_decomps);    // Ids, number of sub-levels
    for (ui32 i = 0; i < num_Ddfs; ++i)
      m.push_back(0x55);              // four sub-levels of BIDIR_DWT each
    return m;
  }

  ///////////////////////////////////////////////////////////////////////////
  // A COC marker segment for component 0 that selects the DFS kernel of
  // index 0, so that its number of decompositions comes from the COD, and
  // that carries num_precincts PPx/PPy bytes of its own.  The codeblock and
  // kernel fields repeat what the COD of the encoded codestream holds, so
  // that the segment does not change how the codestream decodes.
  ///////////////////////////////////////////////////////////////////////////
  std::vector<ui8> coc_marker(ui32 num_precincts)
  {
    const ui16 Lcoc = (ui16)(9 + num_precincts);

    std::vector<ui8> m;
    m.push_back(COC_MARKER_HIGH);
    m.push_back(COC_MARKER_LOW);
    m.push_back((ui8)(Lcoc >> 8));
    m.push_back((ui8)(Lcoc & 0xFF));
    m.push_back(0);        // Ccoc, component 0
    m.push_back(1);        // Scoc, this segment defines precinct sizes
    m.push_back(0x80);     // SPcoc-num_decomp, DFS kernel of index 0
    m.push_back(4);        // 64 wide codeblocks
    m.push_back(4);        // 64 high codeblocks
    m.push_back(0x40);     // block style, HT
    m.push_back(1);        // the reversible 5/3 kernel
    for (ui32 i = 0; i < num_precincts; ++i)
      m.push_back(0x88);   // 256 x 256 precincts
    return m;
  }

  ///////////////////////////////////////////////////////////////////////////
  // Returns the offset of the COD marker segment of an encoded codestream.
  ///////////////////////////////////////////////////////////////////////////
  size_t find_cod(const std::vector<ui8>& data)
  {
    for (size_t i = 0; i + 1 < data.size(); ++i)
      if (data[i] == COD_MARKER_HIGH && data[i + 1] == COD_MARKER_LOW)
        return i;
    return data.size();
  }

  ///////////////////////////////////////////////////////////////////////////
  // Returns a copy of a codestream that carries the DFS marker segment and
  // a COC marker segment of num_precincts precinct sizes, with the COC
  // placed before the COD when before_cod is true and after it otherwise.
  ///////////////////////////////////////////////////////////////////////////
  std::vector<ui8> with_coc(const mem_outfile& encoded, ui32 num_precincts,
                            bool before_cod)
  {
    const ui8* p = encoded.get_data();
    std::vector<ui8> data(p, p + encoded.get_used_size());

    const size_t cod = find_cod(data);
    EXPECT_LT(cod, data.size()) << "the encoder wrote no COD marker segment";

    const std::vector<ui8> dfs = dfs_marker();
    const std::vector<ui8> coc = coc_marker(num_precincts);

    // the COD marker segment ends Lcod bytes after its length field
    const size_t Lcod = ((size_t)data[cod + 2] << 8) + data[cod + 3];
    const size_t at = before_cod ? cod : cod + 2 + Lcod;
    data.insert(data.begin() + (long)at, coc.begin(), coc.end());
    data.insert(data.begin() + (long)cod, dfs.begin(), dfs.end());
    return data;
  }

}

///////////////////////////////////////////////////////////////////////////////
// Parsed before the COD, the COC carries the precinct sizes of the five
// decomposition levels the COD holds by default, not of the eight it
// declares further down the main header.  The precinct sizes of the three
// resolutions in between are then the zeros the segment was initialized
// with, so the codestream has to be refused.
TEST(CocPrecinctsTest, CocParsedBeforeCodIsRejected) {
  mem_outfile out;
  encode(out, test_samples());

  std::vector<ui8> data = with_coc(out, 6, true);
  mem_infile in;
  in.open(&data[0], data.size());
  codestream cs;
  EXPECT_THROW({
      cs.read_headers(&in);
      cs.set_planar(false);
      cs.create();
    }, std::runtime_error)
    << "a COC that carries 6 of the 9 precinct sizes was accepted";
}

///////////////////////////////////////////////////////////////////////////////
// Parsed after the COD, the same COC carries a precinct size for every
// resolution, and since it repeats the codeblock size and the kernel of the
// COD, and its precincts hold a whole resolution of this image, it decodes
// to the samples that were encoded.
TEST(CocPrecinctsTest, CocParsedAfterCodKeepsSamples) {
  const std::vector<si32> samples = test_samples();
  mem_outfile out;
  encode(out, samples);

  std::vector<ui8> data = with_coc(out, num_decomps + 1, false);
  mem_infile in;
  in.open(&data[0], data.size());
  codestream cs;
  ASSERT_NO_THROW(cs.read_headers(&in));
  cs.set_planar(false);
  cs.create();
  for (ui32 y = 0; y < height; ++y)
  {
    ui32 comp_num;
    line_buf* line = cs.pull(comp_num);
    for (ui32 x = 0; x < width; ++x)
      ASSERT_EQ(line->i32[x], samples[(size_t)y * width + x])
        << "at (" << x << ", " << y << ")";
  }
  cs.close();
}

////////////////////////////////////////////////////////////////////////////////
int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
