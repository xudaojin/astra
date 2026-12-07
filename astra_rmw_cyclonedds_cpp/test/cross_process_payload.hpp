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
#ifndef ASTRA_RMW_CYCLONEDDS_TEST_CROSS_PROCESS_PAYLOAD_HPP_
#define ASTRA_RMW_CYCLONEDDS_TEST_CROSS_PROCESS_PAYLOAD_HPP_

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

// Shared contract of the two cross process executables: one topic identity, one
// deterministic payload pattern, one domain source. Test code only - the module
// itself never prints (docs/design/astra_rmw_cyclonedds_cpp.md §8.1 item 6).
namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {
            namespace test
            {

                inline constexpr char kTopic[] = "/e2e/vehicle/state";
                // The graph case uses a topic and a domain of its own: it must not see, or be seen
                // by, the sample round trip above.
                inline constexpr char kGraphTopic[] = "/e2e/graph/state";
                inline constexpr char kGraphTypeName[] = "astra.test.cyclonedds_cpp.v1.E2eGraphState";
                inline constexpr char kGraphSchemaHash[] = "fedcba9876543210fedcba9876543210";
                // Module private message name on purpose (docs/03 D9): a test fixture must not
                // reuse a business type name.
                inline constexpr char kTypeName[] = "astra.test.cyclonedds_cpp.v1.E2eState";
                inline constexpr char kSchemaHash[] = "0123456789abcdef0123456789abcdef";
                inline constexpr std::size_t kPayloadSize = 64;
                inline constexpr std::int64_t kStampBaseSec = 1700000000;

                /// byte[i] = (sequence * 31 + i * 7) & 0xFF, with the big endian sequence number
                /// in the first eight bytes so a reordered or duplicated sample is visible.
                inline std::vector<std::uint8_t> MakePayload(std::int64_t sequence)
                {
                    std::vector<std::uint8_t> payload(kPayloadSize);
                    for (std::size_t index = 0; index < kPayloadSize; ++index)
                    {
                        payload[index] =
                            static_cast<std::uint8_t>((sequence * 31 + static_cast<std::int64_t>(index) * 7) & 0xFF);
                    }
                    for (std::size_t index = 0; index < 8; ++index)
                    {
                        payload[index] = static_cast<std::uint8_t>((sequence >> (8 * (7 - index))) & 0xFF);
                    }
                    return payload;
                }

                inline bool PayloadMatches(const std::vector<std::uint8_t>& payload, std::int64_t sequence)
                {
                    return payload == MakePayload(sequence);
                }

                /// ASTRA_TEST_DOMAIN as a string; 73 when unset, so the run cannot collide with
                /// the unit tests (77/78/79) or the contract suite (0/42).
                inline std::string TestDomain()
                {
                    const char* value = std::getenv("ASTRA_TEST_DOMAIN");
                    if (value == nullptr || *value == '\0')
                    {
                        return std::string("73");
                    }
                    return std::string(value);
                }

                /// ASTRA_TEST_GRAPH_DOMAIN as a string; 74 when unset, so the graph case has a
                /// domain of its own next to the sample round trip (73).
                inline std::string GraphDomain()
                {
                    const char* value = std::getenv("ASTRA_TEST_GRAPH_DOMAIN");
                    if (value == nullptr || *value == '\0')
                    {
                        return std::string("74");
                    }
                    return std::string(value);
                }

                inline void LogToStderr(void* user_data, int level, const char* message)
                {
                    static_cast<void>(user_data);
                    std::fprintf(stderr, "[log level %d] %s\n", level, message == nullptr ? "" : message);
                    std::fflush(stderr);
                }

            } // namespace test
        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_CYCLONEDDS_TEST_CROSS_PROCESS_PAYLOAD_HPP_
