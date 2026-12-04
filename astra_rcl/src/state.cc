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
#include "astra/rcl/detail/state.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <utility>

#include "astra/logging/alog.hpp"
#include "astra/logging/logging.hpp"
#include "astra/logging/severity.hpp"
#include "astra/rcutils/error_handling.hpp"

namespace astra
{
    namespace rcl
    {
        namespace
        {

            constexpr std::size_t kErrorMessageCapacity = 1024;
            constexpr std::size_t kMaxTopicLength = 255;

        } // namespace

        astra_rcl_ret_t RmwCodeToRet(rmw::ErrorCode code) noexcept
        {
            switch (code)
            {
            case rmw::ErrorCode::kOk:
                return ASTRA_RCL_RET_OK;
            case rmw::ErrorCode::kInvalidArgument:
                return ASTRA_RCL_RET_INVALID_ARGUMENT;
            case rmw::ErrorCode::kNotInitialized:
                return ASTRA_RCL_RET_NOT_INITIALIZED;
            case rmw::ErrorCode::kAlreadyExists:
                return ASTRA_RCL_RET_ALREADY_EXISTS;
            case rmw::ErrorCode::kNotFound:
                return ASTRA_RCL_RET_NOT_FOUND;
            case rmw::ErrorCode::kQosIncompatible:
                return ASTRA_RCL_RET_QOS_INCOMPATIBLE;
            case rmw::ErrorCode::kSchemaMismatch:
                return ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH;
            case rmw::ErrorCode::kSerializeFailed:
                return ASTRA_RCL_RET_SERIALIZE_FAILED;
            case rmw::ErrorCode::kDeserializeFailed:
                return ASTRA_RCL_RET_DESERIALIZE_FAILED;
            case rmw::ErrorCode::kUnsupported:
                return ASTRA_RCL_RET_UNSUPPORTED;
            case rmw::ErrorCode::kTimeout:
                return ASTRA_RCL_RET_TIMEOUT;
            case rmw::ErrorCode::kProtocolVersionMismatch:
            case rmw::ErrorCode::kBackendFailure:
                return ASTRA_RCL_RET_ERROR;
            }
            return ASTRA_RCL_RET_ERROR;
        }

        astra_rcl_ret_t SetError(astra_rcl_ret_t code, const std::string& message) noexcept
        {
            return SetErrorf(code, "%s", message.c_str());
        }

        astra_rcl_ret_t SetErrorf(astra_rcl_ret_t code, const char* format, ...) noexcept
        {
            // A fixed prefix plus vsnprintf: this runs from catch handlers, so it must not
            // allocate and must not throw.
            constexpr char kPrefix[] = "astra_rcl: ";
            constexpr std::size_t kPrefixLength = sizeof(kPrefix) - 1;
            char buffer[kErrorMessageCapacity];
            std::memcpy(buffer, kPrefix, kPrefixLength);
            va_list arguments;
            va_start(arguments, format);
            std::vsnprintf(buffer + kPrefixLength, sizeof(buffer) - kPrefixLength,
                           format == nullptr ? "(null)" : format, arguments);
            va_end(arguments);
            astra_rcutils_set_error_state("%s", buffer);
            return code;
        }

        astra_rcl_ret_t CaptureTypeSupport(const astra_rcl_message_type_support_t* description, const char* where,
                                           TypeSpec* out)
        {
            if (description == nullptr)
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "%s: the type support is null", where);
            }
            if (!astra_rcl_message_type_support_is_valid(description))
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                 "%s: the type support is unusable (needs a non-empty type_name, a schema_hash "
                                 "of exactly 32 lowercase hexadecimal characters and both callbacks)",
                                 where);
            }
            out->type_name = description->type_name;
            out->schema_hash = description->schema_hash;
            out->vtable = *description;
            return ASTRA_RCL_RET_OK;
        }

        astra_rcl_ret_t NormalizeTopicName(const char* topic_name, const char* where, std::string* out)
        {
            if (topic_name == nullptr)
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "%s: the topic name is null", where);
            }
            const std::size_t length = std::strlen(topic_name);
            if ((length == 0) || (std::strcmp(topic_name, "/") == 0))
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "%s: the topic name must not be empty", where);
            }
            if (length > kMaxTopicLength)
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "%s: the topic name is %zu bytes, the limit is %zu",
                                 where, length, kMaxTopicLength);
            }
            if (topic_name[length - 1] == '/')
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "%s: the topic name '%s' must not end with '/'", where,
                                 topic_name);
            }
            if (topic_name[0] == '/')
            {
                *out = topic_name;
            }
            else
            {
                out->assign("/");
                out->append(topic_name);
            }
            return ASTRA_RCL_RET_OK;
        }

        astra_rcl_ret_t ToRmwQos(const astra_rcl_qos_t* qos, const char* where, rmw::Qos* out)
        {
            if (qos == nullptr)
            {
                *out = rmw::Qos{};
                return ASTRA_RCL_RET_OK;
            }
            rmw::Qos converted;
            switch (qos->history)
            {
            case ASTRA_RCL_QOS_HISTORY_KEEP_LAST:
                converted.history = rmw::History::kKeepLast;
                break;
            case ASTRA_RCL_QOS_HISTORY_KEEP_ALL:
                converted.history = rmw::History::kKeepAll;
                break;
            default:
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "%s: unknown history value %d", where,
                                 static_cast<int>(qos->history));
            }
            switch (qos->reliability)
            {
            case ASTRA_RCL_QOS_RELIABILITY_RELIABLE:
                converted.reliability = rmw::Reliability::kReliable;
                break;
            case ASTRA_RCL_QOS_RELIABILITY_BEST_EFFORT:
                converted.reliability = rmw::Reliability::kBestEffort;
                break;
            default:
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "%s: unknown reliability value %d", where,
                                 static_cast<int>(qos->reliability));
            }
            switch (qos->durability)
            {
            case ASTRA_RCL_QOS_DURABILITY_VOLATILE:
                converted.durability = rmw::Durability::kVolatile;
                break;
            case ASTRA_RCL_QOS_DURABILITY_TRANSIENT_LOCAL:
                converted.durability = rmw::Durability::kTransientLocal;
                break;
            default:
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "%s: unknown durability value %d", where,
                                 static_cast<int>(qos->durability));
            }
            switch (qos->liveliness)
            {
            case ASTRA_RCL_QOS_LIVELINESS_AUTOMATIC:
                converted.liveliness = rmw::Liveliness::kAutomatic;
                break;
            case ASTRA_RCL_QOS_LIVELINESS_MANUAL_BY_TOPIC:
                converted.liveliness = rmw::Liveliness::kManualByTopic;
                break;
            default:
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "%s: unknown liveliness value %d", where,
                                 static_cast<int>(qos->liveliness));
            }
            converted.depth = qos->depth;
            converted.deadline_ns = qos->deadline_ns;
            converted.lifespan_ns = qos->lifespan_ns;
            converted.liveliness_lease_ns = qos->liveliness_lease_ns;

            std::string reason;
            if (!rmw::IsValid(converted, &reason))
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "%s: invalid qos: %s", where, reason.c_str());
            }
            *out = converted;
            return ASTRA_RCL_RET_OK;
        }

        astra_rcl_ret_t FromRmwResult(const rmw::Result& result, const char* where)
        {
            if (result.code == rmw::ErrorCode::kOk)
            {
                return ASTRA_RCL_RET_OK;
            }
            return SetErrorf(RmwCodeToRet(result.code), "%s: %s: %s", where, result.code_name(),
                             result.message.c_str());
        }

        astra_rcutils_allocator_t ToRcutilsAllocator(const astra_rcl_allocator_t& allocator) noexcept
        {
            astra_rcutils_allocator_t converted;
            converted.state = allocator.state;
            converted.allocate = allocator.allocate;
            converted.deallocate = allocator.deallocate;
            converted.reallocate = allocator.reallocate;
            converted.zero_allocate = allocator.zero_allocate;
            return converted;
        }

        astra_rcl_allocator_t ToRclAllocator(const astra_rcutils_allocator_t& allocator) noexcept
        {
            astra_rcl_allocator_t converted;
            converted.state = allocator.state;
            converted.allocate = allocator.allocate;
            converted.deallocate = allocator.deallocate;
            converted.reallocate = allocator.reallocate;
            converted.zero_allocate = allocator.zero_allocate;
            return converted;
        }

        void ForwardBackendLog(void* user_data, int severity, const char* message) noexcept
        {
            try
            {
                static const std::string kFallbackName = "unknown";
                const std::string& backend_name =
                    user_data != nullptr ? *static_cast<const std::string*>(user_data) : kFallbackName;
                if (message == nullptr)
                {
                    return;
                }
                // One logger per backend, so a host can raise or silence a single backend
                // without touching the rest of the process (docs/design/astra_rcl.md §4.5).
                const std::string logger_name = std::string("astra.rcl.rmw.") + backend_name;
                const char* const name = logger_name.c_str();
                const ::astra::logging::Severity level = severity >= 3
                    ? ::astra::logging::Severity::Error
                    : (severity == 2
                           ? ::astra::logging::Severity::Warn
                           : (severity == 1 ? ::astra::logging::Severity::Info : ::astra::logging::Severity::Debug));
                // A named stream keeps the canonical record format of astra_logging instead of
                // hand-building a LogRecord here.
                switch (level)
                {
                case ::astra::logging::Severity::Debug:
                    ALOG_NAMED(name, ::astra::logging::Severity::Debug) << message;
                    break;
                case ::astra::logging::Severity::Info:
                    ALOG_NAMED(name, ::astra::logging::Severity::Info) << message;
                    break;
                case ::astra::logging::Severity::Warn:
                    ALOG_NAMED(name, ::astra::logging::Severity::Warn) << message;
                    break;
                default:
                    ALOG_NAMED(name, ::astra::logging::Severity::Error) << message;
                    break;
                }
            }
            catch (...)
            {
                // The only channel of a backend is a log sink; a failure here would silence
                // the diagnostic for good, but it may never escape into the backend.
            }
        }

    } // namespace rcl
} // namespace astra