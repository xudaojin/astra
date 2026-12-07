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
// The typed topic sample both halves of the cross process and cross backend typed runs
// share: one fixture type (test/idl/typed_topic.idl), one set of field values, one field by
// field comparison. Publisher and subscriber therefore cannot drift apart, and a mismatch
// is a wire problem instead of a test problem.

#ifndef ASTRA_RMW_FASTRTPS_TEST_TYPED_TOPIC_SAMPLE_HPP_
#define ASTRA_RMW_FASTRTPS_TEST_TYPED_TOPIC_SAMPLE_HPP_

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "astra/rmw/log_sink.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/types.hpp"
// One generated header per type of the fixture .idl; the two sample shapes need four.
#include "astra_rmw_test_fd_Frame.hpp"
#include "astra_rmw_test_fd_Report.hpp"
#include "astra_rmw_test_fd_Vec2.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {
            namespace test
            {

                /// The DDS topic both halves use (the backend prefixes it, docs/02 §3).
                inline constexpr char kTypedTopic[] = "/typed/report";
                /// Samples the subscriber must validate.
                inline constexpr int kTypedSampleCount = 5;

#if defined(ASTRA_TYPED_TEST_APPENDABLE_SAMPLE)
                /// The Fast DDS only fixture: @appendable with an @optional member, i.e. every
                /// construct the typed path must not lose. Cyclone DDS encodes a type like this as
                /// XCDR2 and therefore cannot be the peer of an XCDR1 endpoint
                /// (docs/design/astra_rmw_fastrtps_cpp.md "typed topic"), so this sample is used
                /// only by the runs in which both halves are this backend.
                using TypedSampleType = astra::rmw_test::fd::Report;
                inline constexpr char kTypedTypeName[] = "astra::rmw_test::fd::Report";
#else
                /// The cross backend fixture: all @final, nothing @optional -- the subset of IDL
                /// whose samples Cyclone DDS itself writes as XCDR1, which is the only
                /// representation astra::typesupport::TypeSupport<T> speaks.
                using TypedSampleType = astra::rmw_test::fd::Frame;
                inline constexpr char kTypedTypeName[] = "astra::rmw_test::fd::Frame";
#endif

                /// DDS domain of the run, override with ASTRA_TEST_DOMAIN.
                inline std::string TypedTestDomain()
                {
                    const char* domain = std::getenv("ASTRA_TEST_DOMAIN");
                    return domain == nullptr ? "96" : domain;
                }

                inline void LogToStderr(void* user_data, int level, const char* message)
                {
                    static_cast<void>(user_data);
                    std::fprintf(stderr, "[backend %d] %s\n", level, message);
                }

                /// One sample whose every member is a function of @p sequence, so a sample that
                /// arrives out of order or with a lost member cannot be mistaken for another.
                inline TypedSampleType MakeTypedSample(int sequence)
                {
                    TypedSampleType sample;
                    sample.label = "sample-" + std::to_string(sequence);
                    sample.usage = {static_cast<float>(sequence), static_cast<float>(sequence) + 0.5F,
                                    -static_cast<float>(sequence)};
                    sample.origin.x = static_cast<double>(sequence) * 1.5;
                    sample.origin.y = -static_cast<double>(sequence) * 0.25;
#if defined(ASTRA_TYPED_TEST_APPENDABLE_SAMPLE)
                    sample.sequence_number = 1000 + sequence;
#endif
                    return sample;
                }

                /// Field by field comparison of @p received against MakeTypedSample(@p sequence);
                /// returns the mismatch count, and names the first mismatch in @p detail.
                inline int TypedMismatches(const TypedSampleType& received, int sequence, std::string* detail)
                {
                    const TypedSampleType expected = MakeTypedSample(sequence);
                    int mismatches = 0;
                    if (received.label != expected.label)
                    {
                        ++mismatches;
                        *detail += " label='" + received.label + "'";
                    }
                    if (received.usage != expected.usage)
                    {
                        ++mismatches;
                        *detail += " usage(size=" + std::to_string(received.usage.size()) + ")";
                    }
                    if (received.origin.x != expected.origin.x || received.origin.y != expected.origin.y)
                    {
                        ++mismatches;
                        *detail += " origin=(" + std::to_string(received.origin.x) + "," +
                                   std::to_string(received.origin.y) + ")";
                    }
#if defined(ASTRA_TYPED_TEST_APPENDABLE_SAMPLE)
                    if (!received.sequence_number.has_value() || *received.sequence_number != 1000 + sequence)
                    {
                        ++mismatches;
                        *detail += " sequence_number=" +
                                   (received.sequence_number.has_value()
                                        ? std::to_string(*received.sequence_number)
                                        : std::string("absent"));
                    }
#endif
                    return mismatches;
                }

                /// Print what this participant sees of the domain, for the diagnosis of a run that
                /// timed out: a peer that never appears, a peer whose type name differs and a peer
                /// that is there but produces no sample are three different bugs.
                inline void DumpGraph(astra::rmw::Participant* participant, const char* topic)
                {
                    std::vector<astra::rmw::TopicNameAndType> topics;
                    const astra::rmw::Result listed = participant->GetTopicNamesAndTypes(&topics);
                    std::fprintf(stderr, "graph: topics=%zu%s\n", topics.size(), listed ? "" : " (query failed)");
                    for (const astra::rmw::TopicNameAndType& entry : topics)
                    {
                        std::fprintf(stderr, "graph:   topic '%s' type '%s' schema '%s'\n", entry.name.c_str(),
                                     entry.type_name.c_str(), entry.schema_hash.c_str());
                    }
                    std::vector<astra::rmw::EndpointInfo> endpoints;
                    if (participant->GetEndpointInfo(topic, &endpoints))
                    {
                        std::fprintf(stderr, "graph: endpoints of '%s'=%zu\n", topic, endpoints.size());
                        for (const astra::rmw::EndpointInfo& endpoint : endpoints)
                        {
                            std::fprintf(stderr, "graph:   %s %s type '%s'\n", endpoint.guid.c_str(),
                                         endpoint.is_publisher ? "writer" : "reader", endpoint.type_name.c_str());
                        }
                    }
                    astra::rmw::EndpointCounts counts;
                    if (participant->CountEndpoints(topic, &counts))
                    {
                        std::fprintf(stderr, "graph: counts of '%s': %zu writers, %zu readers\n", topic,
                                     counts.publishers, counts.subscribers);
                    }
                    std::fflush(stderr);
                }

            } // namespace test
        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_TEST_TYPED_TOPIC_SAMPLE_HPP_
