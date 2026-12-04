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

#include <algorithm>
#include <cstring>

namespace astra
{
    namespace idl
    {
        namespace
        {

            constexpr std::uint32_t kRoundConstants[64] = {
                0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
                0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
                0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
                0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
                0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
                0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
                0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
                0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U};

            inline std::uint32_t rotate_right(std::uint32_t value, unsigned bits)
            {
                return (value >> bits) | (value << (32U - bits));
            }

        } // namespace

        Sha256::Sha256() { reset(); }

        void Sha256::reset()
        {
            state_ = {0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
                      0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U};
            buffered_ = 0;
            total_ = 0;
        }

        void Sha256::update(const void* data, std::size_t size)
        {
            const auto* bytes = static_cast<const std::uint8_t*>(data);
            total_ += size;
            while (size != 0)
            {
                const std::size_t room = kBlockSize - buffered_;
                const std::size_t take = size < room ? size : room;
                std::memcpy(buffer_.data() + buffered_, bytes, take);
                buffered_ += take;
                bytes += take;
                size -= take;
                if (buffered_ == kBlockSize)
                {
                    transform(buffer_.data());
                    buffered_ = 0;
                }
            }
        }

        void Sha256::update(std::string_view data) { update(data.data(), data.size()); }

        std::array<std::uint8_t, Sha256::kDigestSize> Sha256::digest()
        {
            const std::uint64_t bit_count = total_ * 8U;
            buffer_[buffered_++] = 0x80U;
            if (buffered_ > 56U)
            {
                std::fill(buffer_.begin() + static_cast<std::ptrdiff_t>(buffered_), buffer_.end(), 0U);
                transform(buffer_.data());
                buffered_ = 0;
            }
            std::fill(buffer_.begin() + static_cast<std::ptrdiff_t>(buffered_), buffer_.begin() + 56, 0U);
            for (std::size_t i = 0; i < 8; ++i)
            {
                buffer_[63U - i] = static_cast<std::uint8_t>(bit_count >> (8U * i));
            }
            transform(buffer_.data());

            std::array<std::uint8_t, kDigestSize> out{};
            for (std::size_t i = 0; i < state_.size(); ++i)
            {
                out[4U * i] = static_cast<std::uint8_t>(state_[i] >> 24U);
                out[4U * i + 1] = static_cast<std::uint8_t>(state_[i] >> 16U);
                out[4U * i + 2] = static_cast<std::uint8_t>(state_[i] >> 8U);
                out[4U * i + 3] = static_cast<std::uint8_t>(state_[i]);
            }
            buffered_ = 0;
            return out;
        }

        void Sha256::transform(const std::uint8_t* block)
        {
            std::uint32_t words[64];
            for (std::size_t i = 0; i < 16; ++i)
            {
                words[i] = (static_cast<std::uint32_t>(block[4U * i]) << 24U) |
                    (static_cast<std::uint32_t>(block[4U * i + 1]) << 16U) |
                    (static_cast<std::uint32_t>(block[4U * i + 2]) << 8U) |
                    static_cast<std::uint32_t>(block[4U * i + 3]);
            }
            for (std::size_t i = 16; i < 64; ++i)
            {
                const std::uint32_t s0 =
                    rotate_right(words[i - 15], 7) ^ rotate_right(words[i - 15], 18) ^ (words[i - 15] >> 3U);
                const std::uint32_t s1 =
                    rotate_right(words[i - 2], 17) ^ rotate_right(words[i - 2], 19) ^ (words[i - 2] >> 10U);
                words[i] = words[i - 16] + s0 + words[i - 7] + s1;
            }

            std::uint32_t a = state_[0];
            std::uint32_t b = state_[1];
            std::uint32_t c = state_[2];
            std::uint32_t d = state_[3];
            std::uint32_t e = state_[4];
            std::uint32_t f = state_[5];
            std::uint32_t g = state_[6];
            std::uint32_t h = state_[7];

            for (std::size_t i = 0; i < 64; ++i)
            {
                const std::uint32_t s1 = rotate_right(e, 6) ^ rotate_right(e, 11) ^ rotate_right(e, 25);
                const std::uint32_t ch = (e & f) ^ (~e & g);
                const std::uint32_t temp1 = h + s1 + ch + kRoundConstants[i] + words[i];
                const std::uint32_t s0 = rotate_right(a, 2) ^ rotate_right(a, 13) ^ rotate_right(a, 22);
                const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
                const std::uint32_t temp2 = s0 + maj;

                h = g;
                g = f;
                f = e;
                e = d + temp1;
                d = c;
                c = b;
                b = a;
                a = temp1 + temp2;
            }

            state_[0] += a;
            state_[1] += b;
            state_[2] += c;
            state_[3] += d;
            state_[4] += e;
            state_[5] += f;
            state_[6] += g;
            state_[7] += h;
        }

        std::array<std::uint8_t, Sha256::kDigestSize> sha256(std::string_view data)
        {
            Sha256 hasher;
            hasher.update(data);
            return hasher.digest();
        }

        std::string to_hex_lower(const void* data, std::size_t size)
        {
            static constexpr char kDigits[] = "0123456789abcdef";
            const auto* bytes = static_cast<const std::uint8_t*>(data);
            std::string hex(2U * size, '\0');
            for (std::size_t i = 0; i < size; ++i)
            {
                hex[2U * i] = kDigits[bytes[i] >> 4U];
                hex[2U * i + 1] = kDigits[bytes[i] & 0x0fU];
            }
            return hex;
        }

        std::string sha256_hex(std::string_view data)
        {
            const auto digest = sha256(data);
            return to_hex_lower(digest.data(), digest.size());
        }

    } // namespace idl
} // namespace astra
