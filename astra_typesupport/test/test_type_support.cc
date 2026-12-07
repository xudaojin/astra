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
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "astra/typesupport/type_support.hpp"

namespace
{

    using astra::typesupport::is_valid_schema_hash;
    using astra::typesupport::MessageDeleter;
    using astra::typesupport::TypeSupportHandle;

    constexpr const char kSampleTypeName[] = "astra.msg.v1.VehicleState";
    constexpr const char kSampleSchemaHash[] = "92ef11c1b9d65819860bd1e3d64d4bc1";

    /// Records the arguments of the hot path overload, so the vector convenience
    /// overload can be shown to forward them unchanged instead of copying.
    class RecordingTypeSupport final : public TypeSupportHandle
    {
    public:
        const char* type_name() const override { return kSampleTypeName; }
        const char* schema_hash() const override { return kSampleSchemaHash; }

        bool serialize(const void*, std::vector<std::uint8_t>&) const override { return false; }

        bool deserialize(const std::uint8_t* data, std::size_t size, void* message) const override
        {
            last_data_ = data;
            last_size_ = size;
            last_message_ = message;
            return true;
        }

        std::unique_ptr<void, MessageDeleter> create_message() const override
        {
            return std::unique_ptr<void, MessageDeleter>(nullptr, MessageDeleter());
        }

        mutable const std::uint8_t* last_data_ = nullptr;
        mutable std::size_t last_size_ = 0;
        mutable void* last_message_ = nullptr;
    };

} // namespace

TEST(IsValidSchemaHashTest, Accepts32LowercaseHexadecimalCharacters)
{
    EXPECT_TRUE(is_valid_schema_hash(kSampleSchemaHash));
    EXPECT_TRUE(is_valid_schema_hash("0123456789abcdef0123456789abcdef"));
    EXPECT_TRUE(is_valid_schema_hash("00000000000000000000000000000000"));
    EXPECT_TRUE(is_valid_schema_hash("ffffffffffffffffffffffffffffffff"));
}

TEST(IsValidSchemaHashTest, RejectsNullEmptyShortLongAndNonHex)
{
    EXPECT_FALSE(is_valid_schema_hash(nullptr));
    EXPECT_FALSE(is_valid_schema_hash(""));
    EXPECT_FALSE(is_valid_schema_hash("0123456789abcdef0123456789abcde")); // 31 characters
    EXPECT_FALSE(is_valid_schema_hash("0123456789abcdef0123456789abcdef0")); // 33 characters
    EXPECT_FALSE(is_valid_schema_hash("0123456789ABCDEF0123456789abcdef")); // uppercase is not the
                                                                            // wire format
    EXPECT_FALSE(is_valid_schema_hash("0123456789abcdef0123456789abcdeg")); // 'g' is not hex
    EXPECT_FALSE(is_valid_schema_hash("0123456789abcdef0123456789abcde ")); // trailing space
    EXPECT_FALSE(is_valid_schema_hash(" 123456789abcdef0123456789abcdef")); // leading space
    EXPECT_FALSE(is_valid_schema_hash("x123456789abcdef0123456789abcdef")); // 'x' is not hex
    EXPECT_FALSE(is_valid_schema_hash("0x23456789abcdef0123456789abcdef"));
}

TEST(TypeSupportMatchesTest, ComparesOnlyTheArgumentsThatAreSpecified)
{
    RecordingTypeSupport support;

    EXPECT_TRUE(support.matches(nullptr, nullptr));
    EXPECT_TRUE(support.matches("", ""));
    EXPECT_TRUE(support.matches(kSampleTypeName, nullptr));
    EXPECT_TRUE(support.matches(nullptr, kSampleSchemaHash));
    EXPECT_TRUE(support.matches(kSampleTypeName, kSampleSchemaHash));

    EXPECT_FALSE(support.matches("astra.msg.v1.Other", nullptr));
    EXPECT_FALSE(support.matches(nullptr, "ffffffffffffffffffffffffffffffff"));
    EXPECT_FALSE(support.matches("astra.msg.v1.Other", "ffffffffffffffffffffffffffffffff"));
    // A trailing blank is a real difference: the comparison is verbatim.
    EXPECT_FALSE(support.matches("astra.msg.v1.VehicleState ", nullptr));
}

TEST(TypeSupportDeserializeTest, VectorOverloadForwardsPointerAndSizeWithoutCopying)
{
    RecordingTypeSupport recording;
    const TypeSupportHandle& support = recording;
    const std::vector<std::uint8_t> buffer{1, 2, 3, 4};
    int message = 0;

    EXPECT_TRUE(support.deserialize(buffer, &message));
    EXPECT_EQ(buffer.data(), recording.last_data_);
    EXPECT_EQ(buffer.size(), recording.last_size_);
    EXPECT_EQ(&message, recording.last_message_);

    const std::vector<std::uint8_t> empty;
    EXPECT_TRUE(support.deserialize(empty, &message));
    EXPECT_EQ(0U, recording.last_size_);
}

TEST(TypeSupportTest, IsUsableThroughAConstSharedPointer)
{
    astra::typesupport::TypeSupportPtr support = std::make_shared<RecordingTypeSupport>();

    EXPECT_STREQ(kSampleTypeName, support->type_name());
    EXPECT_STREQ(kSampleSchemaHash, support->schema_hash());
    EXPECT_TRUE(support->matches(kSampleTypeName, kSampleSchemaHash));

    std::unique_ptr<void, MessageDeleter> message = support->create_message();
    EXPECT_EQ(nullptr, message.get());
}
