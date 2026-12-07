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
#include "astra/rmw_cyclonedds/detail/typed_codec.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include <dds/cdr/dds_cdrstream.h>
#include <dds/dds.h>
#include <dds/ddsc/dds_public_alloc.h>

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {
            namespace
            {

                /// Plain CDR, encoding version 1. Both directions use it: it is the version
                /// astra::typesupport::TypeSupport<T> produces and accepts, and the version
                /// astra_typesupport's differential test compares against Cyclone's encoder
                /// (docs/design/astra_typesupport.md §9.4). The wire representation Cyclone
                /// negotiates for the topic is a separate decision it takes itself.
                constexpr std::uint32_t kXcdr1 = 1;

                /// Zero bytes kept past a validated sample while it is read: slop for a reader
                /// that disagrees with the cdr ops of its own type, so that even then it reads
                /// memory this codec owns (docs/design/astra_rmw_cyclonedds_cpp.md 3.7).
                constexpr std::size_t kReadPadding = 64;

                const struct dds_cdrstream_allocator& Allocator()
                {
                    return dds_cdrstream_default_allocator;
                }

            } // namespace

            struct TypedCodec::Bridge
            {
                /// The marshalling description of the type, derived from the idlc descriptor
                /// once per codec (it copies and preprocesses the ops, so it is not rebuilt
                /// per sample).
                struct dds_cdrstream_desc descriptor;

                Bridge() { std::memset(&descriptor, 0, sizeof(descriptor)); }

                Bridge(const Bridge&) = delete;
                Bridge& operator=(const Bridge&) = delete;

                ~Bridge() { dds_cdrstream_desc_fini(&descriptor, &Allocator()); }
            };

            TypedCodec::TypedCodec(const dds_topic_descriptor_t* descriptor, PayloadValidator validate,
                                   std::unique_ptr<Bridge> bridge) :
                descriptor_(descriptor), validate_(std::move(validate)), bridge_(std::move(bridge))
            {
            }

            TypedCodec::~TypedCodec() = default;

            std::unique_ptr<TypedCodec> TypedCodec::Create(const dds_topic_descriptor_t* descriptor,
                                                          PayloadValidator validate, std::string* detail)
            {
                if (descriptor == nullptr)
                {
                    *detail = "the type has no DDS descriptor";
                    return nullptr;
                }
                if (descriptor->m_size == 0 || descriptor->m_ops == nullptr || descriptor->m_nops == 0)
                {
                    *detail = std::string("the DDS descriptor of '") +
                        (descriptor->m_typename != nullptr ? descriptor->m_typename : "?") +
                        "' carries no sample layout or no marshalling ops";
                    return nullptr;
                }

                std::unique_ptr<Bridge> bridge(new (std::nothrow) Bridge());
                if (bridge == nullptr)
                {
                    *detail = "allocating the CDR stream description failed";
                    return nullptr;
                }
                dds_cdrstream_desc_from_topic_desc(&bridge->descriptor, descriptor);
                return std::unique_ptr<TypedCodec>(
                    new TypedCodec(descriptor, std::move(validate), std::move(bridge)));
            }

            void* TypedCodec::AllocateSample() const
            {
                void* sample = dds_alloc(descriptor_->m_size);
                if (sample != nullptr)
                {
                    // A sample that is only partially filled by the reader must not carry
                    // garbage into the marshalling ops: dds_take() and dds_stream_read_sample()
                    // both treat zero as "absent".
                    std::memset(sample, 0, descriptor_->m_size);
                }
                return sample;
            }

            bool TypedCodec::ReadSample(const std::vector<std::uint8_t>& bytes, void* sample, std::string* detail) const
            {
                if (sample == nullptr)
                {
                    *detail = "the sample buffer is null";
                    return false;
                }
                if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()))
                {
                    *detail = "the payload is longer than a CDR stream can be";
                    return false;
                }

                // The payload is caller supplied and therefore untrusted, while
                // dds_stream_read_sample() trusts the stream it is given: it reads a string or
                // sequence length out of the bytes and then takes exactly that many of them.
                // dds_stream_normalize() is the bounded validator the receive path runs on
                // bytes off the wire (dds_serdata_default.c:396): it walks the cdr ops of the
                // type and refuses any member whose declared length or element count does not
                // fit the remaining bytes, so a forged length never reaches the reader
                // (docs/design/astra_rmw_cyclonedds_cpp.md 3.7).
                //
                // The bounded decoder of the type is therefore the gate, and it comes from the
                // type support: it walks the schema table in astra_typesupport and refuses any
                // declared length or element count that does not fit the payload. A codec with
                // no decoder is never built (see Create()'s caller).
                //
                // dds_stream_normalize() is *not* usable here even though the receive path runs
                // it on wire bytes (dds_serdata_default.c:396): Cyclone 11.0.1 writes no list-end
                // terminator for an XCDR1 parameter list, so normalize rejects its own writer's
                // output for any type with an @optional member -- measured, see
                // docs/design/astra_rmw_cyclonedds_cpp.md 3.7.
                if (!validate_ || !validate_(bytes.data(), bytes.size()))
                {
                    *detail = "the payload is not a bounded XCDR1 encoding of the type (a declared length or "
                              "element count runs past its end)";
                    return false;
                }

                // It works in place, hence the private copy; everything past the sample it
                // accepts is zeroed, so the read below cannot pick up the caller's trailing
                // bytes (docs/02-wire-protocol.md 8) as members. The padding also keeps a reader
                // that disagrees with the cdr ops of its own type inside memory this codec owns.
                std::vector<std::uint8_t> staged(bytes.size() + kReadPadding + descriptor_->m_size, 0U);
                std::copy(bytes.begin(), bytes.end(), staged.begin());

                // The zeroes past the sample are also what keeps a reader that disagrees with
                // the cdr ops of its own type (docs/design/astra_rmw_cyclonedds_cpp.md 3.6,
                // 限制) inside memory this codec owns.
                dds_istream_t input;
                dds_istream_init(&input, static_cast<std::uint32_t>(staged.size()), staged.data(), kXcdr1);
                dds_stream_read_sample(&input, sample, &Allocator(), &bridge_->descriptor);
                dds_istream_fini(&input);

                // The sample is judged by the invariant astra_typesupport's differential test
                // pins byte for byte (docs/design/astra_typesupport.md §9.4): serializing what
                // was just read reproduces the payload. A payload that does not is not an
                // encoding of this type, and writing it would put bytes on the wire that no
                // receiver can decode. Trailing bytes after a complete sample are accepted
                // (docs/02-wire-protocol.md §8), hence the prefix comparison.
                std::vector<std::uint8_t> rewritten;
                std::string write_detail;
                if (!WriteSample(sample, &rewritten, &write_detail) || rewritten.size() > bytes.size() ||
                    !std::equal(rewritten.begin(), rewritten.end(), bytes.begin()))
                {
                    *detail = "the payload is not a valid XCDR1 encoding of the type";
                    return false;
                }
                return true;
            }

            bool TypedCodec::WriteSample(const void* sample, std::vector<std::uint8_t>* bytes, std::string* detail) const
            {
                if (sample == nullptr || bytes == nullptr)
                {
                    *detail = "the sample or the output buffer is null";
                    return false;
                }
                bytes->clear();
                dds_ostream_t output;
                dds_ostream_init(&output, &Allocator(), 0, kXcdr1);
                const bool written = dds_stream_write_sample(&output, &Allocator(), sample, &bridge_->descriptor);
                if (written && output.m_index != 0)
                {
                    bytes->assign(output.m_buffer, output.m_buffer + output.m_index);
                }
                dds_ostream_fini(&output, &Allocator());
                if (!written)
                {
                    *detail = "Cyclone's CDR stream writer rejected the sample";
                    bytes->clear();
                    return false;
                }
                return true;
            }

            void TypedCodec::FreeSample(void* sample) const
            {
                // The contents belong to the marshalling ops (strings, sequence buffers), the
                // buffer itself to AllocateSample(); DDS_FREE_ALL covers both in one call.
                dds_sample_free(sample, descriptor_, DDS_FREE_ALL);
            }

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra