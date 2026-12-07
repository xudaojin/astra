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
#include "astra/rmw_cyclonedds/detail/topic_naming.hpp"

#include <string>

#include "astra/rmw_cyclonedds/detail/dds_error.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            Result EncodeTopicName(const std::string& user_topic, const std::string& schema_hash, std::string* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "EncodeTopicName", "the output string is null");
                }
                if (user_topic.empty())
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "EncodeTopicName", "the topic name is empty");
                }

                // The user part of the name: one leading '/' is dropped, every other '/' opens a
                // new segment.
                std::string segments;
                segments.reserve(user_topic.size());
                const std::size_t begin = user_topic.front() == '/' ? 1 : 0;
                for (std::size_t index = begin; index < user_topic.size(); ++index)
                {
                    if (user_topic[index] == '/')
                    {
                        segments.append("__");
                    }
                    else
                    {
                        segments.push_back(user_topic[index]);
                    }
                }
                if (segments.empty())
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "EncodeTopicName",
                                        "topic '" + user_topic + "' has no segment left after normalisation");
                }

                std::string candidate = kDdsTopicNamePrefix + segments;
                if (candidate.size() <= kMaxDdsTopicNameLength)
                {
                    *out = std::move(candidate);
                    return Result::Ok();
                }

                const std::size_t suffix_size =
                    schema_hash.size() < kSchemaHashSuffixLength ? schema_hash.size() : kSchemaHashSuffixLength;
                std::string truncated = candidate.substr(0, kTruncatedTopicPrefixLength);
                truncated.append("__");
                truncated.append(schema_hash, 0, suffix_size);
                *out = std::move(truncated);
                return Result::Ok();
            }

            Result DecodeTopicName(const std::string& dds_name, std::string* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "DecodeTopicName", "the output string is null");
                }

                const std::string prefix(kDdsTopicNamePrefix);
                if (dds_name.size() <= prefix.size() || dds_name.compare(0, prefix.size(), prefix) != 0)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "DecodeTopicName",
                                        "topic '" + dds_name + "' is not inside the '" + prefix + "' namespace");
                }

                // Every "__" opens a new segment again, and the leading '/' is restored: the
                // canonical user facing form (see the header for what cannot be recovered).
                std::string user_topic;
                user_topic.reserve(dds_name.size() - prefix.size());
                user_topic.push_back('/');
                for (std::size_t index = prefix.size(); index < dds_name.size(); ++index)
                {
                    if (dds_name[index] == '_' && index + 1 < dds_name.size() && dds_name[index + 1] == '_')
                    {
                        user_topic.push_back('/');
                        ++index;
                        continue;
                    }
                    user_topic.push_back(dds_name[index]);
                }
                if (user_topic.size() <= 1)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "DecodeTopicName",
                                        "topic '" + dds_name + "' has no segment left after decoding");
                }
                *out = std::move(user_topic);
                return Result::Ok();
            }

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra
