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

/// How a message type finds its TypeSupportHandle without this layer knowing the type
/// (`docs/design/astra_rclcpp.md` §3.9, §6.2).
///
/// Two sources, resolved in this order: the ADL hook a message package may offer
/// (astra_msg_type_support(T*)), and the TypeSupportOps table of a generated IDL type
/// (astra_idl). The second one is the only source that shipped since S6 (docs/03-decisions.md
/// D22 retired protobuf), and it is why this header includes
/// astra/typesupport/idl_type_support_bridge.hpp instead of the IDL codec: the codec is a
/// class template that only exists where it is instantiated, so it lives in the generated
/// translation unit of the type and this layer only ever sees the ops table -- plus the
/// TypeSupportHandle it produces -- without taking the codec as a dependency
/// (docs/design/astra_typesupport.md "IDL -> TypeSupportPtr", docs/03-decisions.md D23).

#include <string>
#include <type_traits>
#include <typeinfo>

#include "astra/rclcpp/exceptions.hpp"
#include "astra/typesupport/idl_type_support_bridge.hpp"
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

            /// Detects the bridge hook every IDL generated header declares:
            /// astra_idl_type_support_ops(const T*).
            ///
            /// Unqualified and dependent for the same reason as HasAdlTypeSupport: the hook
            /// lives in the namespace of the generated type, so ADL finds it without this
            /// layer including a generated header. The hook returns the type's
            /// astra::typesupport::IdlTypeSupportOps table, which is dependency free and
            /// therefore does not drag the XCDR1 codec into this translation unit.
            template <typename T, typename = void>
            struct HasIdlTypeSupportOps : std::false_type
            {
            };

            template <typename T>
            struct HasIdlTypeSupportOps<
                T, std::void_t<decltype(astra_idl_type_support_ops(static_cast<const T*>(nullptr)))>>
                : std::true_type
            {
            };

        } // namespace detail

        /// The TypeSupportHandle of @p T.
        ///
        /// Resolution order (§3.9):
        ///  1. the ADL hook a message package may provide,
        ///       namespace &lt;message package&gt; {
        ///         ::astra::typesupport::TypeSupportPtr astra_msg_type_support(T*);
        ///       }
        ///     found by an unqualified call, so the hook is the extension point and no
        ///     trait has to be specialized;
        ///  2. the astra_idl_type_support_ops() hook of an IDL generated type
        ///     (astra_idl_type_support_ops(const T*), declared by the generated header).
        ///     This is the path every generated type of this stack takes: the table it
        ///     returns is wrapped in an astra::typesupport::TypeSupportHandle whose
        ///     type_name/schema_hash/serialize/deserialize run the type's XCDR1 codec, so
        ///     Publisher&lt;T&gt;/Subscription&lt;T&gt; work for it. One adapter per type is built
        ///     on first use and shared, so two calls return the same object.
        ///
        /// Throws RCLError:
        ///  - ASTRA_RCL_RET_NOT_FOUND when neither source knows the type, when the ADL hook
        ///    returned a null pointer, or when an IDL table was refused (incomplete table,
        ///    or a schema hash that is not 32 lowercase hexadecimal characters -- the
        ///    rcutils error state carries the details);
        ///  - a compile error, not an exception, when T is neither: no run time mechanism
        ///    can turn bytes into that type.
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
            else if constexpr (detail::HasIdlTypeSupportOps<T>::value)
            {
                // One adapter per type: both pointers below are to static storage, so the
                // TypeSupportPtr can be too and two calls answer the same object.
                const typesupport::IdlTypeSupportOps* ops = astra_idl_type_support_ops(static_cast<const T*>(nullptr));
                static const typesupport::TypeSupportPtr type_support = typesupport::make_idl_type_support(*ops);
                if (!type_support)
                {
                    throw RCLError(ASTRA_RCL_RET_NOT_FOUND,
                                   std::string("type_support_of<") + typeid(T).name() +
                                       ">: the IDL TypeSupportOps table of '" +
                                       (ops->type_name != nullptr ? ops->type_name() : "?") +
                                       "' was refused (see the rcutils error state): an IDL type needs the "
                                       "generated <stem>_type_support.cc, whose table carries the codec and the "
                                       "schema hash");
                }
                return type_support;
            }
            else
            {
                static_assert(detail::HasIdlTypeSupportOps<T>::value,
                              "type_support_of<T>: T is neither a generated IDL type (no "
                              "astra_idl_type_support_ops() hook -- link the generated <stem>_type_support.cc) "
                              "nor a type covered by an ADL overload of astra_msg_type_support(T*); "
                              "astra_rclcpp cannot serialize such a type");
            }
        }

        /// The TypeSupportHandle an entity uses: @p type_support when the caller supplied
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
