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
 * @date    2026-12-05
 *****************************************************************************/
#ifndef ASTRA_RMW_CYCLONEDDS_SRC_TYPED_CODEC_HPP_
#define ASTRA_RMW_CYCLONEDDS_SRC_TYPED_CODEC_HPP_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <dds/dds.h>

#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/typed_topic.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            /// The bridge between the XCDR1 bytes of one typed topic and the C sample
            /// Cyclone DDS writes and takes (docs/design/astra_rmw_cyclonedds_cpp.md
            /// "typed topic").
            ///
            /// Why a bridge: dds_write() and dds_take() work on the C struct idlc generated
            /// for the type (descriptor->m_size bytes whose strings and sequences the
            /// marshalling ops own), while the rmw layer carries the XCDR1 bytes
            /// astra::typesupport::TypeSupport<T> produced. Both sides describe the same
            /// type, so the conversion runs through Cyclone's own CDR stream codec at
            /// encoding version 1 -- the very bytes the astra_typesupport differential test
            /// pins byte for byte (docs/design/astra_typesupport.md §9.4). No member is
            /// touched by name anywhere: this codec has no per type generated glue and
            /// knows nothing about the shape of the type it carries.
            ///
            /// Threading: not thread safe; a publisher and a subscription each own one.
            class TypedCodec
            {
            public:
                /// Binds the bridge to @p descriptor, which must outlive this object
                /// (descriptors are static data of the generated code).
                ///
                /// @p validate is the bounded decoder of the type (§3.7): ReadSample() refuses
                /// to decode a payload without it. It may be empty -- a subscription never
                /// decodes caller supplied bytes -- and it must outlive this object.
                ///
                /// Fails when @p descriptor is null, describes a type of size 0 or carries no
                /// marshalling ops; @p detail then says which.
                static std::unique_ptr<TypedCodec> Create(const dds_topic_descriptor_t* descriptor,
                                                          PayloadValidator validate, std::string* detail);

                ~TypedCodec();

                TypedCodec(const TypedCodec&) = delete;
                TypedCodec& operator=(const TypedCodec&) = delete;

                /// The descriptor this codec was built from; never null.
                const dds_topic_descriptor_t* descriptor() const noexcept { return descriptor_; }

                /// One zeroed C sample of the DDS type, owned by the caller and released with
                /// FreeSample(); nullptr when the allocation failed.
                void* AllocateSample() const;

                /// Fill @p sample -- one buffer from AllocateSample() -- from the XCDR1
                /// @p bytes.
                ///
                /// The bytes are untrusted: a caller may hand Publish() anything at all, so
                /// they pass the bounded decoder of the type before Cyclone's CDR reader sees
                /// them, and a payload it refuses is never decoded (§3.7). On failure
                /// @p detail names what is wrong and @p sample must be discarded, not
                /// delivered.
                bool ReadSample(const std::vector<std::uint8_t>& bytes, void* sample, std::string* detail) const;

                /// Serialize @p sample into XCDR1 @p bytes. On failure @p bytes is empty and
                /// @p detail names what is wrong.
                bool WriteSample(const void* sample, std::vector<std::uint8_t>* bytes, std::string* detail) const;

                /// Release @p sample, including everything it owns. Safe on nullptr.
                void FreeSample(void* sample) const;

            private:
                struct Bridge;

                TypedCodec(const dds_topic_descriptor_t* descriptor, PayloadValidator validate,
                           std::unique_ptr<Bridge> bridge);

                const dds_topic_descriptor_t* descriptor_{nullptr};
                PayloadValidator validate_;
                std::unique_ptr<Bridge> bridge_;
            };

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_CYCLONEDDS_SRC_TYPED_CODEC_HPP_
