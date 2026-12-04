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

#include <cstdint>
#include <string>
#include <vector>

#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {
        namespace
        {

            TEST(RmwTypesTest, SerializedMessageDefaultsAreZero)
            {
                const SerializedMessage message;
                EXPECT_TRUE(message.type_name.empty());
                EXPECT_TRUE(message.schema_hash.empty());
                EXPECT_TRUE(message.payload.empty());
                EXPECT_EQ(0, message.sequence_number);
                EXPECT_EQ(0, message.stamp_sec);
                EXPECT_EQ(0u, message.stamp_nanosec);
            }

            TEST(RmwTypesTest, TopicNameAndTypeDefaultsAreEmpty)
            {
                const TopicNameAndType topic;
                EXPECT_TRUE(topic.name.empty());
                EXPECT_TRUE(topic.type_name.empty());
                EXPECT_TRUE(topic.schema_hash.empty());
            }

            TEST(RmwTypesTest, ResultOkCarriesNoMessageAndConvertsToTrue)
            {
                const Result result = Result::Ok();
                EXPECT_EQ(ErrorCode::kOk, result.code);
                EXPECT_TRUE(result.message.empty());
                EXPECT_TRUE(static_cast<bool>(result));
            }

            TEST(RmwTypesTest, ResultErrorCarriesCodeAndMessage)
            {
                const Result result =
                    Result::Error(ErrorCode::kQosIncompatible, "astra_rmw: Publisher: reliable vs best effort");
                EXPECT_EQ(ErrorCode::kQosIncompatible, result.code);
                EXPECT_EQ("astra_rmw: Publisher: reliable vs best effort", result.message);
                EXPECT_FALSE(static_cast<bool>(result));
            }

            TEST(RmwTypesTest, CodeNameCoversEveryEnumerator)
            {
                const char* const expected[] = {
                    "kOk",
                    "kInvalidArgument",
                    "kNotInitialized",
                    "kAlreadyExists",
                    "kNotFound",
                    "kQosIncompatible",
                    "kSchemaMismatch",
                    "kProtocolVersionMismatch",
                    "kSerializeFailed",
                    "kDeserializeFailed",
                    "kBackendFailure",
                    "kUnsupported",
                    "kTimeout",
                };
                const int last = static_cast<int>(ErrorCode::kTimeout);
                ASSERT_EQ(static_cast<int>(sizeof(expected) / sizeof(expected[0])) - 1, last);

                std::vector<std::string> seen;
                for (int index = 0; index <= last; ++index)
                {
                    Result result;
                    result.code = static_cast<ErrorCode>(index);
                    const std::string name = result.code_name();
                    EXPECT_EQ(std::string(expected[index]), name);
                    EXPECT_FALSE(name.empty());
                    for (const std::string& previous : seen)
                    {
                        EXPECT_NE(previous, name) << "code_name() must be unique per code";
                    }
                    seen.push_back(name);
                }

                Result out_of_range;
                out_of_range.code = static_cast<ErrorCode>(last + 1);
                EXPECT_EQ(std::string("kUnknown"), out_of_range.code_name());
                out_of_range.code = static_cast<ErrorCode>(-1);
                EXPECT_EQ(std::string("kUnknown"), out_of_range.code_name());
            }

            TEST(RmwTypesTest, BackendAbiVersionIsFrozen)
            {
                // Changing the ABI (struct layout, virtual function order, plugin entry points)
                // requires bumping this constant: docs/design/astra_rmw.md §3 and §6.
                EXPECT_EQ(1u, kBackendAbiVersion);
                static_assert(sizeof(kBackendAbiVersion) == sizeof(std::uint32_t),
                              "the ABI version is exchanged as a 32 bit value");
            }

        } // namespace
    } // namespace rmw
} // namespace astra
