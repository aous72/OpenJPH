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
// File: test_dfs.cpp
//***************************************************************************/
// Tests of the downsampling factor styles (DFS) marker segment of JPEG2000
// Part 2.  The library reads DFS marker segments but does not write them, so
// the segment used here is assembled byte by byte and spliced into the main
// header of a codestream the library encoded, together with the COC segments
// that point the components at it, the way another encoder may have produced
// it.
//
// A DFS segment says, per decomposition level, whether the level is
// transformed along both axes, one axis, or neither.  Dropping resolutions
// from a component that references such a segment therefore downsamples it by
// less than two per dropped resolution, so the reconstruction grid is a
// property of the component rather than of the number of dropped
// resolutions.  Both passes of the fixed allocator have to agree on it: when
// the pre-allocation pass reserves less than the finalize pass hands out, the
// decoder writes past the end of its one allocation while it pulls the lines
// below.  That shows up as the assertion in mem_fixed_allocator, or, with
// NDEBUG, as an ASan heap-buffer-overflow in the colour conversion.
//***************************************************************************/

#include <vector>

#include "ojph_mem.h"
#include "ojph_message.h"
#include "ojph_file.h"
#include "ojph_codestream.h"
#include "ojph_params.h"
#include "gtest/gtest.h"

using namespace ojph;

// see JP2K_MARKER::DFS, JP2K_MARKER::COC, JP2K_MARKER::COD and
// JP2K_MARKER::SOT
#define DFS_MARKER_HIGH  0xFF
#define DFS_MARKER_LOW   0x72
#define COC_MARKER_HIGH  0xFF
#define COC_MARKER_LOW   0x53
#define COD_MARKER_HIGH  0xFF
#define COD_MARKER_LOW   0x52
#define SOT_MARKER_HIGH  0xFF
#define SOT_MARKER_LOW   0x90

namespace {

  // A wide image, because the pre-allocation shortfall this exercises is
  // proportional to the width of a line, while the 5% of slack the allocator
  // adds to its one allocation is proportional to the whole codestream.
  const ui32 test_width  = 8192;
  const ui32 test_height = 8;
  const ui32 test_num_comps = 3;
  const ui32 test_num_decomps = 5;

  ///////////////////////////////////////////////////////////////////////////
  // The samples of the test image, a pattern rather than a constant so that
  // the codeblocks carry data.
  ///////////////////////////////////////////////////////////////////////////
  si32 test_sample(ui32 comp, ui32 x, ui32 y)
  {
    return (si32)((x * 37 + y * 11 + comp * 53) & 0xFF);
  }

  ///////////////////////////////////////////////////////////////////////////
  // Encodes a three component reversible image, with the colour transform,
  // into memory.  The codeblocks are 1024 by 4 and the precincts 2048 by 8,
  // so that a line of the image is a sizeable part of what the decoder
  // allocates.
  ///////////////////////////////////////////////////////////////////////////
  void encode(mem_outfile& out)
  {
    out.open();
    codestream cs;

    param_siz siz = cs.access_siz();
    siz.set_image_extent(point(test_width, test_height));
    siz.set_image_offset(point(0, 0));
    siz.set_tile_size(size(test_width, test_height));
    siz.set_tile_offset(point(0, 0));
    siz.set_num_components(test_num_comps);
    for (ui32 c = 0; c < test_num_comps; ++c)
      siz.set_component(c, point(1, 1), 8, false);

    param_cod cod = cs.access_cod();
    cod.set_num_decomposition(test_num_decomps);
    cod.set_block_dims(1024, 4);
    size precinct(2048, 8);
    cod.set_precinct_size(1, &precinct);
    cod.set_color_transform(true);
    cod.set_reversible(true);

    cs.set_planar(false);
    cs.write_headers(&out);

    ui32 next_comp;
    line_buf* cur_line = cs.exchange(NULL, next_comp);
    for (ui32 y = 0; y < test_height; ++y)
      for (ui32 c = 0; c < test_num_comps; ++c)
      {
        for (ui32 x = 0; x < test_width; ++x)
          cur_line->i32[x] = test_sample(next_comp, x, y);
        cur_line = cs.exchange(cur_line, next_comp);
      }
    cs.flush();
    cs.close();
  }

  ///////////////////////////////////////////////////////////////////////////
  // Builds a DFS marker segment with the index dfs_idx, giving it one two bit
  // entry per decomposition level, the first level first.
  ///////////////////////////////////////////////////////////////////////////
  std::vector<ui8> dfs_marker(ui16 dfs_idx, const std::vector<ui8>& dwt_types)
  {
    const size_t num_bytes = (dwt_types.size() + 3) / 4;
    std::vector<ui8> Ddfs(num_bytes, 0);
    for (size_t i = 0; i < dwt_types.size(); ++i)
      Ddfs[i / 4] =
        (ui8)(Ddfs[i / 4] | (dwt_types[i] << (6 - 2 * (i & 3))));

    // Ldfs itself, Sdfs, Ids, and the entries
    const ui16 Ldfs = (ui16)(2 + 2 + 1 + num_bytes);

    std::vector<ui8> m;
    m.push_back(DFS_MARKER_HIGH);
    m.push_back(DFS_MARKER_LOW);
    m.push_back((ui8)(Ldfs >> 8));
    m.push_back((ui8)(Ldfs & 0xFF));
    m.push_back((ui8)(dfs_idx >> 8));
    m.push_back((ui8)(dfs_idx & 0xFF));
    m.push_back((ui8)dwt_types.size());
    m.insert(m.end(), Ddfs.begin(), Ddfs.end());
    return m;
  }

  ///////////////////////////////////////////////////////////////////////////
  // Builds a COC marker segment that repeats the coding style of the COD
  // segment cod, for the component comp_idx, and that selects the DFS
  // segment of index dfs_idx.  Only up to 256 components are needed here, so
  // Ccoc is one byte.
  ///////////////////////////////////////////////////////////////////////////
  std::vector<ui8> coc_marker(const ui8* cod, ui8 comp_idx, ui8 dfs_idx)
  {
    const ui8 Scod = cod[4];
    const ui8 num_decomp = cod[9];
    const ui8 precincts = (ui8)((Scod & 1) ? num_decomp + 1 : 0);

    std::vector<ui8> sp;
    sp.push_back(comp_idx);
    sp.push_back((ui8)(Scod & 1));             // Scoc
    sp.push_back((ui8)(0x80 | dfs_idx));       // SPcoc, DFS flag and index
    sp.push_back(cod[10]);                     // codeblock width
    sp.push_back(cod[11]);                     // codeblock height
    sp.push_back(cod[12]);                     // codeblock style
    sp.push_back(cod[13]);                     // wavelet kernel
    for (ui8 i = 0; i < precincts; ++i)
      sp.push_back(cod[14 + i]);

    const ui16 Lcoc = (ui16)(2 + sp.size());

    std::vector<ui8> m;
    m.push_back(COC_MARKER_HIGH);
    m.push_back(COC_MARKER_LOW);
    m.push_back((ui8)(Lcoc >> 8));
    m.push_back((ui8)(Lcoc & 0xFF));
    m.insert(m.end(), sp.begin(), sp.end());
    return m;
  }

  ///////////////////////////////////////////////////////////////////////////
  // Returns a copy of a codestream whose main header carries a DFS segment
  // of index 0 that holds dwt_types, and a COC segment per component that
  // selects it.
  ///////////////////////////////////////////////////////////////////////////
  std::vector<ui8> with_dfs(const mem_outfile& encoded,
                            const std::vector<ui8>& dwt_types)
  {
    const ui8* p = encoded.get_data();
    std::vector<ui8> data(p, p + encoded.get_used_size());

    size_t cod = data.size(), sot = data.size();
    for (size_t i = 0; i + 1 < data.size(); ++i)
    {
      if (cod == data.size() &&
          data[i] == COD_MARKER_HIGH && data[i + 1] == COD_MARKER_LOW)
        cod = i;
      if (data[i] == SOT_MARKER_HIGH && data[i + 1] == SOT_MARKER_LOW)
      {
        sot = i;
        break;
      }
    }
    EXPECT_LT(cod, data.size()) << "the encoder wrote no COD marker segment";
    EXPECT_LT(sot, data.size()) << "the encoder wrote no SOT marker segment";

    std::vector<ui8> m = dfs_marker(0, dwt_types);
    for (ui8 c = 0; c < (ui8)test_num_comps; ++c)
    {
      const std::vector<ui8> coc = coc_marker(&data[cod], c, 0);
      m.insert(m.end(), coc.begin(), coc.end());
    }
    data.insert(data.begin() + (long)sot, m.begin(), m.end());
    return data;
  }

  ///////////////////////////////////////////////////////////////////////////
  // Keeps the messages of a resilient decode out of the test output.
  ///////////////////////////////////////////////////////////////////////////
  struct quiet_messages
  {
    quiet_messages() { set_info_stream(NULL); set_warning_stream(NULL); }
    ~quiet_messages() { set_info_stream(stdout); set_warning_stream(stdout); }
  };

}

///////////////////////////////////////////////////////////////////////////////
// Every decomposition level of the DFS segment is untransformed, so dropping
// all five resolutions leaves the components at their full size rather than
// at a 32nd of it.  The decoder has to reserve its line buffers for that
// size; reserving them for the size that five dyadic resolutions would give
// writes past the end of its allocation while the lines are pulled.
TEST(DfsTest, NoDwtLevelsKeepTheReconstructionSize) {
  mem_outfile out;
  encode(out);

  const std::vector<ui8> no_dwt(test_num_decomps, 0);
  std::vector<ui8> data = with_dfs(out, no_dwt);

  quiet_messages quiet;
  mem_infile in;
  in.open(&data[0], data.size());
  codestream cs;
  cs.enable_resilience();
  ASSERT_NO_THROW(cs.read_headers(&in));
  cs.restrict_input_resolution(test_num_decomps, test_num_decomps);
  cs.set_planar(true);
  ASSERT_NO_THROW(cs.create());

  param_siz siz = cs.access_siz();
  for (ui32 c = 0; c < test_num_comps; ++c)
  {
    EXPECT_EQ(siz.get_recon_width(c), test_width) << "component " << c;
    EXPECT_EQ(siz.get_recon_height(c), test_height) << "component " << c;
  }

  for (ui32 c = 0; c < test_num_comps; ++c)
    for (ui32 y = siz.get_recon_height(c); y > 0; --y)
    {
      ui32 comp_num;
      ASSERT_NO_THROW(cs.pull(comp_num));
    }
  cs.close();
}

///////////////////////////////////////////////////////////////////////////////
// A DFS segment whose levels are transformed along one axis only halves the
// width but not the height of the dropped resolutions
TEST(DfsTest, HorzDwtLevelsKeepTheReconstructionHeight) {
  mem_outfile out;
  encode(out);

  const std::vector<ui8> horz_dwt(test_num_decomps, 2);
  std::vector<ui8> data = with_dfs(out, horz_dwt);

  quiet_messages quiet;
  mem_infile in;
  in.open(&data[0], data.size());
  codestream cs;
  cs.enable_resilience();
  ASSERT_NO_THROW(cs.read_headers(&in));
  cs.restrict_input_resolution(2, 2);
  cs.set_planar(true);
  ASSERT_NO_THROW(cs.create());

  param_siz siz = cs.access_siz();
  for (ui32 c = 0; c < test_num_comps; ++c)
  {
    EXPECT_EQ(siz.get_recon_width(c), test_width / 4) << "component " << c;
    EXPECT_EQ(siz.get_recon_height(c), test_height) << "component " << c;
  }

  for (ui32 c = 0; c < test_num_comps; ++c)
    for (ui32 y = siz.get_recon_height(c); y > 0; --y)
    {
      ui32 comp_num;
      ASSERT_NO_THROW(cs.pull(comp_num));
    }
  cs.close();
}

////////////////////////////////////////////////////////////////////////////////
int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
