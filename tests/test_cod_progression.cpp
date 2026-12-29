//***************************************************************************/
// This software is released under the 2-Clause BSD license, included
// below.
//
// Copyright (c) 2019, Aous Naman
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
// File: test_cod_progression.cpp
//***************************************************************************/
//
// The progression order byte in the COD segment (SGcod) only defines the
// values 0..4 (LRCP, RLCP, RPCL, PCRL, CPRL).  A codestream carrying any
// other value must be rejected while its headers are read.  Before this
// was checked, such a codestream reached tile parsing, where a debug
// build aborted on assert(0) in tile::parse_tile_header and a release
// build silently skipped every packet and returned a blank image with
// no error at all.

#include <cstddef>
#include <vector>

#include "ojph_arch.h"
#include "ojph_codestream.h"
#include "ojph_file.h"
#include "ojph_mem.h"
#include "ojph_message.h"
#include "ojph_params.h"
#include "gtest/gtest.h"

namespace {

// Encodes a small single component reversible image to memory.
std::vector<ojph::ui8> encode_test_codestream()
{
  ojph::codestream cs;

  ojph::param_siz siz = cs.access_siz();
  siz.set_image_extent(ojph::point(64, 64));
  siz.set_num_components(1);
  siz.set_component(0, ojph::point(1, 1), 8, false);

  ojph::param_cod cod = cs.access_cod();
  cod.set_num_decomposition(5);
  cod.set_block_dims(64, 64);
  cod.set_reversible(true);

  ojph::mem_outfile out;
  out.open();
  cs.write_headers(&out);

  ojph::ui32 next_comp = 0;
  ojph::line_buf* line = cs.exchange(NULL, next_comp);
  for (ojph::ui32 y = 0; y < 64; ++y)
  {
    ojph::si32* dp = line->i32;
    for (ojph::ui32 x = 0; x < 64; ++x)
      dp[x] = (ojph::si32)((x * 7 + y * 13) & 0xFF);
    line = cs.exchange(line, next_comp);
  }
  cs.flush();

  std::vector<ojph::ui8> buf(out.get_data(),
                             out.get_data() + (size_t)out.tell());
  cs.close();
  return buf;
}

// Returns the offset of the progression order byte inside the COD
// segment: marker (2 bytes), Lcod (2 bytes), Scod (1 byte), then SGcod
// starts with the progression order.
size_t progression_order_offset(const std::vector<ojph::ui8>& buf)
{
  for (size_t i = 0; i + 6 < buf.size(); ++i)
    if (buf[i] == 0xFF && buf[i + 1] == 0x52) // COD marker
      return i + 5;
  return buf.size();
}

void read_headers(const std::vector<ojph::ui8>& buf)
{
  ojph::mem_infile in;
  in.open(buf.data(), buf.size());
  ojph::codestream cs;
  cs.read_headers(&in);
  cs.close();
}

class cod_progression : public ::testing::Test
{
protected:
  void SetUp() override
  {
    ojph::set_message_level(ojph::OJPH_MSG_NO_MSG);
    full = encode_test_codestream();
    offset = progression_order_offset(full);
    ASSERT_LT(offset, full.size()) << "no COD segment in test codestream";
    ASSERT_LE(full[offset], 4) << "encoder wrote an invalid order";
  }

  void TearDown() override
  {
    ojph::set_message_level(ojph::OJPH_MSG_ALL_MSG);
  }

  std::vector<ojph::ui8> full;
  size_t offset = 0;
};

TEST_F(cod_progression, valid_progression_orders_are_accepted)
{
  for (ojph::ui8 order = 0; order <= 4; ++order)
  {
    std::vector<ojph::ui8> buf = full;
    buf[offset] = order;
    EXPECT_NO_THROW(read_headers(buf)) << "order " << (int)order;
  }
}

TEST_F(cod_progression, invalid_progression_orders_are_rejected)
{
  for (ojph::ui8 order : {ojph::ui8(5), ojph::ui8(6), ojph::ui8(255)})
  {
    std::vector<ojph::ui8> buf = full;
    buf[offset] = order;
    EXPECT_ANY_THROW(read_headers(buf)) << "order " << (int)order;
  }
}

} // namespace
