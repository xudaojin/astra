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
#ifndef ASTRA_IDL_SHA256_HPP_
#define ASTRA_IDL_SHA256_HPP_

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace astra
{
    namespace idl
    {

        /// Streaming SHA-256 (FIPS 180-4).
        ///
        /// Private to astra_idl (not installed): the only consumer is the schema hash
        /// in docs/02-wire-protocol.md §5. One shot use is `sha256()` below; the
        /// streaming interface exists so that a descriptor closure can be hashed
        /// without building one big concatenated buffer.
        class Sha256
        {
        public:
            static constexpr std::size_t kDigestSize = 32;
            static constexpr std::size_t kBlockSize = 64;

            Sha256();

            /// Feed @p size bytes at @p data. @p data may only be null when @p size is 0.
            void update(const void* data, std::size_t size);

            /// Feed one string (its bytes as-is, no terminator).
            void update(std::string_view data);

            /// Finish the computation and return the 32 byte digest.
            ///
            /// Finalizes the object: any further update() would feed data into the
            /// padded block, so callers either construct a new Sha256 or call reset().
            std::array<std::uint8_t, kDigestSize> digest();

            /// Drop the buffered data and return to the initial state.
            void reset();

        private:
            void transform(const std::uint8_t* block);

            std::array<std::uint32_t, 8> state_{};
            std::array<std::uint8_t, kBlockSize> buffer_{};
            std::size_t buffered_ = 0;
            std::uint64_t total_ = 0;
        };

        /// SHA-256 of @p data.
        std::array<std::uint8_t, Sha256::kDigestSize> sha256(std::string_view data);

        /// Lowercase hexadecimal encoding of @p size bytes at @p data ("0f0a", no
        /// prefix, no separators). Null is accepted only together with size 0.
        std::string to_hex_lower(const void* data, std::size_t size);

        /// to_hex_lower(sha256(data)) - the form docs/02-wire-protocol.md §5 uses.
        std::string sha256_hex(std::string_view data);

        /// Characters of hex(SHA-256(...)) kept by the schema hash of
        /// docs/02-wire-protocol.md §5 (S6-2 moved it here from the deleted
        /// protobuf-side detail/schema_hash.hpp: the constant is format independent).
        inline constexpr std::size_t kSchemaHashLength = 32;

    } // namespace idl
} // namespace astra

#endif // ASTRA_IDL_SHA256_HPP_
