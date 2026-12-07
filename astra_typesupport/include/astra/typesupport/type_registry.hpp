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
#ifndef ASTRA_TYPESUPPORT_TYPE_REGISTRY_HPP_
#define ASTRA_TYPESUPPORT_TYPE_REGISTRY_HPP_

#include <map>
#include <shared_mutex>
#include <string>
#include <vector>

#include "astra/typesupport/type_support.hpp"

namespace astra
{
    namespace typesupport
    {

        /// Process wide map from type name to TypeSupportHandle.
        ///
        /// Generated code registers itself during static initialization
        /// (docs/design/astra_typesupport.md §3.4), the runtime looks types up by name
        /// afterwards. Construction has no dependencies at all, and the single
        /// instance is a function local static, so registration is safe no matter how
        /// many translation units exist or in which order they are initialized.
        ///
        /// Thread safety: register_type(), find(), has(), type_names() and clear() may
        /// all be called concurrently from any number of threads (a shared_mutex: the
        /// mutex is held shared for readers, exclusive for writers).
        class TypeRegistry
        {
        public:
            /// The process wide registry. Never null, constructed on first use.
            static TypeRegistry& instance();

            /// Register @p ts under its type_name().
            ///
            /// - Idempotent: registering a type that is already present with the same
            ///   schema hash returns true and keeps the first instance.
            /// - Conflict: the same name with a different schema hash returns false and
            ///   leaves the registry unchanged; @p error (when not null) then names the
            ///   type and both hashes.
            /// - Invalid input (null @p ts, null/empty type name, schema hash that
            ///   is_valid_schema_hash() rejects) returns false and writes @p error.
            ///
            /// On success @p error is left untouched (an empty registry error is not the
            /// same thing as "no error was reported on this call"); check the return
            /// value.
            bool register_type(TypeSupportPtr ts, std::string* error);

            /// The support registered for @p type_name, or null when the type is
            /// unknown. Never throws.
            TypeSupportPtr find(const std::string& type_name) const;

            /// True when @p type_name is registered.
            bool has(const std::string& type_name) const;

            /// Every registered type name, in lexicographical order.
            std::vector<std::string> type_names() const;

            /// Drop every registration. Registered TypeSupportHandle objects are released
            /// (unless someone else still holds them), so a cleared type can be
            /// registered again with a different schema hash.
            void clear();

            TypeRegistry(const TypeRegistry&) = delete;
            TypeRegistry& operator=(const TypeRegistry&) = delete;

        private:
            TypeRegistry();
            ~TypeRegistry();

            mutable std::shared_mutex mutex_;
            std::map<std::string, TypeSupportPtr> types_;
        };

        /// Register @p ts in TypeRegistry::instance(); the function generated code
        /// calls from its static initializer.
        ///
        /// Returns true on success. On failure it returns false and sets the calling
        /// thread's rcutils error state to the registry's diagnostic, so the failure is
        /// visible through both the return value and the error state.
        bool register_type_support(TypeSupportPtr ts);

    } // namespace typesupport
} // namespace astra

#endif // ASTRA_TYPESUPPORT_TYPE_REGISTRY_HPP_
