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
#ifndef ASTRA_PARAMETERS_PARAMETER_VALUE_HPP_
#define ASTRA_PARAMETERS_PARAMETER_VALUE_HPP_

/// The typed value of one parameter (`docs/design/astra_parameters.md` §3.2).
///
/// A ParameterValue holds exactly one of the eight supported types. Reading it
/// as another type throws ParameterTypeError; there is no implicit conversion,
/// so a declared type is never silently changed by a read or a write.

#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "astra/parameters/parameter_errors.hpp"

namespace astra
{
    namespace parameters
    {

        /// The type tag of a declared parameter.
        ///
        /// The enumerator order matches the storage order of ParameterValue (see the
        /// implementation comment there); the alias pairs are separate types on purpose:
        /// an array parameter never compares equal to a scalar one.
        enum class ParameterType
        {
            kBool,
            kInt64,
            kDouble,
            kString,
            kBoolArray,
            kInt64Array,
            kDoubleArray,
            kStringArray,
        };

        /// The canonical lower-case name of @p type ("bool", "int64", ..., "string_array").
        ///
        /// Total: an out-of-range value maps to "unknown", so the function never returns
        /// null. Used by every diagnostic and by to_string(ParameterValue).
        const char* to_string(ParameterType type) noexcept;

        /// One parameter value: bool, int64, double, string, or a vector of those.
        ///
        /// Construction is explicit, so a literal never silently selects the wrong
        /// alternative. Two convenience overloads exist: int (stored as int64) and
        /// const char* (stored as string). The template API below accepts exactly the
        /// eight types above, so declare_parameter("n", 42) does not compile -- write
        /// std::int64_t{42} instead.
        ///
        /// Thread safety: a value is immutable after construction; copies are
        /// independent. Every member is safe to call on a shared instance.
        class ParameterValue
        {
        public:
            using BoolArray = std::vector<bool>;
            using Int64Array = std::vector<std::int64_t>;
            using DoubleArray = std::vector<double>;
            using StringArray = std::vector<std::string>;

            /// A bool false. Exists so a map/optional of values can be default constructed.
            ParameterValue();

            explicit ParameterValue(bool value);
            explicit ParameterValue(std::int64_t value);
            /// Convenience for integer literals; stored as int64.
            explicit ParameterValue(int value);
            explicit ParameterValue(double value);
            explicit ParameterValue(std::string value);
            /// Convenience for string literals; stored as std::string.
            explicit ParameterValue(const char* value);
            explicit ParameterValue(BoolArray value);
            explicit ParameterValue(Int64Array value);
            explicit ParameterValue(DoubleArray value);
            explicit ParameterValue(StringArray value);

            /// The alternative this value holds.
            ParameterType type() const noexcept;

            /// Typed accessors. Each throws ParameterTypeError naming the actual type, the
            /// requested type and the accessor when this value holds another alternative.
            bool as_bool() const;
            std::int64_t as_int64() const;
            double as_double() const;
            const std::string& as_string() const;
            const BoolArray& as_bool_array() const;
            const Int64Array& as_int64_array() const;
            const DoubleArray& as_double_array() const;
            const StringArray& as_string_array() const;

            /// A canonical single-line rendering, independent of the declaring process:
            /// - bool: "true" / "false"
            /// - int64: decimal
            /// - double: the shortest decimal that parses back to the same value; integral
            ///   values have no fractional part ("30"), non-finite values render as
            ///   "nan", "inf" and "-inf"
            /// - string: its contents verbatim
            /// - arrays: "[e1, e2]"; string elements are double-quoted and backslash-escaped
            std::string to_string() const;

            /// Exact comparison: the same alternative and the same value.
            ///
            /// No tolerance is applied to doubles, so NaN never equals NaN; an int64 30
            /// never equals a double 30.0. This is the rule the parameter server uses to
            /// decide whether a set changes anything.
            bool operator==(const ParameterValue& other) const;
            bool operator!=(const ParameterValue& other) const { return !(*this == other); }

        private:
            template <typename T>
            const T& get(const char* accessor) const;

            // The alternative order is the ParameterType order (bool, int64, double,
            // string, bool_array, int64_array, double_array, string_array), which is what
            // makes type() a cast of the variant index.
            using Storage =
                std::variant<bool, std::int64_t, double, std::string, BoolArray, Int64Array, DoubleArray, StringArray>;
            Storage storage_;
        };

        namespace detail
        {

            template <typename T>
            struct IsParameterValueType : std::false_type
            {
            };

            template <>
            struct IsParameterValueType<bool> : std::true_type
            {
            };
            template <>
            struct IsParameterValueType<std::int64_t> : std::true_type
            {
            };
            template <>
            struct IsParameterValueType<double> : std::true_type
            {
            };
            template <>
            struct IsParameterValueType<std::string> : std::true_type
            {
            };
            template <>
            struct IsParameterValueType<std::vector<bool>> : std::true_type
            {
            };
            template <>
            struct IsParameterValueType<std::vector<std::int64_t>> : std::true_type
            {
            };
            template <>
            struct IsParameterValueType<std::vector<double>> : std::true_type
            {
            };
            template <>
            struct IsParameterValueType<std::vector<std::string>> : std::true_type
            {
            };

        } // namespace detail

        /// Maps a C++ parameter type to its ParameterType and its value conversions.
        ///
        /// Specialised for exactly the eight supported types; any other T fails to
        /// compile with the message below. declare_parameter<T>() and get_parameter<T>()
        /// are defined in terms of this trait, so the supported type set has one
        /// definition (`docs/design/astra_parameters.md` §3.2).
        template <typename T>
        struct ParameterValueType
        {
            static_assert(detail::IsParameterValueType<T>::value,
                          "unsupported parameter type: use bool, std::int64_t, double, std::string, "
                          "std::vector<bool>, std::vector<std::int64_t>, std::vector<double> or "
                          "std::vector<std::string>");
        };

        template <>
        struct ParameterValueType<bool>
        {
            static constexpr ParameterType type = ParameterType::kBool;
            static ParameterValue From(bool value) { return ParameterValue(value); }
            static bool To(const ParameterValue& value) { return value.as_bool(); }
        };

        template <>
        struct ParameterValueType<std::int64_t>
        {
            static constexpr ParameterType type = ParameterType::kInt64;
            static ParameterValue From(std::int64_t value) { return ParameterValue(value); }
            static std::int64_t To(const ParameterValue& value) { return value.as_int64(); }
        };

        template <>
        struct ParameterValueType<double>
        {
            static constexpr ParameterType type = ParameterType::kDouble;
            static ParameterValue From(double value) { return ParameterValue(value); }
            static double To(const ParameterValue& value) { return value.as_double(); }
        };

        template <>
        struct ParameterValueType<std::string>
        {
            static constexpr ParameterType type = ParameterType::kString;
            static ParameterValue From(std::string value) { return ParameterValue(std::move(value)); }
            static std::string To(const ParameterValue& value) { return value.as_string(); }
        };

        template <>
        struct ParameterValueType<std::vector<bool>>
        {
            static constexpr ParameterType type = ParameterType::kBoolArray;
            static ParameterValue From(std::vector<bool> value) { return ParameterValue(std::move(value)); }
            static std::vector<bool> To(const ParameterValue& value) { return value.as_bool_array(); }
        };

        template <>
        struct ParameterValueType<std::vector<std::int64_t>>
        {
            static constexpr ParameterType type = ParameterType::kInt64Array;
            static ParameterValue From(std::vector<std::int64_t> value) { return ParameterValue(std::move(value)); }
            static std::vector<std::int64_t> To(const ParameterValue& value) { return value.as_int64_array(); }
        };

        template <>
        struct ParameterValueType<std::vector<double>>
        {
            static constexpr ParameterType type = ParameterType::kDoubleArray;
            static ParameterValue From(std::vector<double> value) { return ParameterValue(std::move(value)); }
            static std::vector<double> To(const ParameterValue& value) { return value.as_double_array(); }
        };

        template <>
        struct ParameterValueType<std::vector<std::string>>
        {
            static constexpr ParameterType type = ParameterType::kStringArray;
            static ParameterValue From(std::vector<std::string> value) { return ParameterValue(std::move(value)); }
            static std::vector<std::string> To(const ParameterValue& value) { return value.as_string_array(); }
        };

    } // namespace parameters
} // namespace astra

#endif // ASTRA_PARAMETERS_PARAMETER_VALUE_HPP_
