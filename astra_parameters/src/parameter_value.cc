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
#include "astra/parameters/parameter_value.hpp"

#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>

namespace astra
{
    namespace parameters
    {
        namespace
        {

            /// Quote one array element so that commas, spaces and escapes stay visible.
            std::string Quote(const std::string& text)
            {
                std::string out = "\"";
                for (const char character : text)
                {
                    switch (character)
                    {
                    case '\\':
                        out += "\\\\";
                        break;
                    case '"':
                        out += "\\\"";
                        break;
                    case '\n':
                        out += "\\n";
                        break;
                    case '\t':
                        out += "\\t";
                        break;
                    case '\r':
                        out += "\\r";
                        break;
                    default:
                        out += character;
                        break;
                    }
                }
                out += '"';
                return out;
            }

            /// The shortest decimal text that parses back to @p value.
            ///
            /// A fixed 6-digit rendering loses information and 17 digits is unreadable, so
            /// the precision is raised until the parse round-trips. Integral values are
            /// rendered without a fractional part so a double 30.0 reads as "30".
            std::string FormatDouble(double value)
            {
                if (std::isnan(value))
                {
                    return "nan";
                }
                if (std::isinf(value))
                {
                    return value < 0.0 ? "-inf" : "inf";
                }
                // Guard the int64 cast: converting a double outside its range is undefined.
                if (std::fabs(value) <= 9.0e15 && value == std::trunc(value))
                {
                    std::ostringstream out;
                    out << std::fixed << std::setprecision(0) << value;
                    return out.str();
                }
                for (int precision = 1; precision <= std::numeric_limits<double>::max_digits10; ++precision)
                {
                    std::ostringstream out;
                    out << std::setprecision(precision) << value;
                    const std::string text = out.str();
                    if (std::strtod(text.c_str(), nullptr) == value)
                    {
                        return text;
                    }
                }
                std::ostringstream out;
                out << std::setprecision(std::numeric_limits<double>::max_digits10) << value;
                return out.str();
            }

            template <typename Element, typename Format>
            std::string FormatArray(const std::vector<Element>& values, Format format)
            {
                std::string out = "[";
                for (std::size_t index = 0; index < values.size(); ++index)
                {
                    if (index != 0)
                    {
                        out += ", ";
                    }
                    out += format(values[index]);
                }
                out += "]";
                return out;
            }

        } // namespace

        const char* to_string(ParameterType type) noexcept
        {
            switch (type)
            {
            case ParameterType::kBool:
                return "bool";
            case ParameterType::kInt64:
                return "int64";
            case ParameterType::kDouble:
                return "double";
            case ParameterType::kString:
                return "string";
            case ParameterType::kBoolArray:
                return "bool_array";
            case ParameterType::kInt64Array:
                return "int64_array";
            case ParameterType::kDoubleArray:
                return "double_array";
            case ParameterType::kStringArray:
                return "string_array";
            }
            return "unknown";
        }

        ParameterValue::ParameterValue() : storage_(false) {}

        ParameterValue::ParameterValue(bool value) : storage_(value) {}

        ParameterValue::ParameterValue(std::int64_t value) : storage_(value) {}

        ParameterValue::ParameterValue(int value) : storage_(static_cast<std::int64_t>(value)) {}

        ParameterValue::ParameterValue(double value) : storage_(value) {}

        ParameterValue::ParameterValue(std::string value) : storage_(std::move(value)) {}

        ParameterValue::ParameterValue(const char* value) : storage_(std::string(value == nullptr ? "" : value)) {}

        ParameterValue::ParameterValue(BoolArray value) : storage_(std::move(value)) {}

        ParameterValue::ParameterValue(Int64Array value) : storage_(std::move(value)) {}

        ParameterValue::ParameterValue(DoubleArray value) : storage_(std::move(value)) {}

        ParameterValue::ParameterValue(StringArray value) : storage_(std::move(value)) {}

        ParameterType ParameterValue::type() const noexcept { return static_cast<ParameterType>(storage_.index()); }

        template <typename T>
        const T& ParameterValue::get(const char* accessor) const
        {
            const T* found = std::get_if<T>(&storage_);
            if (found == nullptr)
            {
                throw ParameterTypeError(std::string("parameter value is ") + astra::parameters::to_string(type()) +
                                         "; " + accessor + "() requires " +
                                         astra::parameters::to_string(ParameterValueType<T>::type));
            }
            return *found;
        }

        bool ParameterValue::as_bool() const { return get<bool>("as_bool"); }

        std::int64_t ParameterValue::as_int64() const { return get<std::int64_t>("as_int64"); }

        double ParameterValue::as_double() const { return get<double>("as_double"); }

        const std::string& ParameterValue::as_string() const { return get<std::string>("as_string"); }

        const ParameterValue::BoolArray& ParameterValue::as_bool_array() const
        {
            return get<BoolArray>("as_bool_array");
        }

        const ParameterValue::Int64Array& ParameterValue::as_int64_array() const
        {
            return get<Int64Array>("as_int64_array");
        }

        const ParameterValue::DoubleArray& ParameterValue::as_double_array() const
        {
            return get<DoubleArray>("as_double_array");
        }

        const ParameterValue::StringArray& ParameterValue::as_string_array() const
        {
            return get<StringArray>("as_string_array");
        }

        std::string ParameterValue::to_string() const
        {
            switch (type())
            {
            case ParameterType::kBool:
                return as_bool() ? "true" : "false";
            case ParameterType::kInt64:
                return std::to_string(as_int64());
            case ParameterType::kDouble:
                return FormatDouble(as_double());
            case ParameterType::kString:
                return as_string();
            case ParameterType::kBoolArray:
                return FormatArray(as_bool_array(), [](bool value) { return std::string(value ? "true" : "false"); });
            case ParameterType::kInt64Array:
                return FormatArray(as_int64_array(), [](std::int64_t value) { return std::to_string(value); });
            case ParameterType::kDoubleArray:
                return FormatArray(as_double_array(), [](double value) { return FormatDouble(value); });
            case ParameterType::kStringArray:
                return FormatArray(as_string_array(), [](const std::string& value) { return Quote(value); });
            }
            return std::string();
        }

        bool ParameterValue::operator==(const ParameterValue& other) const
        {
            if (type() != other.type())
            {
                return false;
            }
            return storage_ == other.storage_;
        }

    } // namespace parameters
} // namespace astra
