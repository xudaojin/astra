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
#include "astra/typesupport/type_registry.hpp"

#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "astra/rcutils/error_handling.hpp"

namespace astra
{
    namespace typesupport
    {

        namespace
        {

            constexpr const char* kRegistryPrefix = "astra_typesupport: register_type: ";

            void set_error(std::string* error, std::string message)
            {
                if (error != nullptr)
                {
                    *error = std::move(message);
                }
            }

            const char* or_null_marker(const char* value) { return (value != nullptr) ? value : "<null>"; }

        } // namespace

        TypeRegistry::TypeRegistry() = default;

        TypeRegistry::~TypeRegistry() = default;

        TypeRegistry& TypeRegistry::instance()
        {
            // Function local static: constructed on first use (possibly while another
            // translation unit is still initializing, which is exactly what generated
            // registration does), never depends on another static, and thread safe since
            // C++11.
            static TypeRegistry registry;
            return registry;
        }

        bool TypeRegistry::register_type(TypeSupportPtr ts, std::string* error)
        {
            if (ts == nullptr)
            {
                set_error(error, std::string(kRegistryPrefix) + "type support is null");
                return false;
            }
            const char* name = ts->type_name();
            if (name == nullptr || name[0] == '\0')
            {
                set_error(error, std::string(kRegistryPrefix) + "type name is null or empty");
                return false;
            }
            const char* hash = ts->schema_hash();
            if (!is_valid_schema_hash(hash))
            {
                set_error(error,
                          std::string(kRegistryPrefix) + "type '" + name + "' has schema hash '" +
                              or_null_marker(hash) + "', which is not 32 lowercase hex characters");
                return false;
            }

            std::unique_lock<std::shared_mutex> lock(mutex_);
            const auto existing = types_.find(name);
            if (existing != types_.end())
            {
                const char* registered_hash = existing->second->schema_hash();
                if (registered_hash != nullptr && std::strcmp(registered_hash, hash) == 0)
                {
                    return true; // Idempotent: the first registration wins.
                }
                set_error(error,
                          std::string(kRegistryPrefix) + "schema hash conflict for type '" + name + "': registered '" +
                              or_null_marker(registered_hash) + "', got '" + hash + "'");
                return false;
            }
            types_.emplace(name, std::move(ts));
            return true;
        }

        TypeSupportPtr TypeRegistry::find(const std::string& type_name) const
        {
            std::shared_lock<std::shared_mutex> lock(mutex_);
            const auto entry = types_.find(type_name);
            return (entry == types_.end()) ? nullptr : entry->second;
        }

        bool TypeRegistry::has(const std::string& type_name) const
        {
            std::shared_lock<std::shared_mutex> lock(mutex_);
            return types_.find(type_name) != types_.end();
        }

        std::vector<std::string> TypeRegistry::type_names() const
        {
            std::shared_lock<std::shared_mutex> lock(mutex_);
            std::vector<std::string> names;
            names.reserve(types_.size());
            for (const auto& entry : types_)
            {
                names.push_back(entry.first);
            }
            return names;
        }

        void TypeRegistry::clear()
        {
            std::unique_lock<std::shared_mutex> lock(mutex_);
            types_.clear();
        }

        bool register_type_support(TypeSupportPtr ts)
        {
            std::string error;
            if (TypeRegistry::instance().register_type(std::move(ts), &error))
            {
                return true;
            }
            ASTRA_RCUTILS_SET_ERROR("%s", error.c_str());
            return false;
        }

    } // namespace typesupport
} // namespace astra
