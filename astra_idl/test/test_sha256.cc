/******************************************************************************
 * Copyright 2026 The Waytous Authors. All Rights Reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * @author  xudaojin
 * @email   xudaojin@waytous.com
 * @date    2026-11-05
 *****************************************************************************/
#include "astra/idl/detail/sha256.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

namespace
{

    std::string to_hex(const std::array<std::uint8_t, astra::idl::Sha256::kDigestSize>& digest)
    {
        return astra::idl::to_hex_lower(digest.data(), digest.size());
    }

} // namespace

TEST(Sha256, EmptyString)
{
    EXPECT_EQ(astra::idl::sha256_hex(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

TEST(Sha256, Abc)
{
    EXPECT_EQ(astra::idl::sha256_hex("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST(Sha256, OneMillionA)
{
    const std::string input(1000000, 'a');
    EXPECT_EQ(astra::idl::sha256_hex(input), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST(Sha256, TwoBlockMessage)
{
    // 56 bytes: the length field needs a second block.
    EXPECT_EQ(astra::idl::sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

TEST(Sha256, StreamingMatchesOneShot)
{
    const std::string input = "The quick brown fox jumps over the lazy dog, repeatedly, to cross several blocks.";
    const std::array<std::uint8_t, astra::idl::Sha256::kDigestSize> expected = astra::idl::sha256(input);

    astra::idl::Sha256 byte_by_byte;
    for (const char character : input)
    {
        byte_by_byte.update(&character, 1);
    }
    EXPECT_EQ(to_hex(byte_by_byte.digest()), to_hex(expected));

    astra::idl::Sha256 odd_chunks;
    for (std::size_t offset = 0; offset < input.size(); offset += 7)
    {
        const std::size_t size = std::min<std::size_t>(7, input.size() - offset);
        odd_chunks.update(input.data() + offset, size);
    }
    EXPECT_EQ(to_hex(odd_chunks.digest()), to_hex(expected));
}

TEST(Sha256, ResetRestartsTheStream)
{
    astra::idl::Sha256 hasher;
    hasher.update("garbage that must be forgotten");
    hasher.reset();
    hasher.update("abc");
    EXPECT_EQ(to_hex(hasher.digest()), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST(Sha256, HexEncodingIsLowercaseAndFixedWidth)
{
    const std::uint8_t bytes[] = {0x00U, 0x0fU, 0xa0U, 0xffU};
    EXPECT_EQ(astra::idl::to_hex_lower(bytes, sizeof(bytes)), "000fa0ff");
    EXPECT_EQ(astra::idl::to_hex_lower(nullptr, 0), "");
    EXPECT_EQ(astra::idl::to_hex_lower(bytes, 0), "");
}
