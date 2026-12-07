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
#ifndef ASTRA_TYPESUPPORT_IDL_TYPE_SUPPORT_HPP_
#define ASTRA_TYPESUPPORT_IDL_TYPE_SUPPORT_HPP_

// This header and astra/typesupport/type_support.hpp may share a translation unit: the
// codec class template below is astra::typesupport::TypeSupport<T> and the type erased
// runtime interface of that header is astra::typesupport::TypeSupportHandle, so no name
// is claimed by both (docs/03-decisions.md D23, docs/design/astra_typesupport.md §9.1).
// The generated code still keeps them apart on purpose -- <stem>_type_support.cc is the
// one translation unit that instantiates the codec, so the runtime never has to include
// it -- but that is layering, not a name conflict.

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "astra/idl/idl_type_descriptor.hpp"
#include "astra/rcutils/error_handling.hpp"
#include "astra/typesupport/detail/aggregate_members.hpp"

/// The DDS topic descriptor idlc generates for one IDL type
/// (dds/ddsc/dds_public_impl.h).
///
/// Forward declared on purpose: this header is included by code that only serializes,
/// which must not be forced to carry the Cyclone DDS headers. The generated header of a
/// type names the same tag in the extern "C" declaration of its descriptor, so the two
/// stay one type.
struct dds_topic_descriptor;

namespace astra
{
    namespace typesupport
    {
        namespace detail
        {
            /// The 4 byte parameter header Cyclone DDS writes for an @optional member.
            ///
            /// XCDR1 (PLAIN_CDR, encoding version 1) encodes an @optional member as a
            /// parameter list entry: a 4 byte short header carrying
            /// DDS_XCDR1_PL_SHORT_PID_EXTENDED (0x3f01, "the real header follows") with the
            /// must-understand flag (0x4000) and the fixed 8 byte payload of the extended
            /// header itself, followed by the 8 byte extended header (member id, byte
            /// length) and -- when the member is present -- the member's payload, zero
            /// padded to a 4 byte boundary by the next write.
            ///
            /// Cyclone always uses the extended form (it fits any member id and any payload
            /// length) and the short 4 byte form is not produced anywhere in the vendored
            /// stack, so this codec neither writes nor accepts it.
            constexpr std::uint32_t kOptionalParameterHeader = 0x00087f01U;

            /// Size of one optional member header pair (short header + extended header).
            constexpr std::size_t kOptionalHeaderSize = 12;

            /// Members a sequence of zero sized elements may declare; only reachable with
            /// an empty struct as the element type, and purely an allocation bound.
            constexpr std::uint32_t kMaxZeroSizedElements = 1U << 20U;

            // ---------------------------------------------------------------- traits

            template <typename T>
            struct IsOptional : std::false_type
            {
            };

            template <typename T>
            struct IsOptional<std::optional<T>> : std::true_type
            {
            };

            template <typename T>
            struct IsSequence : std::false_type
            {
            };

            template <typename T, typename Allocator>
            struct IsSequence<std::vector<T, Allocator>> : std::true_type
            {
            };

            template <typename T>
            struct IsFixedArray : std::false_type
            {
            };

            template <typename T, std::size_t Size>
            struct IsFixedArray<std::array<T, Size>> : std::true_type
            {
            };

            /// True when T has a generated astra_idl_dds_descriptor(const T*) hook, i.e. when
            /// idlc produced a dds_topic_descriptor_t for it from the same .idl.
            ///
            /// This is how "the type is the switch" is spelled on the C++ side
            /// (docs/03-decisions.md D21): a type with a descriptor is a real DDS type, every
            /// other type only exists on the envelope wire protocol. The probe is an
            /// unqualified call with a dependent argument, so it resolves the hook the way
            /// TypeSupport<T> itself does: through the namespace of T.
            template <typename T, typename = void>
            struct HasDdsDescriptor : std::false_type
            {
            };

            template <typename T>
            struct HasDdsDescriptor<T, std::void_t<decltype(astra_idl_dds_descriptor(static_cast<const T*>(nullptr)))>>
                : std::true_type
            {
            };

            /// FieldKind of the C++ type the IDL generator maps to T (docs/08-type-model.md §3).
            ///
            /// The schema table is authoritative for the wire layout -- including
            /// FieldDescriptor::element_kind (docs/08-type-model.md §7.1), which the encoder
            /// and the decoder read instead of deriving it here. This mapping is only what
            /// they cross check the table against, so a drifted or hand written table is
            /// refused instead of writing bytes of the wrong width.
            template <typename T>
            constexpr FieldKind kind_of()
            {
                using D = std::remove_cv_t<std::remove_reference_t<T>>;
                if constexpr (std::is_same<D, bool>::value)
                {
                    return FieldKind::kBool;
                }
                else if constexpr (std::is_same<D, char>::value)
                {
                    return FieldKind::kChar8;
                }
                else if constexpr (std::is_same<D, std::int8_t>::value)
                {
                    return FieldKind::kInt8;
                }
                else if constexpr (std::is_same<D, std::uint8_t>::value)
                {
                    return FieldKind::kUInt8;
                }
                else if constexpr (std::is_same<D, std::int16_t>::value)
                {
                    return FieldKind::kInt16;
                }
                else if constexpr (std::is_same<D, std::uint16_t>::value)
                {
                    return FieldKind::kUInt16;
                }
                else if constexpr (std::is_same<D, std::int32_t>::value)
                {
                    return FieldKind::kInt32;
                }
                else if constexpr (std::is_same<D, std::uint32_t>::value)
                {
                    return FieldKind::kUInt32;
                }
                else if constexpr (std::is_same<D, std::int64_t>::value)
                {
                    return FieldKind::kInt64;
                }
                else if constexpr (std::is_same<D, std::uint64_t>::value)
                {
                    return FieldKind::kUInt64;
                }
                else if constexpr (std::is_same<D, float>::value)
                {
                    return FieldKind::kFloat32;
                }
                else if constexpr (std::is_same<D, double>::value)
                {
                    return FieldKind::kFloat64;
                }
                else if constexpr (std::is_same<D, std::string>::value)
                {
                    return FieldKind::kString8;
                }
                else if constexpr (std::is_enum<D>::value)
                {
                    return FieldKind::kEnum;
                }
                else if constexpr (IsSequence<D>::value)
                {
                    return FieldKind::kSequence;
                }
                else if constexpr (IsFixedArray<D>::value)
                {
                    return FieldKind::kArray;
                }
                else if constexpr (std::is_aggregate<D>::value)
                {
                    return FieldKind::kStruct;
                }
                else
                {
                    // std::map / unions / pointers: the generator rejects them, so this is
                    // only reachable through a hand written table (S3 dual backend work).
                    return FieldKind::kBool;
                }
            }

            /// Spelling of @p kind for diagnostics; the FieldKind tokens of the schema ABI.
            inline const char* field_kind_name(FieldKind kind)
            {
                switch (kind)
                {
                case FieldKind::kBool:
                    return "kBool";
                case FieldKind::kInt8:
                    return "kInt8";
                case FieldKind::kUInt8:
                    return "kUInt8";
                case FieldKind::kInt16:
                    return "kInt16";
                case FieldKind::kUInt16:
                    return "kUInt16";
                case FieldKind::kInt32:
                    return "kInt32";
                case FieldKind::kUInt32:
                    return "kUInt32";
                case FieldKind::kInt64:
                    return "kInt64";
                case FieldKind::kUInt64:
                    return "kUInt64";
                case FieldKind::kFloat32:
                    return "kFloat32";
                case FieldKind::kFloat64:
                    return "kFloat64";
                case FieldKind::kChar8:
                    return "kChar8";
                case FieldKind::kString8:
                    return "kString8";
                case FieldKind::kEnum:
                    return "kEnum";
                case FieldKind::kStruct:
                    return "kStruct";
                case FieldKind::kUnion:
                    return "kUnion";
                case FieldKind::kSequence:
                    return "kSequence";
                case FieldKind::kArray:
                    return "kArray";
                case FieldKind::kMap:
                default:
                    return "kMap";
                }
            }

            /// CDR natural alignment of a member of @p kind.
            constexpr std::size_t wire_alignment(FieldKind kind)
            {
                switch (kind)
                {
                case FieldKind::kBool:
                case FieldKind::kInt8:
                case FieldKind::kUInt8:
                case FieldKind::kChar8:
                    return 1;
                case FieldKind::kInt16:
                case FieldKind::kUInt16:
                    return 2;
                case FieldKind::kInt32:
                case FieldKind::kUInt32:
                case FieldKind::kFloat32:
                case FieldKind::kEnum:
                case FieldKind::kString8:
                case FieldKind::kSequence:
                    return 4;
                case FieldKind::kInt64:
                case FieldKind::kUInt64:
                case FieldKind::kFloat64:
                    return 8;
                default:
                    return 1;
                }
            }

            // ----------------------------------------------------------------- errors

            inline bool fail_type(const char* type_name, const char* what)
            {
                ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: %s", type_name, what);
                return false;
            }

            inline bool fail_member(const char* type_name, const FieldDescriptor& field, const char* what)
            {
                ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: member '%s': %s", type_name,
                                        field.name != nullptr ? field.name : "?", what);
                return false;
            }

            /// Rejects the type level constructs this codec deliberately does not cover.
            inline bool check_type(const TypeDescriptor& type)
            {
                if (type.full_name == nullptr)
                {
                    ASTRA_RCUTILS_SET_ERROR("astra_typesupport: schema table without a full_name");
                    return false;
                }
                if (type.is_enum)
                {
                    return fail_type(type.full_name, "an enumeration has no members to serialize on its own");
                }
                if (type.extensibility == Extensibility::kMutable)
                {
                    return fail_type(type.full_name,
                                     "@mutable needs the EMHEADER and length prefix encoding of "
                                     "docs/08-type-model.md section 5, which is not implemented (S2 "
                                     "covers @final and @appendable, which share one XCDR1 layout)");
                }
                if (type.field_count != 0 && type.fields == nullptr)
                {
                    return fail_type(type.full_name,
                                     "the schema table declares members but carries no field table");
                }
                return true;
            }

            // ------------------------------------------------------------------ sizes

            inline std::size_t min_serialized_size(const TypeDescriptor& type);

            /// Lower bound of the bytes one element of a sequence/array occupies.
            ///
            /// Only used to reject a corrupted element count before allocating: a
            /// conservative bound is enough, and 0 means an element may serialize to
            /// nothing (an empty struct), which the caller handles separately.
            inline std::size_t min_element_size(const FieldDescriptor& field)
            {
                if (field.element == nullptr)
                {
                    // Scalar element: 1 byte is the weakest bound that is always true. The
                    // exact kind of the element is FieldDescriptor::element_kind, which only
                    // the codec itself needs.
                    return 1;
                }
                if (field.element->is_enum)
                {
                    return 4;
                }
                return min_serialized_size(*field.element);
            }

            inline std::size_t min_member_size(const FieldDescriptor& field)
            {
                if (field.is_optional)
                {
                    return kOptionalHeaderSize;
                }
                switch (field.kind)
                {
                case FieldKind::kString8:
                    return 5; // the 4 byte length prefix and at least the terminating NUL
                case FieldKind::kSequence:
                    return 4; // element count only
                case FieldKind::kArray:
                    return field.bound > 0
                               ? static_cast<std::size_t>(field.bound) * min_element_size(field)
                               : 0;
                case FieldKind::kStruct:
                    return field.element != nullptr ? min_serialized_size(*field.element) : 0;
                default:
                    return wire_alignment(field.kind);
                }
            }

            inline std::size_t min_serialized_size(const TypeDescriptor& type)
            {
                std::size_t total = 0;
                for (std::size_t index = 0; index < type.field_count; ++index)
                {
                    total += min_member_size(type.fields[index]);
                }
                return total;
            }

            // ----------------------------------------------------------------- writer

            /// Append only little endian CDR writer.
            ///
            /// Every value is assembled byte by byte, so the codec is independent of the
            /// host byte order and of one machine's alignment rules. Alignment is relative
            /// to the start of this writer's buffer, which is the start of the sample --
            /// except for an @optional member payload, written through a writer of its own
            /// and therefore starting a new origin (verified against Cyclone; see
            /// docs/design/astra_typesupport.md "IDL 类型支持").
            class CdrWriter
            {
            public:
                explicit CdrWriter(std::vector<std::uint8_t>* buffer) noexcept : buffer_(buffer) {}

                std::size_t size() const noexcept { return buffer_->size(); }

                /// Pads with zero bytes up to the next multiple of @p alignment.
                void align(std::size_t alignment)
                {
                    const std::size_t remainder = buffer_->size() % alignment;
                    if (remainder != 0)
                    {
                        buffer_->insert(buffer_->end(), alignment - remainder, 0);
                    }
                }

                void put_u8(std::uint8_t value) { buffer_->push_back(value); }

                /// Writes an integer of any width, little endian, at its own alignment.
                template <typename T>
                void put_integer(T value)
                {
                    static_assert(std::is_integral<T>::value && sizeof(T) <= 8,
                                  "CDR only carries 8, 16, 32 and 64 bit integers");
                    align(sizeof(T));
                    using Unsigned = std::make_unsigned_t<T>;
                    const Unsigned bits = static_cast<Unsigned>(value);
                    for (std::size_t index = 0; index < sizeof(T); ++index)
                    {
                        put_u8(static_cast<std::uint8_t>((bits >> (8 * index)) &
                                                         static_cast<Unsigned>(0xffU)));
                    }
                }

                void put_u32(std::uint32_t value) { put_integer(value); }

                void put_bytes(const void* data, std::size_t size)
                {
                    const auto* bytes = static_cast<const std::uint8_t*>(data);
                    buffer_->insert(buffer_->end(), bytes, bytes + size);
                }

                void put_buffer(const std::vector<std::uint8_t>& payload)
                {
                    buffer_->insert(buffer_->end(), payload.begin(), payload.end());
                }

            private:
                std::vector<std::uint8_t>* buffer_;
            };

            // ----------------------------------------------------------------- reader

            /// Bounds checked little endian CDR reader.
            ///
            /// Once a read runs past the end of the sample the reader stays "not ok", and
            /// every later read fails without touching memory.
            class CdrReader
            {
            public:
                CdrReader(const std::uint8_t* data, std::size_t size) noexcept
                    : data_(data), size_(size), index_(0), ok_(data != nullptr || size == 0)
                {
                }

                bool ok() const noexcept { return ok_; }

                std::size_t index() const noexcept { return index_; }

                std::size_t remaining() const noexcept { return size_ - index_; }

                bool align(std::size_t alignment)
                {
                    if (!ok_)
                    {
                        return false;
                    }
                    const std::size_t remainder = index_ % alignment;
                    if (remainder != 0)
                    {
                        const std::size_t padding = alignment - remainder;
                        if (padding > remaining())
                        {
                            ok_ = false;
                            return false;
                        }
                        index_ += padding;
                    }
                    return true;
                }

                std::uint8_t get_u8()
                {
                    if (!ok_ || remaining() < 1)
                    {
                        ok_ = false;
                        return 0;
                    }
                    return data_[index_++];
                }

                bool get_bytes(void* destination, std::size_t size)
                {
                    if (!ok_ || remaining() < size)
                    {
                        ok_ = false;
                        return false;
                    }
                    if (size != 0)
                    {
                        std::memcpy(destination, data_ + index_, size);
                    }
                    index_ += size;
                    return true;
                }

                template <typename T>
                bool get_integer(T& value)
                {
                    static_assert(std::is_integral<T>::value && sizeof(T) <= 8,
                                  "CDR only carries 8, 16, 32 and 64 bit integers");
                    // The bounds check has to happen before the alignment: align() only
                    // guarantees the padding fits, not the value that follows it.
                    if (!ok_ || remaining() < sizeof(T))
                    {
                        ok_ = false;
                        return false;
                    }
                    if (!align(sizeof(T)))
                    {
                        return false;
                    }
                    using Unsigned = std::make_unsigned_t<T>;
                    Unsigned bits = 0;
                    for (std::size_t byte = 0; byte < sizeof(T); ++byte)
                    {
                        bits |= static_cast<Unsigned>(data_[index_ + byte]) << (8 * byte);
                    }
                    index_ += sizeof(T);
                    value = static_cast<T>(bits);
                    return true;
                }

                /// A reader over the next @p size bytes; the caller owns the advance.
                CdrReader window(std::size_t size) const
                {
                    if (!ok_ || size > remaining())
                    {
                        return CdrReader();
                    }
                    return CdrReader(data_ + index_, size);
                }

                void skip(std::size_t size)
                {
                    if (!ok_ || remaining() < size)
                    {
                        ok_ = false;
                        return;
                    }
                    index_ += size;
                }

            private:
                CdrReader() noexcept : data_(nullptr), size_(0), index_(0), ok_(false) {}

                const std::uint8_t* data_;
                std::size_t size_;
                std::size_t index_;
                bool ok_;
            };


            // ----------------------------------------------------------------- scalars

            template <typename T>
            void put_scalar(const T& value, CdrWriter& writer)
            {
                using D = std::remove_cv_t<T>;
                if constexpr (std::is_same<D, bool>::value)
                {
                    writer.put_u8(value ? 1U : 0U);
                }
                else if constexpr (std::is_same<D, float>::value)
                {
                    std::uint32_t bits = 0;
                    std::memcpy(&bits, &value, sizeof(bits));
                    writer.put_integer(bits);
                }
                else if constexpr (std::is_same<D, double>::value)
                {
                    std::uint64_t bits = 0;
                    std::memcpy(&bits, &value, sizeof(bits));
                    writer.put_integer(bits);
                }
                else
                {
                    writer.put_integer(value);
                }
            }

            template <typename T>
            bool get_scalar(CdrReader& reader, T& value)
            {
                using D = std::remove_cv_t<T>;
                if constexpr (std::is_same<D, bool>::value)
                {
                    const std::uint8_t raw = reader.get_u8();
                    if (!reader.ok())
                    {
                        return false;
                    }
                    value = raw != 0; // a CDR boolean is one byte; any non zero value is true
                    return true;
                }
                else if constexpr (std::is_same<D, float>::value)
                {
                    std::uint32_t bits = 0;
                    if (!reader.get_integer(bits))
                    {
                        return false;
                    }
                    std::memcpy(&value, &bits, sizeof(bits));
                    return true;
                }
                else if constexpr (std::is_same<D, double>::value)
                {
                    std::uint64_t bits = 0;
                    if (!reader.get_integer(bits))
                    {
                        return false;
                    }
                    std::memcpy(&value, &bits, sizeof(bits));
                    return true;
                }
                else
                {
                    return reader.get_integer(value);
                }
            }

            // ----------------------------------------------------------------- strings

            inline bool put_string(const std::string& value, CdrWriter& writer)
            {
                if (value.size() >= 0xffffffffU)
                {
                    ASTRA_RCUTILS_SET_ERROR(
                        "astra_typesupport: a %zu byte string cannot be encoded, the CDR length "
                        "prefix is 32 bit",
                        value.size());
                    return false;
                }
                writer.align(4);
                writer.put_u32(static_cast<std::uint32_t>(value.size() + 1));
                writer.put_bytes(value.data(), value.size());
                writer.put_u8(0);
                return true;
            }

            inline bool get_string(CdrReader& reader, std::string& value)
            {
                std::uint32_t length = 0;
                if (!reader.get_integer(length))
                {
                    return false;
                }
                if (length == 0)
                {
                    ASTRA_RCUTILS_SET_ERROR(
                        "astra_typesupport: string length 0; the CDR length prefix counts the "
                        "terminating NUL");
                    return false;
                }
                if (static_cast<std::size_t>(length) > reader.remaining())
                {
                    ASTRA_RCUTILS_SET_ERROR(
                        "astra_typesupport: string of %u bytes runs past the end of the sample "
                        "(%zu bytes left)",
                        length, reader.remaining());
                    return false;
                }
                value.assign(static_cast<std::size_t>(length) - 1, '\0');
                if (!reader.get_bytes(value.empty() ? nullptr : &value[0], value.size()))
                {
                    return false;
                }
                const std::uint8_t terminator = reader.get_u8();
                if (!reader.ok())
                {
                    return false;
                }
                if (terminator != 0)
                {
                    ASTRA_RCUTILS_SET_ERROR(
                        "astra_typesupport: string is not NUL terminated (found 0x%02x)",
                        static_cast<unsigned>(terminator));
                    return false;
                }
                return true;
            }

            // ------------------------------------------------------------------- codec

            // The struct codec, the member codec and the container codec are mutually
            // recursive (a struct holds members, a member may be a struct or a sequence
            // of structs), so every entry point is declared before the definitions.
            template <typename T>
            bool encode_struct(const TypeDescriptor& type, const T& value, CdrWriter& writer);

            template <typename T>
            bool decode_struct(const TypeDescriptor& type, T& value, CdrReader& reader);

            template <typename T>
            bool encode_member(const char* type_name, const FieldDescriptor& field, const T& value,
                               CdrWriter& writer);

            template <typename T>
            bool decode_member(const char* type_name, const FieldDescriptor& field, T& value,
                               CdrReader& reader);

            template <typename T>
            bool encode_member_payload(const char* type_name, const FieldDescriptor& field,
                                       const T& value, CdrWriter& writer);

            template <typename T>
            bool decode_member_payload(const char* type_name, const FieldDescriptor& field, T& value,
                                       CdrReader& reader);

            inline bool kind_mismatch(const char* type_name, const FieldDescriptor& field, const char* what)
            {
                ASTRA_RCUTILS_SET_ERROR(
                    "astra_typesupport: %s: member '%s': the schema table does not describe %s",
                    type_name, field.name != nullptr ? field.name : "?", what);
                return false;
            }

            template <typename T>
            bool encode_struct(const TypeDescriptor& type, const T& value, CdrWriter& writer)
            {
                if (!check_type(type))
                {
                    return false;
                }
                constexpr std::size_t member_count = aggregate_member_count<std::remove_cv_t<T>>();
                if (member_count != type.field_count)
                {
                    ASTRA_RCUTILS_SET_ERROR(
                        "astra_typesupport: %s: the schema table declares %zu members, the generated "
                        "C++ struct has %zu",
                        type.full_name, type.field_count, member_count);
                    return false;
                }
                return visit_aggregate_members(
                    value, [&type, &writer](const auto& member, std::size_t index) {
                        return encode_member(type.full_name, type.fields[index], member, writer);
                    });
            }

            template <typename T>
            bool decode_struct(const TypeDescriptor& type, T& value, CdrReader& reader)
            {
                if (!check_type(type))
                {
                    return false;
                }
                constexpr std::size_t member_count = aggregate_member_count<std::remove_cv_t<T>>();
                if (member_count != type.field_count)
                {
                    ASTRA_RCUTILS_SET_ERROR(
                        "astra_typesupport: %s: the schema table declares %zu members, the generated "
                        "C++ struct has %zu",
                        type.full_name, type.field_count, member_count);
                    return false;
                }
                return visit_aggregate_members(
                    value, [&type, &reader](auto& member, std::size_t index) {
                        return decode_member(type.full_name, type.fields[index], member, reader);
                    });
            }


            /// Encodes one member: the @optional header handling plus the payload.
            template <typename T>
            bool encode_member(const char* type_name, const FieldDescriptor& field, const T& value,
                               CdrWriter& writer)
            {
                using D = std::remove_cv_t<T>;
                if constexpr (IsOptional<D>::value)
                {
                    if (!field.is_optional)
                    {
                        return fail_member(type_name, field,
                                           "the C++ member is std::optional but the schema table does "
                                           "not mark it @optional");
                    }
                    return encode_optional_member(type_name, field, value, writer);
                }
                else
                {
                    if (field.is_optional)
                    {
                        return fail_member(type_name, field,
                                           "the schema table marks the member @optional but the C++ "
                                           "struct stores a plain value");
                    }
                    return encode_member_payload(type_name, field, value, writer);
                }
            }

            template <typename T>
            bool decode_member(const char* type_name, const FieldDescriptor& field, T& value,
                               CdrReader& reader)
            {
                using D = std::remove_cv_t<T>;
                if constexpr (IsOptional<D>::value)
                {
                    if (!field.is_optional)
                    {
                        return fail_member(type_name, field,
                                           "the C++ member is std::optional but the schema table does "
                                           "not mark it @optional");
                    }
                    return decode_optional_member(type_name, field, value, reader);
                }
                else
                {
                    if (field.is_optional)
                    {
                        return fail_member(type_name, field,
                                           "the schema table marks the member @optional but the C++ "
                                           "struct stores a plain value");
                    }
                    return decode_member_payload(type_name, field, value, reader);
                }
            }

            /// Encodes a std::optional member as one parameter list entry.
            ///
            /// Present: short header, extended header (member id, byte length), payload.
            /// The payload is written through a writer of its own, so its internal
            /// alignment starts at the payload, exactly as Cyclone encodes it. Absent: the
            /// same header pair with length 0 and no payload. Trailing padding after the
            /// payload belongs to the next member's alignment, never to this one.
            template <typename T>
            bool encode_optional_member(const char* type_name, const FieldDescriptor& field,
                                        const std::optional<T>& value, CdrWriter& writer)
            {
                std::vector<std::uint8_t> payload;
                const bool present = value.has_value();
                if (present)
                {
                    CdrWriter payload_writer(&payload);
                    if (!encode_member_payload(type_name, field, *value, payload_writer))
                    {
                        return false;
                    }
                    if (payload.size() > 0xffffffffU)
                    {
                        return fail_member(type_name, field,
                                           "an optional member payload cannot exceed 4 GiB");
                    }
                }
                writer.align(4);
                writer.put_u32(kOptionalParameterHeader);
                writer.put_u32(field.id);
                writer.put_u32(present ? static_cast<std::uint32_t>(payload.size()) : 0U);
                if (present)
                {
                    writer.put_buffer(payload);
                }
                return true;
            }

            template <typename T>
            bool decode_optional_member(const char* type_name, const FieldDescriptor& field,
                                        std::optional<T>& value, CdrReader& reader)
            {
                std::uint32_t header = 0;
                std::uint32_t member_id = 0;
                std::uint32_t length = 0;
                if (!reader.get_integer(header))
                {
                    return fail_member(type_name, field, "truncated optional member header");
                }
                if (header != kOptionalParameterHeader)
                {
                    return fail_member(type_name, field,
                                       "unsupported parameter header: only the extended PL header "
                                       "Cyclone DDS writes (0x00087f01) is understood");
                }
                if (!reader.get_integer(member_id) || !reader.get_integer(length))
                {
                    return fail_member(type_name, field, "truncated optional member header");
                }
                if (member_id != field.id)
                {
                    ASTRA_RCUTILS_SET_ERROR(
                        "astra_typesupport: %s: member '%s': the sample carries member id %u where the "
                        "schema says %u",
                        type_name, field.name != nullptr ? field.name : "?", member_id, field.id);
                    return false;
                }
                value.reset();
                if (length == 0)
                {
                    return true; // absent, encoded as a zero length parameter
                }
                CdrReader payload = reader.window(length);
                if (!payload.ok())
                {
                    return fail_member(type_name, field,
                                       "the optional member payload runs past the end of the sample");
                }
                T decoded{};
                if (!decode_member_payload(type_name, field, decoded, payload))
                {
                    return false;
                }
                if (!payload.ok())
                {
                    return fail_member(type_name, field, "the optional member payload is truncated");
                }
                reader.skip(length);
                value = std::move(decoded);
                return true;
            }

            /// Encodes a member in the shape @p field declares, without @optional handling.
            template <typename T>
            bool encode_member_payload(const char* type_name, const FieldDescriptor& field,
                                       const T& value, CdrWriter& writer)
            {
                using D = std::remove_cv_t<T>;
                if (field.kind == FieldKind::kMap)
                {
                    return fail_member(type_name, field,
                                       "map members are not supported (docs/08-type-model.md "
                                       "section 5)");
                }
                if (field.kind == FieldKind::kUnion)
                {
                    return fail_member(type_name, field,
                                       "union members are not supported (S1 does not generate unions)");
                }
                constexpr FieldKind kind = kind_of<D>();
                if constexpr (kind == FieldKind::kString8)
                {
                    if (field.kind != FieldKind::kString8)
                    {
                        return kind_mismatch(type_name, field, "a string member");
                    }
                    return put_string(value, writer);
                }
                else if constexpr (kind == FieldKind::kSequence)
                {
                    if (field.kind != FieldKind::kSequence)
                    {
                        return kind_mismatch(type_name, field, "a sequence member");
                    }
                    return encode_sequence(type_name, field, value, writer);
                }
                else if constexpr (kind == FieldKind::kArray)
                {
                    if (field.kind != FieldKind::kArray)
                    {
                        return kind_mismatch(type_name, field, "a fixed size array member");
                    }
                    return encode_array(type_name, field, value, writer);
                }
                else if constexpr (kind == FieldKind::kStruct)
                {
                    if (field.kind != FieldKind::kStruct)
                    {
                        return kind_mismatch(type_name, field, "a nested struct member");
                    }
                    if (field.element == nullptr)
                    {
                        return fail_member(type_name, field,
                                           "the schema table has no descriptor for the nested struct");
                    }
                    return encode_struct(*field.element, value, writer);
                }
                else if constexpr (kind == FieldKind::kEnum)
                {
                    if (field.kind != FieldKind::kEnum)
                    {
                        return kind_mismatch(type_name, field, "an enumeration member");
                    }
                    if (field.element != nullptr && !field.element->is_enum)
                    {
                        return fail_member(type_name, field,
                                           "the element descriptor of an enumeration is not an enum");
                    }
                    writer.put_integer(static_cast<std::int32_t>(
                        static_cast<std::underlying_type_t<D>>(value)));
                    return true;
                }
                else
                {
                    if (field.kind != kind)
                    {
                        return kind_mismatch(type_name, field, "a scalar member of another kind");
                    }
                    put_scalar(value, writer);
                    return true;
                }
            }

            template <typename T>
            bool decode_member_payload(const char* type_name, const FieldDescriptor& field, T& value,
                                       CdrReader& reader)
            {
                using D = std::remove_cv_t<T>;
                if (field.kind == FieldKind::kMap)
                {
                    return fail_member(type_name, field,
                                       "map members are not supported (docs/08-type-model.md "
                                       "section 5)");
                }
                if (field.kind == FieldKind::kUnion)
                {
                    return fail_member(type_name, field,
                                       "union members are not supported (S1 does not generate unions)");
                }
                constexpr FieldKind kind = kind_of<D>();
                if constexpr (kind == FieldKind::kString8)
                {
                    if (field.kind != FieldKind::kString8)
                    {
                        return kind_mismatch(type_name, field, "a string member");
                    }
                    return get_string(reader, value);
                }
                else if constexpr (kind == FieldKind::kSequence)
                {
                    if (field.kind != FieldKind::kSequence)
                    {
                        return kind_mismatch(type_name, field, "a sequence member");
                    }
                    return decode_sequence(type_name, field, value, reader);
                }
                else if constexpr (kind == FieldKind::kArray)
                {
                    if (field.kind != FieldKind::kArray)
                    {
                        return kind_mismatch(type_name, field, "a fixed size array member");
                    }
                    return decode_array(type_name, field, value, reader);
                }
                else if constexpr (kind == FieldKind::kStruct)
                {
                    if (field.kind != FieldKind::kStruct)
                    {
                        return kind_mismatch(type_name, field, "a nested struct member");
                    }
                    if (field.element == nullptr)
                    {
                        return fail_member(type_name, field,
                                           "the schema table has no descriptor for the nested struct");
                    }
                    return decode_struct(*field.element, value, reader);
                }
                else if constexpr (kind == FieldKind::kEnum)
                {
                    if (field.kind != FieldKind::kEnum)
                    {
                        return kind_mismatch(type_name, field, "an enumeration member");
                    }
                    std::int32_t raw = 0;
                    if (!reader.get_integer(raw))
                    {
                        return false;
                    }
                    value = static_cast<D>(raw);
                    return true;
                }
                else
                {
                    if (field.kind != kind)
                    {
                        return kind_mismatch(type_name, field, "a scalar member of another kind");
                    }
                    return get_scalar(reader, value);
                }
            }


            /// Rejects a table/struct disagreement about the element of a container.
            ///
            /// docs/08-type-model.md §7.1 makes FieldDescriptor::element_kind the single
            /// source for "what is one element": encode_element() and decode_element() read
            /// it and never derive it from the C++ type. This check is the other half of
            /// that contract -- the generated C++ element type must agree with the table
            /// exactly, so a drifted or hand written table is refused instead of writing
            /// bytes of the wrong width.
            template <typename Element>
            bool check_element(const char* type_name, const FieldDescriptor& field)
            {
                using D = std::remove_cv_t<Element>;
                constexpr FieldKind cpp_kind = kind_of<D>();
                if (field.element_kind != cpp_kind)
                {
                    ASTRA_RCUTILS_SET_ERROR(
                        "astra_typesupport: %s: member '%s': the schema table says the elements are "
                        "%s, the generated C++ element type is %s",
                        type_name, field.name != nullptr ? field.name : "?",
                        field_kind_name(field.element_kind), field_kind_name(cpp_kind));
                    return false;
                }
                if constexpr (cpp_kind == FieldKind::kStruct || cpp_kind == FieldKind::kEnum)
                {
                    if (field.element == nullptr)
                    {
                        return fail_member(type_name, field,
                                           "the schema table has no descriptor for a composite element "
                                           "type");
                    }
                    if (field.element->is_enum != (cpp_kind == FieldKind::kEnum))
                    {
                        return fail_member(type_name, field,
                                           "the element descriptor does not match the C++ element type");
                    }
                }
                else if (field.element != nullptr)
                {
                    return fail_member(type_name, field,
                                       "the schema table names a composite element type for a "
                                       "scalar element");
                }
                return true;
            }

            /// Writes one element of the kind the schema table declares (docs/08 §7.1).
            ///
            /// put_scalar()/put_string() encode a value of one concrete C++ type, so the
            /// branches that cannot represent @p Element are kept well formed by if
            /// constexpr. They are no second source of truth for the layout: the branch is
            /// selected by field.element_kind, and check_element() has already refused a
            /// table whose element_kind disagrees with the generated element type, so their
            /// kind_mismatch() is unreachable.
            template <typename Element>
            bool put_element(const char* type_name, const FieldDescriptor& field, const Element& value,
                             CdrWriter& writer)
            {
                using D = std::remove_cv_t<Element>;
                switch (field.element_kind)
                {
                case FieldKind::kEnum:
                    if constexpr (std::is_enum<D>::value)
                    {
                        writer.put_integer(static_cast<std::int32_t>(
                            static_cast<std::underlying_type_t<D>>(value)));
                        return true;
                    }
                    return kind_mismatch(type_name, field, "an enumeration element");
                case FieldKind::kString8:
                    if constexpr (std::is_same<D, std::string>::value)
                    {
                        return put_string(value, writer);
                    }
                    return kind_mismatch(type_name, field, "a string element");
                default:
                    if constexpr (std::is_arithmetic<D>::value)
                    {
                        put_scalar(value, writer);
                        return true;
                    }
                    return kind_mismatch(type_name, field, "a scalar element");
                }
            }

            template <typename Element>
            bool get_element(const char* type_name, const FieldDescriptor& field, CdrReader& reader,
                             Element& value)
            {
                using D = std::remove_cv_t<Element>;
                switch (field.element_kind)
                {
                case FieldKind::kEnum:
                    if constexpr (std::is_enum<D>::value)
                    {
                        std::int32_t raw = 0;
                        if (!reader.get_integer(raw))
                        {
                            return false;
                        }
                        value = static_cast<D>(raw);
                        return true;
                    }
                    return kind_mismatch(type_name, field, "an enumeration element");
                case FieldKind::kString8:
                    if constexpr (std::is_same<D, std::string>::value)
                    {
                        return get_string(reader, value);
                    }
                    return kind_mismatch(type_name, field, "a string element");
                default:
                    if constexpr (std::is_arithmetic<D>::value)
                    {
                        return get_scalar(reader, value);
                    }
                    return kind_mismatch(type_name, field, "a scalar element");
                }
            }

            /// Encodes one sequence/array element: the element kind comes from the schema
            /// table (docs/08 §7.1) and a struct element recurses into its own codec.
            template <typename Element>
            bool encode_element(const char* type_name, const FieldDescriptor& field,
                                const Element& value, CdrWriter& writer)
            {
                using D = std::remove_cv_t<Element>;
                if (field.element_kind == FieldKind::kStruct)
                {
                    if constexpr (std::is_aggregate<D>::value)
                    {
                        return encode_struct(*field.element, value, writer);
                    }
                    return fail_member(type_name, field,
                                       "the schema table says the elements are structs, the generated "
                                       "C++ element type is not");
                }
                if (field.element_kind == FieldKind::kUnion)
                {
                    return fail_member(type_name, field,
                                       "union elements are not supported (S1 does not generate unions)");
                }
                return put_element(type_name, field, value, writer);
            }

            template <typename Element>
            bool decode_element(const char* type_name, const FieldDescriptor& field, Element& value,
                                CdrReader& reader)
            {
                using D = std::remove_cv_t<Element>;
                if (field.element_kind == FieldKind::kStruct)
                {
                    if constexpr (std::is_aggregate<D>::value)
                    {
                        return decode_struct(*field.element, value, reader);
                    }
                    return fail_member(type_name, field,
                                       "the schema table says the elements are structs, the generated "
                                       "C++ element type is not");
                }
                if (field.element_kind == FieldKind::kUnion)
                {
                    return fail_member(type_name, field,
                                       "union elements are not supported (S1 does not generate unions)");
                }
                return get_element(type_name, field, reader, value);
            }

            template <typename Sequence>
            bool encode_sequence(const char* type_name, const FieldDescriptor& field,
                                 const Sequence& value, CdrWriter& writer)
            {
                using Element = typename Sequence::value_type;
                if (!check_element<Element>(type_name, field))
                {
                    return false;
                }
                if (value.size() > 0xffffffffU)
                {
                    return fail_member(type_name, field,
                                       "a sequence of more than 4 GiB elements cannot be encoded, the "
                                       "CDR length prefix is 32 bit");
                }
                if (field.bound >= 0 && value.size() > static_cast<std::size_t>(field.bound))
                {
                    return fail_member(type_name, field,
                                       "the sequence is longer than the bound in the schema table");
                }
                writer.align(4);
                writer.put_u32(static_cast<std::uint32_t>(value.size()));
                // Indexed and not range based: std::vector<bool> is the one sequence whose
                // iterator hands out a proxy, so a reference loop would silently depend on
                // what the standard library does with it.
                for (std::size_t index = 0; index < value.size(); ++index)
                {
                    if (!encode_element(type_name, field, value[index], writer))
                    {
                        return false;
                    }
                }
                return true;
            }

            template <typename Sequence>
            bool decode_sequence(const char* type_name, const FieldDescriptor& field, Sequence& value,
                                 CdrReader& reader)
            {
                using Element = typename Sequence::value_type;
                if (!check_element<Element>(type_name, field))
                {
                    return false;
                }
                std::uint32_t count = 0;
                if (!reader.get_integer(count))
                {
                    return false;
                }
                if (field.bound >= 0 && count > static_cast<std::uint32_t>(field.bound))
                {
                    return fail_member(type_name, field,
                                       "the element count exceeds the bound in the schema table");
                }
                const std::size_t minimum = min_element_size(field);
                if (minimum != 0 ? static_cast<std::size_t>(count) > reader.remaining() / minimum
                                 : count > kMaxZeroSizedElements)
                {
                    return fail_member(type_name, field,
                                       "the element count does not fit the remaining bytes");
                }
                value.resize(count);
                // Indexed and not range based, for the same reason as encode_sequence():
                // std::vector<bool>::reference is a proxy class, so a "bool&" loop does not
                // compile at all (the codec could not decode any sequence<boolean> member).
                // Decoding into a local element and storing it back keeps one code path for
                // every element type.
                for (std::size_t index = 0; index < value.size(); ++index)
                {
                    Element element{};
                    if (!decode_element(type_name, field, element, reader))
                    {
                        return false;
                    }
                    value[index] = std::move(element);
                }
                return true;
            }

            template <typename FixedArray>
            bool encode_array(const char* type_name, const FieldDescriptor& field,
                              const FixedArray& value, CdrWriter& writer)
            {
                using Element = typename FixedArray::value_type;
                constexpr std::size_t size = std::tuple_size<FixedArray>::value;
                if (!check_element<Element>(type_name, field))
                {
                    return false;
                }
                if (field.bound < 0 || static_cast<std::size_t>(field.bound) != size)
                {
                    return fail_member(type_name, field,
                                       "the array bound in the schema table does not match the C++ "
                                       "std::array size");
                }
                for (const Element& element : value)
                {
                    if (!encode_element(type_name, field, element, writer))
                    {
                        return false;
                    }
                }
                return true;
            }

            template <typename FixedArray>
            bool decode_array(const char* type_name, const FieldDescriptor& field, FixedArray& value,
                              CdrReader& reader)
            {
                using Element = typename FixedArray::value_type;
                constexpr std::size_t size = std::tuple_size<FixedArray>::value;
                if (!check_element<Element>(type_name, field))
                {
                    return false;
                }
                if (field.bound < 0 || static_cast<std::size_t>(field.bound) != size)
                {
                    return fail_member(type_name, field,
                                       "the array bound in the schema table does not match the C++ "
                                       "std::array size");
                }
                for (Element& element : value)
                {
                    if (!decode_element(type_name, field, element, reader))
                    {
                        return false;
                    }
                }
                return true;
            }

        } // namespace detail


        /// XCDR1 codec for one IDL generated type (docs/08-type-model.md §5).
        ///
        /// The generated schema table (T_descriptor) is the only input: it decides the
        /// member order, each member's kind, its @optional presence and the bound of
        /// every container, and the codec refuses a table that does not describe the
        /// generated C++ struct. The bytes are plain XCDR1 (PLAIN_CDR, encoding version
        /// 1, little endian) with the layout Cyclone DDS produces, verified byte for
        /// byte by a differential test against idlc generated C code
        /// (docs/design/astra_typesupport.md "IDL 类型支持").
        ///
        /// Supported: every scalar of the docs/08 §5 set, string, sequence of scalars or
        /// composites, fixed size arrays, enumerations, nested structs and @optional
        /// members. Rejected with an error: @mutable types, map members, union members
        /// and members whose C++ type disagrees with the schema table.
        ///
        /// The schema table is reached through the ADL hook every generated header declares
        /// (astra_idl_type_descriptor(const T*)), so the ordinary shape is a default
        /// constructed TypeSupport. The constructor that takes a TypeDescriptor stays for a
        /// caller that holds a table of its own -- the rejection tests of this module feed
        /// the codec deliberately broken tables -- and the wire format is identical either
        /// way.
        template <typename T>
        class TypeSupport
        {
        public:
            using message_type = T;

            /// Binds the codec to the generated schema table of T, which is found through
            /// argument dependent lookup on a null T pointer (the hook only returns its
            /// address, so the argument is never dereferenced).
            TypeSupport() noexcept : descriptor_(*astra_idl_type_descriptor(static_cast<const T*>(nullptr)))
            {
            }

            /// Binds the codec to the schema of @p descriptor, which must outlive it.
            explicit constexpr TypeSupport(const TypeDescriptor& descriptor) noexcept
                : descriptor_(descriptor)
            {
            }

            /// The schema table this object serializes with.
            const TypeDescriptor& Descriptor() const noexcept { return descriptor_; }

            /// The real DDS type of T, or nullptr when T has none.
            ///
            /// Reached through the same argument dependent lookup as the schema table: every
            /// generated header declares astra_idl_dds_descriptor(const T*), returning the
            /// dds_topic_descriptor_t idlc generated from the very same .idl. A type without
            /// that hook -- a hand written struct with a table of its own -- has no real DDS
            /// type, and this accessor answers nullptr instead of failing to compile, because
            /// the presence of a descriptor is exactly the switch the rmw backend reads to
            /// choose between a typed topic and the envelope (docs/design/astra_idl.md "IDL
            /// 生成路径", docs/design/astra_rmw_cyclonedds_cpp.md "typed topic").
            const struct dds_topic_descriptor* DdsDescriptor() const noexcept
            {
                if constexpr (detail::HasDdsDescriptor<T>::value)
                {
                    return astra_idl_dds_descriptor(static_cast<const T*>(nullptr));
                }
                else
                {
                    return nullptr;
                }
            }

            /// The DDS type name of T (docs/08-type-model.md §4).
            const char* TypeName() const noexcept { return descriptor_.full_name; }

            /// Serializes @p message into @p buffer.
            ///
            /// On success @p buffer holds exactly the XCDR1 bytes of the sample (no
            /// encapsulation header: adding it is the backend's job, docs/02-wire-protocol.md
            /// §4) and true is returned. On failure false is returned, @p buffer is left
            /// empty and the calling thread's rcutils error state is set.
            bool Serialize(const T& message, std::vector<std::uint8_t>* buffer) const
            {
                if (buffer == nullptr)
                {
                    ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: serialize: buffer is null",
                                            type_name_or_placeholder());
                    return false;
                }
                buffer->clear();
                if (!detail::check_type(descriptor_))
                {
                    return false;
                }
                detail::CdrWriter writer(buffer);
                if (!detail::encode_struct(descriptor_, message, writer))
                {
                    buffer->clear();
                    return false;
                }
                return true;
            }

            /// Deserializes @p size XCDR1 bytes at @p data into @p message.
            ///
            /// On success true is returned. On failure false is returned, @p message is left
            /// default constructed and the calling thread's rcutils error state is set.
            /// Bytes after the last member are ignored, which is what
            /// docs/02-wire-protocol.md §8 asks for.
            bool Deserialize(const std::uint8_t* data, std::size_t size, T* message) const
            {
                if (message == nullptr)
                {
                    ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: deserialize: message is null",
                                            type_name_or_placeholder());
                    return false;
                }
                if (data == nullptr && size != 0)
                {
                    ASTRA_RCUTILS_SET_ERROR(
                        "astra_typesupport: %s: deserialize: data is null but the sample claims %zu "
                        "bytes",
                        type_name_or_placeholder(), size);
                    return false;
                }
                if (!detail::check_type(descriptor_))
                {
                    return false;
                }
                *message = T{};
                detail::CdrReader reader(data, size);
                if (!detail::decode_struct(descriptor_, *message, reader))
                {
                    *message = T{};
                    return false;
                }
                return true;
            }

        private:
            const char* type_name_or_placeholder() const noexcept
            {
                return descriptor_.full_name != nullptr ? descriptor_.full_name : "?";
            }

            const TypeDescriptor& descriptor_;
        };

    } // namespace typesupport
} // namespace astra

#endif // ASTRA_TYPESUPPORT_IDL_TYPE_SUPPORT_HPP_

