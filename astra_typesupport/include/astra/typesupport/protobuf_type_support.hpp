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
#ifndef ASTRA_TYPESUPPORT_PROTOBUF_TYPE_SUPPORT_HPP_
#define ASTRA_TYPESUPPORT_PROTOBUF_TYPE_SUPPORT_HPP_

#include <google/protobuf/message.h>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "astra/rcutils/error_handling.hpp"
#include "astra/typesupport/type_support.hpp"

namespace astra
{
    namespace typesupport
    {

        /// TypeSupport for one generated protobuf message.
        ///
        /// Header only so that astra_idl generated code only has to instantiate the
        /// template; the module itself never needs to know the message types. The two
        /// strings passed to the constructor become the type identity this instance
        /// reports, and the pointers returned by type_name()/schema_hash() stay valid
        /// for the lifetime of the instance.
        ///
        /// The message type must be usable as a google::protobuf::Message (that is what
        /// the static_assert below enforces); everything is done through the base class
        /// interface, so the template never depends on generated member functions.
        template <typename MessageT>
        class ProtobufTypeSupport final : public TypeSupport
        {
        public:
            static_assert(std::is_base_of_v<::google::protobuf::Message, MessageT>,
                          "ProtobufTypeSupport<MessageT>: MessageT must derive from "
                          "google::protobuf::Message so that it can be serialized, parsed "
                          "and destroyed through the type erased interface");

            /// @param type_name fully qualified protobuf name, e.g. "astra.msg.v1.VehicleState"
            /// @param schema_hash 32 lowercase hex characters (docs/02-wire-protocol.md §5);
            ///        the constructor does not validate it, register_type() does, so an
            ///        invalid hash fails at registration time with a readable message.
            ProtobufTypeSupport(std::string type_name, std::string schema_hash) :
                type_name_(std::move(type_name)), schema_hash_(std::move(schema_hash))
            {
            }

            // The override below hides the base class overload of the same name; keep the
            // vector convenience overload reachable for callers that hold the concrete
            // template type.
            using TypeSupport::deserialize;

            const char* type_name() const override { return type_name_.c_str(); }

            const char* schema_hash() const override { return schema_hash_.c_str(); }

            bool serialize(const void* message, std::vector<std::uint8_t>& buffer) const override
            {
                if (message == nullptr)
                {
                    ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: serialize: message is null", type_name_.c_str());
                    buffer.clear();
                    return false;
                }
                const auto* typed = static_cast<const MessageT*>(message);
                const std::size_t size = typed->ByteSizeLong();
                if (size > static_cast<std::size_t>(std::numeric_limits<int>::max()))
                {
                    ASTRA_RCUTILS_SET_ERROR(
                        "astra_typesupport: %s: serialize: %zu serialized bytes exceed the protobuf limit of "
                        "INT_MAX",
                        type_name_.c_str(), size);
                    buffer.clear();
                    return false;
                }
                if (size == 0)
                {
                    // An empty message needs no target at all; this keeps the empty case off
                    // protobuf's "target must be a writable buffer" path entirely.
                    buffer.clear();
                    if (!typed->IsInitialized())
                    {
                        ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: serialize: message has unset required fields",
                                                type_name_.c_str());
                        return false;
                    }
                    return true;
                }
                buffer.resize(size);
                if (!typed->SerializeToArray(buffer.data(), static_cast<int>(size)))
                {
                    ASTRA_RCUTILS_SET_ERROR(
                        "astra_typesupport: %s: serialize: SerializeToArray failed for a %zu byte message",
                        type_name_.c_str(), size);
                    buffer.clear();
                    return false;
                }
                if (static_cast<std::size_t>(typed->GetCachedSize()) != size)
                {
                    // ByteSizeLong() sized the buffer, so SerializeToArray() must have written
                    // exactly that many bytes; anything else is a protobuf/internal error.
                    ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: serialize: wrote %d bytes, expected %zu",
                                            type_name_.c_str(), typed->GetCachedSize(), size);
                    buffer.clear();
                    return false;
                }
                return true;
            }

            bool deserialize(const std::uint8_t* data, std::size_t size, void* message) const override
            {
                if (message == nullptr)
                {
                    ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: deserialize: message is null", type_name_.c_str());
                    return false;
                }
                if (data == nullptr && size != 0)
                {
                    ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: deserialize: data is null but size is %zu",
                                            type_name_.c_str(), size);
                    return false;
                }
                if (size > static_cast<std::size_t>(std::numeric_limits<int>::max()))
                {
                    ASTRA_RCUTILS_SET_ERROR(
                        "astra_typesupport: %s: deserialize: %zu bytes exceed the protobuf limit of INT_MAX",
                        type_name_.c_str(), size);
                    return false;
                }
                // protobuf requires a valid pointer even for an empty input; the pointer is
                // never dereferenced when size is 0.
                static constexpr std::uint8_t kNoInput = 0;
                const void* source = (size == 0) ? static_cast<const void*>(&kNoInput) : static_cast<const void*>(data);
                auto* typed = static_cast<MessageT*>(message);
                try
                {
                    if (!typed->ParseFromArray(source, static_cast<int>(size)))
                    {
                        ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: deserialize: ParseFromArray rejected %zu bytes",
                                                type_name_.c_str(), size);
                        return false;
                    }
                }
                catch (const std::exception& exception)
                {
                    ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: deserialize: %s", type_name_.c_str(),
                                            exception.what());
                    return false;
                }
                catch (...)
                {
                    ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: deserialize: parser threw an unknown exception",
                                            type_name_.c_str());
                    return false;
                }
                return true;
            }

            std::unique_ptr<void, MessageDeleter> create_message() const override
            {
                MessageT* raw = nullptr;
                try
                {
                    raw = new (std::nothrow) MessageT();
                }
                catch (const std::exception& exception)
                {
                    ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: create_message: %s", type_name_.c_str(),
                                            exception.what());
                    return std::unique_ptr<void, MessageDeleter>(nullptr, MessageDeleter());
                }
                if (raw == nullptr)
                {
                    ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: create_message: out of memory", type_name_.c_str());
                    return std::unique_ptr<void, MessageDeleter>(nullptr, MessageDeleter());
                }
                // Erase the type through the protobuf base, which is what MessageDeleter
                // deletes: the void* then addresses the Message subobject of the message.
                void* erased = static_cast<::google::protobuf::Message*>(raw);
                return std::unique_ptr<void, MessageDeleter>(erased, MessageDeleter());
            }

        private:
            std::string type_name_;
            std::string schema_hash_;
        };

    } // namespace typesupport
} // namespace astra

#endif // ASTRA_TYPESUPPORT_PROTOBUF_TYPE_SUPPORT_HPP_
