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
#include "astra/rclcpp/context.hpp"

#include <string>
#include <utility>
#include <vector>

#include "astra/rcl/graph.hpp"
#include "astra/rclcpp/exceptions.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace
        {

            /// Throw the astra_rcl diagnostic of @p code unless it is OK.
            void ThrowIfFailed(astra_rcl_ret_t code, const std::string& what)
            {
                if (code != ASTRA_RCL_RET_OK)
                {
                    throw_rcl_error(code, what);
                }
            }

            /// A string the C ABI fills: initialized on construction, released on destruction,
            /// so an early return cannot leak the array.
            class StringArray
            {
            public:
                StringArray()
                {
                    ThrowIfFailed(astra_rcl_string_array_init(&array_, nullptr), "graph query: string array init");
                }

                ~StringArray()
                {
                    static_cast<void>(astra_rcl_string_array_fini(&array_));
                }

                StringArray(const StringArray&) = delete;
                StringArray& operator=(const StringArray&) = delete;

                astra_rcl_string_array_t* get() noexcept { return &array_; }

                std::string at(std::size_t index) const
                {
                    return (array_.data[index] == nullptr) ? std::string() : std::string(array_.data[index]);
                }

                std::size_t size() const noexcept { return array_.size; }

            private:
                astra_rcl_string_array_t array_{};
            };

            /// Same for the topic list: three arrays that always hold one entry per topic.
            class TopicNamesAndTypes
            {
            public:
                TopicNamesAndTypes()
                {
                    ThrowIfFailed(astra_rcl_topic_names_and_types_init(&topics_, nullptr),
                                  "graph query: topic list init");
                }

                ~TopicNamesAndTypes() { static_cast<void>(astra_rcl_topic_names_and_types_fini(&topics_)); }

                TopicNamesAndTypes(const TopicNamesAndTypes&) = delete;
                TopicNamesAndTypes& operator=(const TopicNamesAndTypes&) = delete;

                astra_rcl_topic_names_and_types_t* get() noexcept { return &topics_; }

                const astra_rcl_topic_names_and_types_t& view() const noexcept { return topics_; }

            private:
                astra_rcl_topic_names_and_types_t topics_{};
            };

            /// Same for the endpoint list.
            class EndpointInfoArray
            {
            public:
                EndpointInfoArray()
                {
                    ThrowIfFailed(astra_rcl_endpoint_info_array_init(&endpoints_, nullptr),
                                  "graph query: endpoint list init");
                }

                ~EndpointInfoArray() { static_cast<void>(astra_rcl_endpoint_info_array_fini(&endpoints_)); }

                EndpointInfoArray(const EndpointInfoArray&) = delete;
                EndpointInfoArray& operator=(const EndpointInfoArray&) = delete;

                astra_rcl_endpoint_info_array_t* get() noexcept { return &endpoints_; }
                const astra_rcl_endpoint_info_array_t& view() const noexcept { return endpoints_; }

            private:
                astra_rcl_endpoint_info_array_t endpoints_{};
            };

            /// @p value or "" when the C ABI reported a null string.
            std::string Owned(const char* value) { return (value == nullptr) ? std::string() : std::string(value); }

        } // namespace

        std::vector<Context::GraphTopic> Context::get_topic_names_and_types() const
        {
            TopicNamesAndTypes topics;
            ThrowIfFailed(astra_rcl_get_topic_names_and_types(handle(), topics.get()),
                          "get_topic_names_and_types");
            const astra_rcl_topic_names_and_types_t& view = topics.view();
            std::vector<GraphTopic> result;
            result.reserve(view.names.size);
            for (std::size_t index = 0; index < view.names.size; ++index)
            {
                GraphTopic entry;
                entry.name = Owned(view.names.data[index]);
                entry.type_name = Owned(view.type_names.data[index]);
                entry.schema_hash = Owned(view.schema_hashes.data[index]);
                result.push_back(std::move(entry));
            }
            return result;
        }

        Context::GraphEndpointCounts Context::count_endpoints(const std::string& topic) const
        {
            std::size_t publishers = 0;
            std::size_t subscribers = 0;
            ThrowIfFailed(astra_rcl_count_endpoints(handle(), topic.c_str(), &publishers, &subscribers),
                          "count_endpoints '" + topic + "'");
            GraphEndpointCounts counts;
            counts.publishers = publishers;
            counts.subscribers = subscribers;
            return counts;
        }

        std::vector<std::string> Context::get_participant_guids() const
        {
            StringArray guids;
            ThrowIfFailed(astra_rcl_get_participants(handle(), guids.get()), "get_participants");
            std::vector<std::string> result;
            result.reserve(guids.size());
            for (std::size_t index = 0; index < guids.size(); ++index)
            {
                result.push_back(guids.at(index));
            }
            return result;
        }

        std::vector<Context::GraphEndpoint> Context::get_endpoint_info(const std::string& topic) const
        {
            EndpointInfoArray endpoints;
            ThrowIfFailed(astra_rcl_get_endpoint_info(handle(), topic.c_str(), endpoints.get()),
                          "get_endpoint_info '" + topic + "'");
            const astra_rcl_endpoint_info_array_t& view = endpoints.view();
            std::vector<GraphEndpoint> result;
            result.reserve(view.size);
            for (std::size_t index = 0; index < view.size; ++index)
            {
                GraphEndpoint entry;
                entry.guid = Owned(view.data[index].guid);
                entry.is_publisher = view.data[index].is_publisher;
                entry.type_name = Owned(view.data[index].type_name);
                entry.schema_hash = Owned(view.data[index].schema_hash);
                result.push_back(std::move(entry));
            }
            return result;
        }

    } // namespace rclcpp
} // namespace astra
