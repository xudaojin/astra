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
#include "astra/rmw_cyclonedds/detail/endpoint_identity.hpp"

#include <cstddef>
#include <string>

#include <dds/dds.h>

#include "astra/rmw_cyclonedds/detail/dds_error.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {
            namespace
            {

                constexpr char kWhereEncode[] = "EncodeEndpointIdentity";
                constexpr char kWhereQos[] = "dds_qset_userdata";

                std::string TypeSegment(const std::string& type_name)
                {
                    return std::string(kEndpointIdentityPrefix) + kEndpointTypeField + kEndpointFieldAssignment +
                           type_name;
                }

                std::string SchemaSegment(const std::string& schema_hash)
                {
                    return std::string(1, kEndpointFieldSeparator) + kEndpointSchemaField +
                           kEndpointFieldAssignment + schema_hash;
                }

            } // namespace

            std::string EncodeEndpointIdentity(const std::string& type_name, const std::string& schema_hash,
                                               bool* truncated)
            {
                if (truncated != nullptr)
                {
                    *truncated = false;
                }
                std::string encoded = TypeSegment(type_name);
                if (!schema_hash.empty())
                {
                    const std::string schema = SchemaSegment(schema_hash);
                    if (encoded.size() + schema.size() <= kMaxEndpointIdentityLength)
                    {
                        encoded.append(schema);
                        return encoded;
                    }
                    // The schema is dropped as a whole: a truncated hash would name a schema
                    // that does not exist, while a missing one is honestly missing.
                    if (truncated != nullptr)
                    {
                        *truncated = true;
                    }
                }
                if (encoded.size() <= kMaxEndpointIdentityLength)
                {
                    return encoded;
                }
                // Cut inside the type name, never inside the prefix: the result stays decodable
                // and still names a type, just not the whole one.
                encoded.resize(kMaxEndpointIdentityLength);
                if (truncated != nullptr)
                {
                    *truncated = true;
                }
                return encoded;
            }

            bool DecodeEndpointIdentity(const char* text, std::size_t size, std::string* type_name,
                                        std::string* schema_hash)
            {
                if (type_name != nullptr)
                {
                    type_name->clear();
                }
                if (schema_hash != nullptr)
                {
                    schema_hash->clear();
                }
                if (text == nullptr || size == 0)
                {
                    return false;
                }

                const std::string payload(text, size);
                const std::string prefix(kEndpointIdentityPrefix);
                if (payload.size() < prefix.size() || payload.compare(0, prefix.size(), prefix) != 0)
                {
                    return false;
                }

                std::size_t index = prefix.size();
                while (index <= payload.size())
                {
                    const std::size_t end = payload.find(kEndpointFieldSeparator, index);
                    const std::string field =
                        end == std::string::npos ? payload.substr(index) : payload.substr(index, end - index);
                    const std::size_t assignment = field.find(kEndpointFieldAssignment);
                    if (assignment != std::string::npos)
                    {
                        const std::string key = field.substr(0, assignment);
                        const std::string value = field.substr(assignment + 1);
                        if (key == kEndpointTypeField && type_name != nullptr)
                        {
                            *type_name = value;
                        }
                        else if (key == kEndpointSchemaField && schema_hash != nullptr)
                        {
                            *schema_hash = value;
                        }
                    }
                    if (end == std::string::npos)
                    {
                        break;
                    }
                    index = end + 1;
                }
                return true;
            }

            Result ApplyEndpointIdentity(dds_qos_t* qos, const std::string& type_name, const std::string& schema_hash,
                                         bool* truncated)
            {
                if (qos == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, kWhereQos, "the QoS must not be null");
                }
                if (type_name.empty())
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, kWhereQos,
                                        "the business type name must not be empty");
                }
                const std::string encoded = EncodeEndpointIdentity(type_name, schema_hash, truncated);
                // void on purpose: dds_qset_userdata() has no failure mode for a well formed qos.
                dds_qset_userdata(qos, encoded.data(), encoded.size());
                return Result::Ok();
            }

            bool DecodeEndpointIdentityOfQos(const dds_qos_t* qos, std::string* type_name, std::string* schema_hash)
            {
                if (type_name != nullptr)
                {
                    type_name->clear();
                }
                if (schema_hash != nullptr)
                {
                    schema_hash->clear();
                }
                if (qos == nullptr)
                {
                    return false;
                }
                void* value = nullptr;
                std::size_t size = 0;
                if (!dds_qget_userdata(qos, &value, &size) || value == nullptr || size == 0)
                {
                    if (value != nullptr)
                    {
                        dds_free(value);
                    }
                    return false;
                }
                const bool decoded =
                    DecodeEndpointIdentity(static_cast<const char*>(value), size, type_name, schema_hash);
                dds_free(value);
                return decoded;
            }

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra
