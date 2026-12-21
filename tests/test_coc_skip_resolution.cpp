//***************************************************************************/
// This software is released under the 2-Clause BSD license, included
// below.
//
// Copyright (c) 2026, The OpenJPH contributors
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
// File: test_coc_skip_resolution.cpp
//***************************************************************************/
// The main COD gives one decomposition, but the COC marker segment of the
// only component overrides it to zero.  Decoding with one fine resolution
// skipped is accepted because the main COD has one decomposition; the tile
// packet parser must clamp the loop bound to the single remaining
// resolution instead of underflowing it and spinning forever.
//***************************************************************************/

#include <cstddef>

#include "ojph_mem.h"
#include "ojph_file.h"
#include "ojph_codestream.h"
#include "ojph_params.h"
#include "ojph_message.h"
#include "gtest/gtest.h"

namespace {

  const ojph::ui8 codestream_data[] = {
    0xFF, 0x4F, 0xFF, 0x51, 0x00, 0x29, 0x40, 0x00, 0x00, 0x00, 0x00, 0x10,
    0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x07, 0x01, 0x01, 0xFF, 0x52, 0x00,
    0x0E, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x04, 0x04, 0x40, 0x01, 0x88,
    0x88, 0xFF, 0x5C, 0x00, 0x07, 0x20, 0x10, 0x10, 0x10, 0x10, 0xFF, 0x53,
    0x00, 0x0A, 0x00, 0x01, 0x00, 0x04, 0x04, 0x40, 0x01, 0x88, 0xFF, 0x90,
    0x00, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1E, 0x00, 0x01, 0xFF, 0x93,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xFF, 0xD9
  };

  class coc_skip_resolution : public ::testing::Test
  {
  protected:
    void SetUp() override
    {
      ojph::set_message_level(ojph::OJPH_MSG_NO_MSG);
    }

    void TearDown() override
    {
      ojph::set_message_level(ojph::OJPH_MSG_ALL_MSG);
    }
  };

  TEST_F(coc_skip_resolution, skip_exceeds_coc_decompositions)
  {
    ojph::mem_infile in;
    in.open(codestream_data, sizeof(codestream_data));

    ojph::codestream cs;
    cs.enable_resilience();
    ASSERT_NO_THROW(cs.read_headers(&in));

    ojph::param_cod cod = cs.access_cod();
    ASSERT_EQ(cod.get_num_decompositions(), 1u);

    ASSERT_NO_THROW(cs.restrict_input_resolution(1, 1));
    ASSERT_NO_THROW(cs.create());

    ojph::param_siz siz = cs.access_siz();
    ASSERT_EQ(siz.get_num_components(), 1u);
    EXPECT_EQ(siz.get_recon_width(0), 8u);
    EXPECT_EQ(siz.get_recon_height(0), 8u);

    for (ojph::ui32 y = 0; y < siz.get_recon_height(0); ++y)
    {
      ojph::ui32 comp_num = 1;
      ojph::line_buf* line = cs.pull(comp_num);
      EXPECT_NE(line, nullptr);
      EXPECT_EQ(comp_num, 0u);
    }

    ASSERT_NO_THROW(cs.close());
  }

} // anonymous namespace
