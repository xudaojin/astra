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
#include "astra/rcl/graph.hpp"

#include <cstring>
#include <string>
#include <vector>

#include "astra/rcl/detail/state.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rcutils/allocator.hpp"
#include "astra/rcutils/string_array.hpp"

namespace
{
    constexpr const char* kWhere = "graph";

    /// The allocator of @p array, or the process default when the caller zero-initialized
    /// the struct instead of calling its init function.
    astra_rcutils_allocator_t AllocatorOf(const astra_rcl_allocator_t& allocator)
    {
        if (allocator.allocate == nullptr || allocator.deallocate == nullptr || allocator.reallocate == nullptr)
        {
            return astra_rcutils_get_default_allocator();
        }
        return astra::rcl::ToRcutilsAllocator(allocator);
    }

    /// Release every element and the storage of @p array, keeping its allocator.
    void ClearStrings(astra_rcl_string_array_t* array)
    {
        const astra_rcl_allocator_t allocator = array->allocator;
        const astra_rcutils_allocator_t rcutils_allocator = AllocatorOf(allocator);
        for (size_t index = 0; index < array->size; ++index)
        {
            astra_rcutils_deallocate(array->data[index], &rcutils_allocator);
        }
        astra_rcutils_deallocate(array->data, &rcutils_allocator);
        array->data = nullptr;
        array->size = 0;
        array->capacity = 0;
    }

    /// Append a copy of @p value. Returns false on allocation failure, leaving the array
    /// valid (fini-able) and unchanged in what it already held.
    bool AppendString(astra_rcl_string_array_t* array, const std::string& value)
    {
        if (array->size == array->capacity)
        {
            const astra_rcutils_allocator_t allocator = AllocatorOf(array->allocator);
            const size_t grown = (array->capacity == 0) ? 8 : array->capacity * 2;
            auto* data = static_cast<char**>(astra_rcutils_reallocate(array->data, grown * sizeof(char*), &allocator));
            if (data == nullptr)
            {
                return false;
            }
            for (size_t index = array->capacity; index < grown; ++index)
            {
                data[index] = nullptr;
            }
            array->data = data;
            array->capacity = grown;
        }
        const astra_rcutils_allocator_t allocator = AllocatorOf(array->allocator);
        auto* copy = static_cast<char*>(astra_rcutils_allocate(value.size() + 1, &allocator));
        if (copy == nullptr)
        {
            return false;
        }
        std::memcpy(copy, value.c_str(), value.size() + 1);
        array->data[array->size] = copy;
        ++array->size;
        return true;
    }

    /// Release every record and the storage of @p endpoints, keeping its allocator.
    void ClearEndpoints(astra_rcl_endpoint_info_array_t* endpoints)
    {
        const astra_rcutils_allocator_t allocator = AllocatorOf(endpoints->allocator);
        for (size_t index = 0; index < endpoints->size; ++index)
        {
            astra_rcutils_deallocate(endpoints->data[index].guid, &allocator);
            astra_rcutils_deallocate(endpoints->data[index].type_name, &allocator);
            astra_rcutils_deallocate(endpoints->data[index].schema_hash, &allocator);
        }
        astra_rcutils_deallocate(endpoints->data, &allocator);
        endpoints->data = nullptr;
        endpoints->size = 0;
    }

    /// Append one endpoint record; the three strings are copied through the array allocator.
    bool AppendEndpoint(astra_rcl_endpoint_info_array_t* endpoints, const astra::rmw::EndpointInfo& info)
    {
        const astra_rcutils_allocator_t allocator = AllocatorOf(endpoints->allocator);
        auto* data = static_cast<astra_rcl_endpoint_info_t*>(
            astra_rcutils_reallocate(endpoints->data, (endpoints->size + 1) * sizeof(astra_rcl_endpoint_info_t),
                                     &allocator));
        if (data == nullptr)
        {
            return false;
        }
        endpoints->data = data;
        astra_rcl_endpoint_info_t* entry = &data[endpoints->size];
        const std::string values[3] = {info.guid, info.type_name, info.schema_hash};
        char** fields[3] = {&entry->guid, &entry->type_name, &entry->schema_hash};
        for (int index = 0; index < 3; ++index)
        {
            *fields[index] = nullptr;
        }
        entry->is_publisher = info.is_publisher;
        for (int index = 0; index < 3; ++index)
        {
            auto* copy = static_cast<char*>(astra_rcutils_allocate(values[index].size() + 1, &allocator));
            if (copy == nullptr)
            {
                astra_rcutils_deallocate(entry->guid, &allocator);
                astra_rcutils_deallocate(entry->type_name, &allocator);
                astra_rcutils_deallocate(entry->schema_hash, &allocator);
                return false;
            }
            std::memcpy(copy, values[index].c_str(), values[index].size() + 1);
            *fields[index] = copy;
        }
        ++endpoints->size;
        return true;
    }

    /// Resolve the participant of @p context into @p out, or report why there is none.
    astra_rcl_ret_t ParticipantOf(const astra_rcl_context_t* context, const char* where,
                                  astra::rmw::Participant** out)
    {
        *out = nullptr;
        if (context == nullptr)
        {
            return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "%s: context is null", where);
        }
        auto* state = astra::rcl::StateOf<astra::rcl::ContextState>(context->impl);
        if (state == nullptr)
        {
            return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                         "%s: the context is not initialized or already shut down", where);
        }
        *out = state->participant();
        if (*out == nullptr)
        {
            return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                         "%s: the context is shut down; it has no participant", where);
        }
        return ASTRA_RCL_RET_OK;
    }

    astra_rcl_ret_t OutOfMemory(const char* where) { return astra::rcl::SetErrorf(ASTRA_RCL_RET_BAD_ALLOC, "%s: out of memory", where); }

} // namespace

// The rcl string array is the rcutils one: same fields, same invariants. A drift would
// hand astra_rcutils a struct it cannot interpret.
static_assert(sizeof(astra_rcl_string_array_t) == sizeof(astra_rcutils_string_array_t),
              "astra_rcl_string_array_t must keep the layout of astra_rcutils_string_array_t");

extern "C" {

astra_rcl_ret_t astra_rcl_string_array_init(astra_rcl_string_array_t* array, const astra_rcl_allocator_t* allocator)
{
    return astra::rcl::Guarded(
        "string_array_init",
        [&]() -> astra_rcl_ret_t
        {
            if (array == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "string_array_init: array is null");
            }
            if (array->size != 0 || array->data != nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_STATE,
                                             "string_array_init: the array already holds %zu string(s); "
                                             "fini it before initializing it again",
                                             array->size);
            }
            array->data = nullptr;
            array->size = 0;
            array->capacity = 0;
            array->allocator = (allocator == nullptr) ? astra_rcl_get_default_allocator() : *allocator;
            return ASTRA_RCL_RET_OK;
        });
}

astra_rcl_ret_t astra_rcl_string_array_fini(astra_rcl_string_array_t* array)
{
    return astra::rcl::Guarded(
        "string_array_fini",
        [&]() -> astra_rcl_ret_t
        {
            if (array == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "string_array_fini: array is null");
            }
            ClearStrings(array);
            array->allocator = astra_rcl_get_zero_initialized_allocator();
            return ASTRA_RCL_RET_OK;
        });
}

astra_rcl_ret_t astra_rcl_topic_names_and_types_init(astra_rcl_topic_names_and_types_t* topics,
                                                     const astra_rcl_allocator_t* allocator)
{
    return astra::rcl::Guarded(
        "topic_names_and_types_init",
        [&]() -> astra_rcl_ret_t
        {
            if (topics == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                             "topic_names_and_types_init: topics is null");
            }
            const astra_rcl_allocator_t chosen = (allocator == nullptr) ? astra_rcl_get_default_allocator() : *allocator;
            astra_rcl_ret_t status = astra_rcl_string_array_init(&topics->names, &chosen);
            if (status != ASTRA_RCL_RET_OK)
            {
                return status;
            }
            status = astra_rcl_string_array_init(&topics->type_names, &chosen);
            if (status != ASTRA_RCL_RET_OK)
            {
                static_cast<void>(astra_rcl_string_array_fini(&topics->names));
                return status;
            }
            status = astra_rcl_string_array_init(&topics->schema_hashes, &chosen);
            if (status != ASTRA_RCL_RET_OK)
            {
                static_cast<void>(astra_rcl_string_array_fini(&topics->names));
                static_cast<void>(astra_rcl_string_array_fini(&topics->type_names));
                return status;
            }
            return ASTRA_RCL_RET_OK;
        });
}

astra_rcl_ret_t astra_rcl_topic_names_and_types_fini(astra_rcl_topic_names_and_types_t* topics)
{
    return astra::rcl::Guarded(
        "topic_names_and_types_fini",
        [&]() -> astra_rcl_ret_t
        {
            if (topics == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                             "topic_names_and_types_fini: topics is null");
            }
            static_cast<void>(astra_rcl_string_array_fini(&topics->names));
            static_cast<void>(astra_rcl_string_array_fini(&topics->type_names));
            static_cast<void>(astra_rcl_string_array_fini(&topics->schema_hashes));
            return ASTRA_RCL_RET_OK;
        });
}

astra_rcl_ret_t astra_rcl_endpoint_info_array_init(astra_rcl_endpoint_info_array_t* endpoints,
                                                   const astra_rcl_allocator_t* allocator)
{
    return astra::rcl::Guarded(
        "endpoint_info_array_init",
        [&]() -> astra_rcl_ret_t
        {
            if (endpoints == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                             "endpoint_info_array_init: endpoints is null");
            }
            if (endpoints->size != 0 || endpoints->data != nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_STATE,
                                             "endpoint_info_array_init: the array already holds %zu record(s); "
                                             "fini it before initializing it again",
                                             endpoints->size);
            }
            endpoints->data = nullptr;
            endpoints->size = 0;
            endpoints->allocator = (allocator == nullptr) ? astra_rcl_get_default_allocator() : *allocator;
            return ASTRA_RCL_RET_OK;
        });
}

astra_rcl_ret_t astra_rcl_endpoint_info_array_fini(astra_rcl_endpoint_info_array_t* endpoints)
{
    return astra::rcl::Guarded(
        "endpoint_info_array_fini",
        [&]() -> astra_rcl_ret_t
        {
            if (endpoints == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                             "endpoint_info_array_fini: endpoints is null");
            }
            ClearEndpoints(endpoints);
            endpoints->allocator = astra_rcl_get_zero_initialized_allocator();
            return ASTRA_RCL_RET_OK;
        });
}

astra_rcl_ret_t astra_rcl_get_topic_names_and_types(const astra_rcl_context_t* context,
                                                    astra_rcl_topic_names_and_types_t* topics)
{
    return astra::rcl::Guarded(
        "get_topic_names_and_types",
        [&]() -> astra_rcl_ret_t
        {
            if (topics == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                             "get_topic_names_and_types: topics is null");
            }
            const char* where = "get_topic_names_and_types";
            astra::rmw::Participant* participant = nullptr;
            const astra_rcl_ret_t resolved = ParticipantOf(context, where, &participant);
            if (resolved != ASTRA_RCL_RET_OK)
            {
                return resolved;
            }
            ClearStrings(&topics->names);
            ClearStrings(&topics->type_names);
            ClearStrings(&topics->schema_hashes);

            std::vector<astra::rmw::TopicNameAndType> entries;
            const astra::rmw::Result result = participant->GetTopicNamesAndTypes(&entries);
            if (!result)
            {
                return astra::rcl::FromRmwResult(result, where);
            }
            for (const astra::rmw::TopicNameAndType& entry : entries)
            {
                if (!AppendString(&topics->names, entry.name) || !AppendString(&topics->type_names, entry.type_name) ||
                    !AppendString(&topics->schema_hashes, entry.schema_hash))
                {
                    // The three arrays are one value: a half appended entry would break the
                    // "index i belongs to index i" rule the header promises, so nothing is
                    // reported instead of a truncated record.
                    ClearStrings(&topics->names);
                    ClearStrings(&topics->type_names);
                    ClearStrings(&topics->schema_hashes);
                    return OutOfMemory(where);
                }
            }
            return ASTRA_RCL_RET_OK;
        });
}

astra_rcl_ret_t astra_rcl_count_endpoints(const astra_rcl_context_t* context, const char* topic, size_t* publishers,
                                          size_t* subscribers)
{
    return astra::rcl::Guarded(
        "count_endpoints",
        [&]() -> astra_rcl_ret_t
        {
            if (publishers == nullptr || subscribers == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                             "count_endpoints: publishers and subscribers must not be null");
            }
            *publishers = 0;
            *subscribers = 0;
            if (topic == nullptr || topic[0] == '\0')
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "count_endpoints: topic is null or empty");
            }
            const char* where = "count_endpoints";
            astra::rmw::Participant* participant = nullptr;
            const astra_rcl_ret_t resolved = ParticipantOf(context, where, &participant);
            if (resolved != ASTRA_RCL_RET_OK)
            {
                return resolved;
            }
            astra::rmw::EndpointCounts counts;
            const astra::rmw::Result result = participant->CountEndpoints(topic, &counts);
            if (!result)
            {
                return astra::rcl::FromRmwResult(result, where);
            }
            *publishers = counts.publishers;
            *subscribers = counts.subscribers;
            return ASTRA_RCL_RET_OK;
        });
}

astra_rcl_ret_t astra_rcl_get_participants(const astra_rcl_context_t* context, astra_rcl_string_array_t* guids)
{
    return astra::rcl::Guarded(
        "get_participants",
        [&]() -> astra_rcl_ret_t
        {
            if (guids == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "get_participants: guids is null");
            }
            const char* where = "get_participants";
            astra::rmw::Participant* participant = nullptr;
            const astra_rcl_ret_t resolved = ParticipantOf(context, where, &participant);
            if (resolved != ASTRA_RCL_RET_OK)
            {
                return resolved;
            }
            ClearStrings(guids);

            std::vector<astra::rmw::ParticipantInfo> entries;
            const astra::rmw::Result result = participant->GetParticipants(&entries);
            if (!result)
            {
                return astra::rcl::FromRmwResult(result, where);
            }
            for (const astra::rmw::ParticipantInfo& entry : entries)
            {
                if (!AppendString(guids, entry.guid))
                {
                    return OutOfMemory(where);
                }
            }
            return ASTRA_RCL_RET_OK;
        });
}

astra_rcl_ret_t astra_rcl_get_endpoint_info(const astra_rcl_context_t* context, const char* topic,
                                            astra_rcl_endpoint_info_array_t* endpoints)
{
    return astra::rcl::Guarded(
        "get_endpoint_info",
        [&]() -> astra_rcl_ret_t
        {
            if (endpoints == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "get_endpoint_info: endpoints is null");
            }
            if (topic == nullptr || topic[0] == '\0')
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "get_endpoint_info: topic is null or empty");
            }
            const char* where = "get_endpoint_info";
            astra::rmw::Participant* participant = nullptr;
            const astra_rcl_ret_t resolved = ParticipantOf(context, where, &participant);
            if (resolved != ASTRA_RCL_RET_OK)
            {
                return resolved;
            }
            ClearEndpoints(endpoints);

            std::vector<astra::rmw::EndpointInfo> entries;
            const astra::rmw::Result result = participant->GetEndpointInfo(topic, &entries);
            if (!result)
            {
                return astra::rcl::FromRmwResult(result, where);
            }
            for (const astra::rmw::EndpointInfo& entry : entries)
            {
                if (!AppendEndpoint(endpoints, entry))
                {
                    return OutOfMemory(where);
                }
            }
            return ASTRA_RCL_RET_OK;
        });
}

} // extern "C"
