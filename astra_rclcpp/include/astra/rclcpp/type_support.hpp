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
#ifndef ASTRA_RCLCPP_TYPE_SUPPORT_HPP_
#define ASTRA_RCLCPP_TYPE_SUPPORT_HPP_

/// How a message type finds its TypeSupport without this layer knowing the type
/// (`docs/design/astra_rclcpp.md` §3.9, §6.2).

#include <string>
#include <type_traits>
#include <typeinfo>

#include <google/protobuf/message.h>

#include "astra/rclcpp/exceptions.hpp"
#include "astra/typesupport/type_registry.hpp"
#include "astra/typesupport/type_support.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace detail
        {

            /// Detects the ADL hook generated code offers: astra_msg_type_support(T*).
            ///
            /// The call is deliberately unqualified and dependent, so it is resolved by
            /// argument dependent lookup at instantiation time: this layer never includes
            /// generated code and generated code never includes this layer.
            template <typename T, typename = void>
            struct HasAdlTypeSupport : std::false_type
            {
            };

            template <typename T>
            struct HasAdlTypeSupport<T, std::void_t<decltype(astra_msg_type_support(static_cast<T*>(nullptr)))>>
                : std::true_type
            {
            };

            /// Detects a generated Protobuf class (one with a static descriptor()).
            template <typename T, typename = void>
            struct HasStaticDescriptor : std::false_type
            {
            };

            template <typename T>
            struct HasStaticDescriptor<T, std::void_t<decltype(T::descriptor())>> : std::true_type
            {
            };

        } // namespace detail

        /// The TypeSupport of @p T.
        ///
        /// Resolution order (§3.9):
        ///  1. the ADL hook the generated code provides,
        ///       namespace &lt;proto package&gt; {
        ///         ::astra::typesupport::TypeSupportPtr astra_msg_type_support(T*);
        ///       }
        ///     found by an unqualified call, so the hook is the extension point and no
        ///     trait has to be specialized;
        ///  2. the process-wide astra::typesupport::TypeRegistry entry registered under
        ///     the Protobuf full name of T, which is what generated code does at static
        ///     initialization time. This is the path a message package takes when its
        ///     generated code predates the hook: the capability is discovered at run
        ///     time instead of being a compile-time requirement on astra_idl.
        ///
        /// Throws RCLError:
        ///  - ASTRA_RCL_RET_NOT_FOUND when neither source knows the type (the message
        ///    package's generated &lt;stem&gt;.astra.cc is usually not linked in), or when
        ///    the hook returned a null pointer;
        ///  - a compile error, not an exception, when T is neither a Protobuf message
        ///    with a descriptor nor covered by an ADL hook: no run time mechanism can
        ///    turn bytes into that type.
        template <typename T>
        typesupport::TypeSupportPtr type_support_of()
        {
            if constexpr (detail::HasAdlTypeSupport<T>::value)
            {
                typesupport::TypeSupportPtr type_support = astra_msg_type_support(static_cast<T*>(nullptr));
                if (!type_support)
                {
                    throw RCLError(ASTRA_RCL_RET_NOT_FOUND,
                                   std::string("type_support_of<") + typeid(T).name() +
                                       ">: the astra_msg_type_support() overload found by ADL returned null");
                }
                return type_support;
            }
            else if constexpr (detail::HasStaticDescriptor<T>::value)
            {
                const std::string full_name = T::descriptor()->full_name();
                typesupport::TypeSupportPtr type_support = typesupport::TypeRegistry::instance().find(full_name);
                if (!type_support)
                {
                    throw RCLError(ASTRA_RCL_RET_NOT_FOUND,
                                   "type_support_of: no TypeSupport for message type '" + full_name +
                                       "': no astra_msg_type_support() overload was found by argument dependent "
                                       "lookup and the TypeRegistry has no entry for that name (link the "
                                       "generated <stem>.astra.cc of the message package, which "
                                       "astra_generate_messages() adds to the target)");
                }
                return type_support;
            }
            else
            {
                static_assert(detail::HasStaticDescriptor<T>::value,
                              "type_support_of<T>: T is neither a generated Protobuf message (no static "
                              "descriptor()) nor covered by an ADL overload of astra_msg_type_support(T*); "
                              "astra_rclcpp cannot serialize such a type");
            }
        }

        /// The TypeSupport an entity uses: @p type_support when the caller supplied
        /// one (a decorated wrapper, a host owned instance), otherwise what
        /// type_support_of<T>() resolves.
        template <typename T>
        typesupport::TypeSupportPtr resolve_type_support(const typesupport::TypeSupportPtr& type_support)
        {
            return type_support ? type_support : type_support_of<T>();
        }

    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_TYPE_SUPPORT_HPP_
