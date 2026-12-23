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
// File: test_encoder_params.cpp
//***************************************************************************/
// Tests that encoder parameters outside the range the codestream can
// represent are rejected, instead of wrapping in the narrow marker fields
// (Csiz is 16 bits, SSiz/XRsiz/YRsiz are 8 bits) and corrupting memory or
// crashing later in the encoder.
//***************************************************************************/

#include <cmath>
#include <limits>

#include "ojph_codestream.h"
#include "ojph_params.h"
#include "gtest/gtest.h"

using namespace ojph;

namespace {

  codestream* make_codestream()
  {
    codestream* cs = new codestream();
    param_siz siz = cs->access_siz();
    siz.set_image_extent(point(64, 64));
    siz.set_tile_size(size(64, 64));
    siz.set_num_components(1);
    siz.set_component(0, point(1, 1), 8, false);
    return cs;
  }

} // namespace

TEST(EncoderParams, NumComponentsRange)
{
  codestream* cs = make_codestream();
  // Csiz is a 16-bit field; 65540 used to wrap to 4 while the component
  // array was cleared for the unwrapped count, overflowing the heap.
  EXPECT_ANY_THROW(cs->access_siz().set_num_components(65540));
  EXPECT_ANY_THROW(cs->access_siz().set_num_components(65536));
  EXPECT_ANY_THROW(cs->access_siz().set_num_components(0));
  delete cs;
}

TEST(EncoderParams, ComponentInfoRange)
{
  codestream* cs = make_codestream();
  param_siz siz = cs->access_siz();
  // XRsiz/YRsiz are 8-bit fields; 256 used to wrap to 0 and divide by zero
  // in tile::pre_alloc.
  EXPECT_ANY_THROW(siz.set_component(0, point(256, 1), 8, false));
  EXPECT_ANY_THROW(siz.set_component(0, point(1, 512), 8, false));
  EXPECT_ANY_THROW(siz.set_component(0, point(0, 1), 8, false));
  // SSiz carries bit depth minus one in 7 bits; 129 used to wrap to 1.
  EXPECT_ANY_THROW(siz.set_component(0, point(1, 1), 129, false));
  EXPECT_ANY_THROW(siz.set_component(0, point(1, 1), 0, false));
  EXPECT_NO_THROW(siz.set_component(0, point(255, 255), 38, true));
  delete cs;
}

TEST(EncoderParams, BlockAndPrecinctZero)
{
  codestream* cs = make_codestream();
  param_cod cod = cs->access_cod();
  EXPECT_ANY_THROW(cod.set_block_dims(0, 64));
  EXPECT_ANY_THROW(cod.set_block_dims(64, 0));
  size precinct[1] = { size(0, 16) };
  EXPECT_ANY_THROW(cod.set_precinct_size(1, precinct));
  delete cs;
}

TEST(EncoderParams, QuantizationRange)
{
  codestream* cs = make_codestream();
  param_qcd qcd = cs->access_qcd();
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  EXPECT_ANY_THROW(qcd.set_irrev_quant(0.0f));
  EXPECT_ANY_THROW(qcd.set_irrev_quant(-1.0f));
  EXPECT_ANY_THROW(qcd.set_irrev_quant(nan));
  EXPECT_ANY_THROW(qcd.set_irrev_quant(inf));
  EXPECT_ANY_THROW(qcd.set_qfactor(nan));
  EXPECT_NO_THROW(qcd.set_irrev_quant(0.05f));
  delete cs;
}
