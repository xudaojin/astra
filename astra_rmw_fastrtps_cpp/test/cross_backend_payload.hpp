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
#ifndef ASTRA_RMW_FASTRTPS_TEST_CROSS_BACKEND_PAYLOAD_HPP_
#define ASTRA_RMW_FASTRTPS_TEST_CROSS_BACKEND_PAYLOAD_HPP_

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

// Shared contract of the two cross backend executables: one topic identity, one
// deterministic payload pattern, one domain source. Test code only - the module
// itself never prints (docs/design/astra_rmw_fastrtps_cpp.md §8.1 item 6).
namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {
            namespace test
            {

                inline constexpr char kTopic[] = "/e2e/interop/state";
                // Module private message name on purpose (docs/03 D9): a test fixture must not
                // reuse a business type name.
                inline constexpr char kTypeName[] = "astra.test.fastrtps_cpp.v1.E2eState";
                inline constexpr char kSchemaHash[] = "0123456789abcdef0123456789abcdef";
                inline constexpr std::size_t kPayloadSize = 64;
                inline constexpr std::int64_t kStampBaseSec = 1700000000;
                inline constexpr std::uint32_t kStampNanosec = 123456789;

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

                /// ASTRA_TEST_DOMAIN as a string; 11 when unset, so the run cannot collide with
                /// the unit test domains (50..55) or the contract suite (0/42).
                inline std::string TestDomain()
                {
                    const char* value = std::getenv("ASTRA_TEST_DOMAIN");
                    if (value == nullptr || *value == '\0')
                    {
                        return std::string("11");
                    }
                    return std::string(value);
                }

                inline void LogToStderr(void* user_data, int severity, const char* message)
                {
                    static_cast<void>(user_data);
                    std::fprintf(stderr, "[log severity %d] %s\n", severity, message == nullptr ? "" : message);
                    std::fflush(stderr);
                }

            } // namespace test
        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_TEST_CROSS_BACKEND_PAYLOAD_HPP_
