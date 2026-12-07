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
#ifndef ASTRA_TYPESUPPORT_DETAIL_AGGREGATE_MEMBERS_HPP_
#define ASTRA_TYPESUPPORT_DETAIL_AGGREGATE_MEMBERS_HPP_

#include <cstddef>
#include <tuple>
#include <type_traits>
#include <utility>

namespace astra
{
    namespace typesupport
    {
        namespace detail
        {
            /// Upper bound of the member counts this file can tie; see
            /// aggregate_member_count() for the diagnostic when it is exceeded.
            constexpr std::size_t kMaxAggregateMembers = 32;

            /// Value that converts to anything, used only inside unevaluated
            /// aggregate initialisations (never constructed, never called).
            ///
            /// Counting the members of an aggregate needs an expression that only
            /// compiles when the brace list has at most as many elements as the
            /// aggregate has members: T{probe, probe} compiles for a struct with two
            /// or more members and fails for one with fewer.
            struct AnyMember
            {
                template <typename T>
                operator T() const noexcept; // never defined, never called
            };

            template <typename T, typename Indices, typename = void>
            struct IsBraceInitializable : std::false_type
            {
            };

            template <typename T, std::size_t... Index>
            struct IsBraceInitializable<T, std::index_sequence<Index...>,
                                        std::void_t<decltype(T{((void) Index, AnyMember{})...})>> : std::true_type
            {
            };

            template <typename T, std::size_t Count>
            constexpr std::size_t aggregate_member_count_impl()
            {
                if constexpr (Count == 0)
                {
                    return 0;
                }
                else if constexpr (IsBraceInitializable<T, std::make_index_sequence<Count>>::value)
                {
                    return Count;
                }
                else
                {
                    return aggregate_member_count_impl<T, Count - 1>();
                }
            }

            /// Number of members of the aggregate @c T, counted at compile time.
            ///
            /// The generated IDL structs are plain aggregates without base classes, so
            /// "the largest brace initialisation that compiles" is the member count.
            template <typename T>
            constexpr std::size_t aggregate_member_count()
            {
                static_assert(std::is_aggregate<T>::value,
                              "TypeSupport<T> requires T to be an aggregate: the IDL generator emits plain "
                              "structs, and the codec reaches their members through aggregate initialisation");
                static_assert(!IsBraceInitializable<T, std::make_index_sequence<kMaxAggregateMembers + 1>>::value,
                              "TypeSupport<T>: T has more than kMaxAggregateMembers members; extend the table "
                              "in astra/typesupport/detail/aggregate_members.hpp");
                return aggregate_member_count_impl<T, kMaxAggregateMembers>();
            }

            /// Members of @p value as a tuple of references, one overload per arity.
            ///
            /// Structured bindings are the only C++17 way to name the members of an
            /// aggregate, and the number of names has to be written out, hence one
            /// overload per arity. std::forward_as_tuple keeps the members as
            /// references, so the visitor reads and writes the caller's object.
            template <typename T>
            std::tuple<> aggregate_members(T&&, std::integral_constant<std::size_t, 0>)
            {
                return std::tuple<>();
            }

#define ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(Arity, ...)                                                \
    template <typename T>                                                                              \
    auto aggregate_members(T&& value, std::integral_constant<std::size_t, Arity>)                      \
    {                                                                                                  \
        auto&& [__VA_ARGS__] = std::forward<T>(value);                                                 \
        return std::forward_as_tuple(__VA_ARGS__);                                                     \
    }

ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(1, m0)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(2, m0, m1)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(3, m0, m1, m2)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(4, m0, m1, m2, m3)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(5, m0, m1, m2, m3, m4)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(6, m0, m1, m2, m3, m4, m5)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(7, m0, m1, m2, m3, m4, m5, m6)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(8, m0, m1, m2, m3, m4, m5, m6, m7)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(9, m0, m1, m2, m3, m4, m5, m6, m7, m8)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(10, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(11, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(12, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(13, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(14, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(15, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(16, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(17, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(18, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(19, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(20, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(21, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(22, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(23, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(24, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22, m23)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(25, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22, m23, m24)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(26, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22, m23, m24, m25)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(27, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22, m23, m24, m25, m26)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(28, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22, m23, m24, m25, m26, m27)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(29, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22, m23, m24, m25, m26, m27, m28)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(30, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22, m23, m24, m25, m26, m27, m28, m29)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(31, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22, m23, m24, m25, m26, m27, m28, m29, m30)
ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS(32, m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22, m23, m24, m25, m26, m27, m28, m29, m30, m31)

#undef ASTRA_TYPESUPPORT_AGGREGATE_MEMBERS

            template <typename T, typename Visitor, std::size_t... Index>
            bool visit_aggregate_members_impl(T& value, Visitor& visitor, std::index_sequence<Index...>)
            {
                auto members = aggregate_members(value, std::integral_constant<std::size_t, sizeof...(Index)>{});
                (void) members;
                return (visitor(std::get<Index>(members), Index) && ...);
            }

            /// Calls @p visitor(member, index) for every member of @p value, in
            /// declaration order, stopping at the first false.
            template <typename T, typename Visitor>
            bool visit_aggregate_members(T& value, Visitor&& visitor)
            {
                constexpr std::size_t count = aggregate_member_count<std::remove_cv_t<T>>();
                return visit_aggregate_members_impl(
                    value, visitor, std::make_index_sequence<count>{});
            }

        } // namespace detail
    }     // namespace typesupport
} // namespace astra

#endif // ASTRA_TYPESUPPORT_DETAIL_AGGREGATE_MEMBERS_HPP_
