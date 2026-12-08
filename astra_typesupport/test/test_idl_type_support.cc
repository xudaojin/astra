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
// Unit tests of the IDL type support that need no DDS peer: round trips, the exact
// XCDR1 layout of an @optional member, and every rejection the codec documents
// (docs/design/astra_typesupport.md "IDL 类型支持"). The byte for byte agreement with
// Cyclone DDS is covered by test_idl_type_support_cyclone.cc.
#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "astra/typesupport/idl_type_support.hpp"

#include "astra/typesupport_test/msg/containers.hpp"
#include "astra/typesupport_test/msg/everything.hpp"
#include "astra/typesupport_test/msg/nested.hpp"
#include "astra/typesupport_test/msg/optionals.hpp"
#include "astra/typesupport_test/msg/primitives.hpp"
#include "astra/typesupport_test/msg/tail_optional.hpp"

namespace
{
    namespace probe = astra::typesupport_test::msg;

    using astra::typesupport::Extensibility;
    using astra::typesupport::FieldDescriptor;
    using astra::typesupport::FieldKind;
    using astra::typesupport::TypeDescriptor;
    using astra::typesupport::TypeSupport;

    const char* error_text()
    {
        const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
        return state != nullptr && state->message != nullptr ? state->message : "";
    }

    std::string hex(const std::vector<std::uint8_t>& bytes)
    {
        std::string printable;
        char one[4] = {'\0', '\0', '\0', '\0'};
        for (std::size_t index = 0; index < bytes.size(); ++index)
        {
            std::snprintf(one, sizeof(one), "%02x", static_cast<unsigned>(bytes[index]));
            if (index != 0)
            {
                printable += ' ';
            }
            printable += one;
        }
        return printable;
    }

    /// A private copy of a generated schema table is the only way to feed the codec a
    /// table the generator would never emit, which is how the rejections are exercised.
    struct SchemaCopy
    {
        explicit SchemaCopy(const TypeDescriptor& source)
            : descriptor(source), fields(source.fields, source.fields + source.field_count)
        {
            descriptor.fields = fields.data();
        }

        FieldDescriptor& field(std::size_t index) { return fields[index]; }

        TypeDescriptor descriptor;
        std::vector<FieldDescriptor> fields;
    };

    TEST(IdlTypeSupport, ExposesTheGeneratedTypeNameAndDescriptor)
    {
        const TypeSupport<probe::Nested> type_support(probe::Nested_descriptor);
        EXPECT_STREQ(type_support.TypeName(), "astra::typesupport_test::msg::Nested");
        EXPECT_EQ(&type_support.Descriptor(), &probe::Nested_descriptor);
    }

    /// The shape the generated headers make possible (docs/design/astra_typesupport.md
    /// §9.1): no constructor argument, the schema table arrives through the ADL hook
    /// astra_idl_type_descriptor(const T*) the generated header declares.
    TEST(IdlTypeSupport, DefaultConstructsFromTheGeneratedDescriptorHook)
    {
        const TypeSupport<probe::Nested> type_support;
        EXPECT_STREQ(type_support.TypeName(), "astra::typesupport_test::msg::Nested");
        EXPECT_EQ(&type_support.Descriptor(), &probe::Nested_descriptor);

        probe::Nested message{};
        message.value = 7;
        message.label = "hook";
        std::vector<std::uint8_t> bytes;
        ASSERT_TRUE(type_support.Serialize(message, &bytes)) << error_text();

        probe::Nested decoded{};
        ASSERT_TRUE(type_support.Deserialize(bytes.data(), bytes.size(), &decoded)) << error_text();
        EXPECT_EQ(decoded.value, 7);
        EXPECT_EQ(decoded.label, "hook");
    }

    /// A fixed size array member is value initialised by the generated "{}", so the
    /// bytes of a default initialised message (T value;) are the all zero sample
    /// (docs/design/astra_typesupport.md §9.9).
    TEST(IdlTypeSupport, DefaultInitialisesFixedSizeArrays)
    {
        probe::Containers message;
        for (const std::int32_t element : message.fixed_i32)
        {
            EXPECT_EQ(element, 0);
        }
        for (const double element : message.fixed_f64)
        {
            EXPECT_EQ(element, 0.0);
        }
        for (const probe::Nested& element : message.fixed_nested)
        {
            EXPECT_EQ(element.value, 0);
            EXPECT_TRUE(element.label.empty());
        }
        for (const std::string& element : message.fixed_strings)
        {
            EXPECT_TRUE(element.empty());
        }

        const TypeSupport<probe::Containers> type_support;
        std::vector<std::uint8_t> default_initialized;
        ASSERT_TRUE(type_support.Serialize(message, &default_initialized)) << error_text();
        std::vector<std::uint8_t> value_initialized;
        ASSERT_TRUE(type_support.Serialize(probe::Containers{}, &value_initialized)) << error_text();
        EXPECT_EQ(default_initialized, value_initialized)
            << "a default initialised message must serialize like a value initialised one: "
            << hex(default_initialized);
    }

    TEST(IdlTypeSupport, RoundTripsEveryScalar)
    {
        probe::Primitives message{};
        message.flag = true;
        message.raw = 0x7fU;
        message.letter = 'A';
        message.i16 = -2;
        message.u16 = 0xfffeU;
        message.i32 = -123456;
        message.u32 = 0xdeadbeefU;
        message.i64 = -1234567890123LL;
        message.u64 = 0x0123456789abcdefULL;
        message.f32 = 1.5F;
        message.f64 = -2.25;
        message.text = "ok-\xe7\x8a\xb6\xe6\x80\x81";

        const TypeSupport<probe::Primitives> type_support(probe::Primitives_descriptor);
        std::vector<std::uint8_t> bytes;
        ASSERT_TRUE(type_support.Serialize(message, &bytes)) << error_text();
        ASSERT_EQ(bytes.size(), 62U) << hex(bytes);

        probe::Primitives decoded{};
        ASSERT_TRUE(type_support.Deserialize(bytes.data(), bytes.size(), &decoded)) << error_text();
        EXPECT_EQ(decoded.flag, message.flag);
        EXPECT_EQ(decoded.raw, message.raw);
        EXPECT_EQ(decoded.letter, message.letter);
        EXPECT_EQ(decoded.i16, message.i16);
        EXPECT_EQ(decoded.u16, message.u16);
        EXPECT_EQ(decoded.i32, message.i32);
        EXPECT_EQ(decoded.u32, message.u32);
        EXPECT_EQ(decoded.i64, message.i64);
        EXPECT_EQ(decoded.u64, message.u64);
        EXPECT_EQ(decoded.f32, message.f32);
        EXPECT_EQ(decoded.f64, message.f64);
        EXPECT_EQ(decoded.text, message.text);
    }

    TEST(IdlTypeSupport, RoundTripsContainersOfScalarsAndStructs)
    {
        probe::Containers message{};
        message.longs = {1, -2, 3};
        message.floats = {0.5F, -1.25F};
        message.doubles = {1.0000000001};
        message.strings = {"a", ""};
        message.colors = {probe::Color::RED, probe::Color::BLUE};
        message.nested = {{1, "x"}, {2, ""}};
        message.fixed_i32 = {7, 8, 9};
        message.fixed_f64 = {0.25, -0.5};
        message.fixed_nested = {{{3, "n3"}, {4, "n4"}}};
        message.fixed_strings = {{"s0", "s1"}};

        const TypeSupport<probe::Containers> type_support(probe::Containers_descriptor);
        std::vector<std::uint8_t> bytes;
        ASSERT_TRUE(type_support.Serialize(message, &bytes)) << error_text();

        probe::Containers decoded{};
        ASSERT_TRUE(type_support.Deserialize(bytes.data(), bytes.size(), &decoded)) << error_text();
        EXPECT_EQ(decoded.longs, message.longs);
        EXPECT_EQ(decoded.floats, message.floats);
        EXPECT_EQ(decoded.doubles, message.doubles);
        EXPECT_EQ(decoded.strings, message.strings);
        EXPECT_EQ(decoded.colors, message.colors);
        ASSERT_EQ(decoded.nested.size(), 2U);
        EXPECT_EQ(decoded.nested[0].value, 1);
        EXPECT_EQ(decoded.nested[0].label, "x");
        EXPECT_EQ(decoded.nested[1].value, 2);
        EXPECT_EQ(decoded.nested[1].label, "");
        EXPECT_EQ(decoded.fixed_i32, message.fixed_i32);
        EXPECT_EQ(decoded.fixed_f64, message.fixed_f64);
        EXPECT_EQ(decoded.fixed_nested[0].label, "n3");
        EXPECT_EQ(decoded.fixed_nested[1].label, "n4");
        EXPECT_EQ(decoded.fixed_strings, message.fixed_strings);
    }

    /// Regression of the S6-2 codec defect: std::vector<bool> is the one sequence type
    /// whose element access is a proxy class, so the old range based decoder
    /// (`for (Element& element : value)`) could not even compile for a sequence<boolean>
    /// member -- every user of such a field hit it, not only the parameter events. Empty,
    /// single element and multi element are three round trips because std::vector<bool>
    /// stores its elements as bits and not as objects.
    TEST(IdlTypeSupport, RoundTripsSequenceOfBoolean)
    {
        const TypeSupport<probe::Containers> type_support(probe::Containers_descriptor);
        const std::vector<std::vector<bool>> cases = {{}, {true}, {true, false, true, false}};
        for (const std::vector<bool>& values : cases)
        {
            probe::Containers message{};
            message.bools = values;

            std::vector<std::uint8_t> bytes;
            ASSERT_TRUE(type_support.Serialize(message, &bytes)) << error_text();

            // Six empty sequences precede bools in Containers, so bytes 24..27 are the
            // element count of the bool sequence and every element follows as one octet
            // (0 / 1), the width of a CDR boolean.
            ASSERT_GE(bytes.size(), 28U + values.size()) << hex(bytes);
            const std::uint32_t count = static_cast<std::uint32_t>(bytes[24]) |
                                        (static_cast<std::uint32_t>(bytes[25]) << 8U) |
                                        (static_cast<std::uint32_t>(bytes[26]) << 16U) |
                                        (static_cast<std::uint32_t>(bytes[27]) << 24U);
            EXPECT_EQ(count, static_cast<std::uint32_t>(values.size())) << hex(bytes);
            for (std::size_t index = 0; index < values.size(); ++index)
            {
                EXPECT_EQ(bytes[28 + index], values[index] ? 1U : 0U) << hex(bytes);
            }

            probe::Containers decoded{};
            ASSERT_TRUE(type_support.Deserialize(bytes.data(), bytes.size(), &decoded))
                << error_text();
            ASSERT_EQ(decoded.bools.size(), values.size());
            for (std::size_t index = 0; index < values.size(); ++index)
            {
                EXPECT_EQ(decoded.bools[index], values[index]);
            }
        }
    }

    TEST(IdlTypeSupport, RoundTripsOptionalMembersInEveryPresenceCombination)
    {
        const TypeSupport<probe::Optionals> type_support(probe::Optionals_descriptor);

        probe::Optionals absent{};
        absent.always_i32 = -7;
        std::vector<std::uint8_t> absent_bytes;
        ASSERT_TRUE(type_support.Serialize(absent, &absent_bytes)) << error_text();
        EXPECT_EQ(absent_bytes.size(), 3U * 12U + 4U);
        probe::Optionals absent_decoded{};
        ASSERT_TRUE(type_support.Deserialize(absent_bytes.data(), absent_bytes.size(), &absent_decoded));
        EXPECT_FALSE(absent_decoded.maybe_i32.has_value());
        EXPECT_FALSE(absent_decoded.maybe_text.has_value());
        EXPECT_FALSE(absent_decoded.maybe_nested.has_value());
        EXPECT_EQ(absent_decoded.always_i32, -7);

        probe::Optionals present{};
        present.maybe_i32 = 42;
        present.maybe_text = "hi";
        present.maybe_nested = probe::Nested{5, "opt"};
        present.always_i32 = 1;
        std::vector<std::uint8_t> present_bytes;
        ASSERT_TRUE(type_support.Serialize(present, &present_bytes)) << error_text();
        probe::Optionals present_decoded{};
        ASSERT_TRUE(type_support.Deserialize(present_bytes.data(), present_bytes.size(), &present_decoded));
        ASSERT_TRUE(present_decoded.maybe_i32.has_value());
        EXPECT_EQ(*present_decoded.maybe_i32, 42);
        ASSERT_TRUE(present_decoded.maybe_text.has_value());
        EXPECT_EQ(*present_decoded.maybe_text, "hi");
        ASSERT_TRUE(present_decoded.maybe_nested.has_value());
        EXPECT_EQ(present_decoded.maybe_nested->value, 5);
        EXPECT_EQ(present_decoded.maybe_nested->label, "opt");
    }

    /// The XCDR1 layout of an @optional member, spelled out as the bytes documented in
    /// docs/design/astra_typesupport.md and confirmed against Cyclone DDS.
    TEST(IdlTypeSupport, WritesTheOptionalParameterHeaderLiterally)
    {
        const TypeSupport<probe::TailOptional> type_support(probe::TailOptional_descriptor);

        probe::TailOptional present{};
        present.head = 1;
        present.tail = "hi";
        std::vector<std::uint8_t> present_bytes;
        ASSERT_TRUE(type_support.Serialize(present, &present_bytes)) << error_text();
        const std::vector<std::uint8_t> expected_present = {
            0x01, 0x00, 0x00, 0x00,                                     // head
            0x01, 0x7f, 0x08, 0x00,                                     // PL short header, extended form
            0x01, 0x00, 0x00, 0x00,                                     // member id 1
            0x07, 0x00, 0x00, 0x00,                                     // payload length 7
            0x03, 0x00, 0x00, 0x00, 0x68, 0x69, 0x00};                  // "hi" with its NUL
        EXPECT_EQ(present_bytes, expected_present) << hex(present_bytes);

        probe::TailOptional absent{};
        absent.head = 1;
        std::vector<std::uint8_t> absent_bytes;
        ASSERT_TRUE(type_support.Serialize(absent, &absent_bytes)) << error_text();
        const std::vector<std::uint8_t> expected_absent = {
            0x01, 0x00, 0x00, 0x00,                                     // head
            0x01, 0x7f, 0x08, 0x00,                                     // PL short header
            0x01, 0x00, 0x00, 0x00,                                     // member id 1
            0x00, 0x00, 0x00, 0x00};                                    // length 0: the member is absent
        EXPECT_EQ(absent_bytes, expected_absent) << hex(absent_bytes);
    }

    TEST(IdlTypeSupport, RejectsMutableTypes)
    {
        SchemaCopy schema(probe::Nested_descriptor);
        schema.descriptor.extensibility = Extensibility::kMutable;
        const TypeSupport<probe::Nested> type_support(schema.descriptor);

        probe::Nested message{};
        std::vector<std::uint8_t> bytes;
        EXPECT_FALSE(type_support.Serialize(message, &bytes));
        EXPECT_NE(std::string(error_text()).find("@mutable"), std::string::npos) << error_text();
        EXPECT_TRUE(bytes.empty());

        probe::Nested decoded{};
        const std::vector<std::uint8_t> anything = {0, 1, 2, 3};
        EXPECT_FALSE(type_support.Deserialize(anything.data(), anything.size(), &decoded));
    }

    TEST(IdlTypeSupport, RejectsMapMembers)
    {
        SchemaCopy schema(probe::Nested_descriptor);
        schema.field(0).kind = FieldKind::kMap;
        const TypeSupport<probe::Nested> type_support(schema.descriptor);

        probe::Nested message{};
        std::vector<std::uint8_t> bytes;
        EXPECT_FALSE(type_support.Serialize(message, &bytes));
        EXPECT_NE(std::string(error_text()).find("map"), std::string::npos) << error_text();
    }

    TEST(IdlTypeSupport, RejectsATableThatDoesNotDescribeTheStruct)
    {
        {
            // Member count: the table has to have one entry per generated member.
            SchemaCopy schema(probe::Nested_descriptor);
            schema.descriptor.field_count = 99;
            const TypeSupport<probe::Nested> type_support(schema.descriptor);
            probe::Nested message{};
            std::vector<std::uint8_t> bytes;
            EXPECT_FALSE(type_support.Serialize(message, &bytes));
            EXPECT_NE(std::string(error_text()).find("declares 99 members"), std::string::npos)
                << error_text();
        }
        {
            // Member kind: "value" is an int32_t in the generated struct.
            SchemaCopy schema(probe::Nested_descriptor);
            schema.field(0).kind = FieldKind::kUInt64;
            const TypeSupport<probe::Nested> type_support(schema.descriptor);
            probe::Nested message{};
            std::vector<std::uint8_t> bytes;
            EXPECT_FALSE(type_support.Serialize(message, &bytes));
            EXPECT_NE(std::string(error_text()).find("does not describe"), std::string::npos)
                << error_text();
        }
        {
            // Element category: a sequence<float> member cannot name a struct element.
            SchemaCopy schema(probe::Containers_descriptor);
            schema.field(1).element = &probe::Nested_descriptor;
            const TypeSupport<probe::Containers> type_support(schema.descriptor);
            probe::Containers message{};
            std::vector<std::uint8_t> bytes;
            EXPECT_FALSE(type_support.Serialize(message, &bytes));
            EXPECT_NE(std::string(error_text()).find("composite element type"), std::string::npos)
                << error_text();
        }
        {
            // Element kind: docs/08-type-model.md §7.1 makes the table authoritative for
            // the element, so a table that disagrees with the generated element type is
            // refused instead of writing bytes of the wrong width.
            SchemaCopy schema(probe::Containers_descriptor);
            schema.field(1).element_kind = FieldKind::kUInt64; // the C++ element is float
            const TypeSupport<probe::Containers> type_support(schema.descriptor);
            probe::Containers message{};
            std::vector<std::uint8_t> bytes;
            EXPECT_FALSE(type_support.Serialize(message, &bytes));
            EXPECT_NE(std::string(error_text()).find("the elements are kUInt64"), std::string::npos)
                << error_text();
            EXPECT_TRUE(bytes.empty());
        }
        {
            // Array bound: std::array<int32_t, 3> cannot be described with bound 4.
            // fixed_i32 is the eighth member of Containers (the seven sequences, one of
            // them the boolean regression sequence, precede the arrays).
            SchemaCopy schema(probe::Containers_descriptor);
            schema.field(7).bound = 4;
            const TypeSupport<probe::Containers> type_support(schema.descriptor);
            probe::Containers message{};
            std::vector<std::uint8_t> bytes;
            EXPECT_FALSE(type_support.Serialize(message, &bytes));
            EXPECT_NE(std::string(error_text()).find("array bound"), std::string::npos)
                << error_text();
        }
        {
            // @optional: the C++ member is std::optional, the table says otherwise.
            SchemaCopy schema(probe::TailOptional_descriptor);
            schema.field(1).is_optional = false;
            const TypeSupport<probe::TailOptional> type_support(schema.descriptor);
            probe::TailOptional message{};
            std::vector<std::uint8_t> bytes;
            EXPECT_FALSE(type_support.Serialize(message, &bytes));
            EXPECT_NE(std::string(error_text()).find("@optional"), std::string::npos)
                << error_text();
        }
    }

    TEST(IdlTypeSupport, RejectsArgumentsThatCannotHoldTheResult)
    {
        const TypeSupport<probe::Nested> type_support(probe::Nested_descriptor);
        probe::Nested message{};
        EXPECT_FALSE(type_support.Serialize(message, nullptr));

        probe::Nested decoded{};
        EXPECT_FALSE(type_support.Deserialize(nullptr, 0, nullptr));

        const std::vector<std::uint8_t> bytes = {0x01, 0x00, 0x00, 0x00};
        EXPECT_FALSE(type_support.Deserialize(nullptr, bytes.size(), &decoded));
        EXPECT_NE(std::string(error_text()).find("data is null"), std::string::npos) << error_text();
    }

    TEST(IdlTypeSupport, RejectsMalformedSamples)
    {
        const TypeSupport<probe::Nested> nested_type_support(probe::Nested_descriptor);
        probe::Nested nested{};
        nested.value = 1;
        nested.label = "x";
        std::vector<std::uint8_t> bytes;
        ASSERT_TRUE(nested_type_support.Serialize(nested, &bytes)) << error_text();

        {
            // The terminator of the string replaced by a letter.
            std::vector<std::uint8_t> no_terminator = bytes;
            no_terminator.back() = 'A';
            probe::Nested decoded{};
            EXPECT_FALSE(nested_type_support.Deserialize(no_terminator.data(), no_terminator.size(),
                                                         &decoded));
            EXPECT_NE(std::string(error_text()).find("NUL terminated"), std::string::npos)
                << error_text();
        }
        {
            // A string length that claims more bytes than the sample carries.
            std::vector<std::uint8_t> bad_length = bytes;
            bad_length[4] = 0xff;
            probe::Nested decoded{};
            EXPECT_FALSE(nested_type_support.Deserialize(bad_length.data(), bad_length.size(),
                                                         &decoded));
            EXPECT_NE(std::string(error_text()).find("runs past the end"), std::string::npos)
                << error_text();
        }

        const TypeSupport<probe::TailOptional> optional_type_support(probe::TailOptional_descriptor);
        probe::TailOptional optional{};
        optional.head = 1;
        optional.tail = "hi";
        std::vector<std::uint8_t> optional_bytes;
        ASSERT_TRUE(optional_type_support.Serialize(optional, &optional_bytes)) << error_text();
        {
            // Not a parameter header Cyclone would write.
            std::vector<std::uint8_t> bad_header = optional_bytes;
            bad_header[4] = 0x02;
            probe::TailOptional decoded{};
            EXPECT_FALSE(optional_type_support.Deserialize(bad_header.data(), bad_header.size(),
                                                           &decoded));
            EXPECT_NE(std::string(error_text()).find("parameter header"), std::string::npos)
                << error_text();
        }
        {
            // The parameter id of another member: the sample belongs to a different schema.
            std::vector<std::uint8_t> bad_id = optional_bytes;
            bad_id[8] = 0x07;
            probe::TailOptional decoded{};
            EXPECT_FALSE(optional_type_support.Deserialize(bad_id.data(), bad_id.size(), &decoded));
            EXPECT_NE(std::string(error_text()).find("member id 7"), std::string::npos)
                << error_text();
        }

        const TypeSupport<probe::Containers> sequence_type_support(probe::Containers_descriptor);
        {
            // An element count that cannot fit the remaining bytes.
            const std::vector<std::uint8_t> bad_count = {0xff, 0xff, 0x00, 0x00};
            probe::Containers decoded{};
            EXPECT_FALSE(sequence_type_support.Deserialize(bad_count.data(), bad_count.size(),
                                                           &decoded));
            EXPECT_NE(std::string(error_text()).find("element count"), std::string::npos)
                << error_text();
        }
    }

    TEST(IdlTypeSupport, LeavesTheMessageDefaultConstructedWhenDecodingFails)
    {
        const TypeSupport<probe::Nested> type_support(probe::Nested_descriptor);
        probe::Nested decoded{};
        decoded.value = 1234;
        decoded.label = "keep out";
        const std::vector<std::uint8_t> truncated = {0x01, 0x00};
        EXPECT_FALSE(type_support.Deserialize(truncated.data(), truncated.size(), &decoded));
        EXPECT_EQ(decoded.value, 0);
        EXPECT_EQ(decoded.label, "");
    }

} // namespace
