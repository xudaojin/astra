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
// The value type of astra_parameters: construction, typed access, equality and
// the canonical rendering (docs/design/astra_parameters.md §7.1).

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "astra/parameters/parameter_value.hpp"

namespace
{

    using astra::parameters::ParameterType;
    using astra::parameters::ParameterTypeError;
    using astra::parameters::ParameterValue;
    using astra::parameters::ParameterValueType;
    using astra::parameters::to_string;

    TEST(ParameterValue, TypeMatchesConstructor)
    {
        EXPECT_EQ(ParameterValue().type(), ParameterType::kBool);
        EXPECT_EQ(ParameterValue(true).type(), ParameterType::kBool);
        EXPECT_EQ(ParameterValue(std::int64_t{7}).type(), ParameterType::kInt64);
        EXPECT_EQ(ParameterValue(7).type(), ParameterType::kInt64);
        EXPECT_EQ(ParameterValue(7.5).type(), ParameterType::kDouble);
        EXPECT_EQ(ParameterValue(std::string("text")).type(), ParameterType::kString);
        EXPECT_EQ(ParameterValue("text").type(), ParameterType::kString);
        EXPECT_EQ(ParameterValue(std::vector<bool>{true}).type(), ParameterType::kBoolArray);
        EXPECT_EQ(ParameterValue(std::vector<std::int64_t>{1}).type(), ParameterType::kInt64Array);
        EXPECT_EQ(ParameterValue(std::vector<double>{1.5}).type(), ParameterType::kDoubleArray);
        EXPECT_EQ(ParameterValue(std::vector<std::string>{"a"}).type(), ParameterType::kStringArray);
    }

    TEST(ParameterValue, AccessorsReturnTheStoredValue)
    {
        EXPECT_TRUE(ParameterValue(true).as_bool());
        EXPECT_EQ(ParameterValue(std::int64_t{-9}).as_int64(), -9);
        EXPECT_DOUBLE_EQ(ParameterValue(2.25).as_double(), 2.25);
        EXPECT_EQ(ParameterValue("a b").as_string(), "a b");

        const std::vector<bool> booleans{true, false};
        EXPECT_EQ(ParameterValue(booleans).as_bool_array(), booleans);
        const std::vector<std::int64_t> integers{1, -2};
        EXPECT_EQ(ParameterValue(integers).as_int64_array(), integers);
        const std::vector<double> doubles{0.5, 2.0};
        EXPECT_EQ(ParameterValue(doubles).as_double_array(), doubles);
        const std::vector<std::string> strings{"a b", "c"};
        EXPECT_EQ(ParameterValue(strings).as_string_array(), strings);
    }

    TEST(ParameterValue, WrongAccessorThrowsWithBothTypes)
    {
        const ParameterValue value(3.5);
        try
        {
            (void)value.as_int64();
            FAIL() << "as_int64() must reject a double value";
        }
        catch (const ParameterTypeError& failure)
        {
            const std::string message = failure.what();
            EXPECT_NE(message.find("double"), std::string::npos);
            EXPECT_NE(message.find("int64"), std::string::npos);
            EXPECT_NE(message.find("as_int64"), std::string::npos);
        }
        EXPECT_THROW((void)value.as_string(), ParameterTypeError);
        EXPECT_THROW((void)value.as_bool_array(), ParameterTypeError);
    }

    TEST(ParameterValue, EqualityIsExactAndKeepsTheType)
    {
        EXPECT_EQ(ParameterValue(std::int64_t{30}), ParameterValue(std::int64_t{30}));
        EXPECT_NE(ParameterValue(std::int64_t{30}), ParameterValue(std::int64_t{31}));
        EXPECT_NE(ParameterValue(std::int64_t{30}), ParameterValue(30.0));
        EXPECT_NE(ParameterValue(std::vector<bool>{true}), ParameterValue(true));
        EXPECT_EQ(ParameterValue(std::vector<std::string>{"a b"}), ParameterValue(std::vector<std::string>{"a b"}));
        EXPECT_NE(ParameterValue(std::vector<std::string>{"a", "b"}), ParameterValue(std::vector<std::string>{"a b"}));

        // By contract there is no tolerance: NaN is not equal to itself.
        const double nan = std::nan("");
        EXPECT_NE(ParameterValue(nan), ParameterValue(nan));
    }

    TEST(ParameterValue, ToStringRendersEveryType)
    {
        EXPECT_EQ(ParameterValue(true).to_string(), "true");
        EXPECT_EQ(ParameterValue(std::int64_t{-42}).to_string(), "-42");
        EXPECT_EQ(ParameterValue(30.0).to_string(), "30");
        EXPECT_EQ(ParameterValue(3.5).to_string(), "3.5");
        EXPECT_EQ(ParameterValue(0.25).to_string(), "0.25");
        EXPECT_EQ(ParameterValue(1.0e-7).to_string(), "1e-07");
        EXPECT_EQ(ParameterValue(std::string("hello world")).to_string(), "hello world");

        EXPECT_EQ(ParameterValue(std::vector<bool>{true, false}).to_string(), "[true, false]");
        EXPECT_EQ(ParameterValue(std::vector<std::int64_t>{1, -2}).to_string(), "[1, -2]");
        EXPECT_EQ(ParameterValue(std::vector<double>{0.5, 2.0}).to_string(), "[0.5, 2]");
        EXPECT_EQ(ParameterValue(std::vector<std::string>{"a b", "c\"d"}).to_string(), "[\"a b\", \"c\\\"d\"]");

        EXPECT_EQ(ParameterValue(std::nan("")).to_string(), "nan");
        EXPECT_EQ(ParameterValue(std::string("line\nbreak")).to_string(), "line\nbreak");
    }

    TEST(ParameterValue, TypeNamesAreTotal)
    {
        EXPECT_STREQ(to_string(ParameterType::kBool), "bool");
        EXPECT_STREQ(to_string(ParameterType::kInt64), "int64");
        EXPECT_STREQ(to_string(ParameterType::kDouble), "double");
        EXPECT_STREQ(to_string(ParameterType::kString), "string");
        EXPECT_STREQ(to_string(ParameterType::kBoolArray), "bool_array");
        EXPECT_STREQ(to_string(ParameterType::kInt64Array), "int64_array");
        EXPECT_STREQ(to_string(ParameterType::kDoubleArray), "double_array");
        EXPECT_STREQ(to_string(ParameterType::kStringArray), "string_array");
        EXPECT_STREQ(to_string(static_cast<ParameterType>(99)), "unknown");
    }

    TEST(ParameterValueType, EverySupportedTypeRoundTrips)
    {
        EXPECT_EQ(ParameterValueType<bool>::To(ParameterValueType<bool>::From(false)), false);
        EXPECT_EQ(ParameterValueType<std::int64_t>::To(ParameterValueType<std::int64_t>::From(std::int64_t{42})),
                  std::int64_t{42});
        EXPECT_DOUBLE_EQ(ParameterValueType<double>::To(ParameterValueType<double>::From(1.5)), 1.5);
        EXPECT_EQ(ParameterValueType<std::string>::To(ParameterValueType<std::string>::From(std::string("a b"))),
                  "a b");

        const std::vector<bool> booleans{true, false};
        EXPECT_EQ(ParameterValueType<std::vector<bool>>::To(ParameterValueType<std::vector<bool>>::From(booleans)),
                  booleans);
        const std::vector<std::int64_t> integers{1, 2};
        EXPECT_EQ(ParameterValueType<std::vector<std::int64_t>>::To(
                      ParameterValueType<std::vector<std::int64_t>>::From(integers)),
                  integers);
        const std::vector<double> doubles{0.5};
        EXPECT_EQ(ParameterValueType<std::vector<double>>::To(ParameterValueType<std::vector<double>>::From(doubles)),
                  doubles);
        const std::vector<std::string> strings{"a b"};
        EXPECT_EQ(ParameterValueType<std::vector<std::string>>::To(
                      ParameterValueType<std::vector<std::string>>::From(strings)),
                  strings);
    }

    TEST(ParameterValue, TypeTraitsMatchTheEnum)
    {
        EXPECT_EQ(ParameterValueType<bool>::type, ParameterType::kBool);
        EXPECT_EQ(ParameterValueType<std::int64_t>::type, ParameterType::kInt64);
        EXPECT_EQ(ParameterValueType<double>::type, ParameterType::kDouble);
        EXPECT_EQ(ParameterValueType<std::string>::type, ParameterType::kString);
        EXPECT_EQ(ParameterValueType<std::vector<bool>>::type, ParameterType::kBoolArray);
        EXPECT_EQ(ParameterValueType<std::vector<std::int64_t>>::type, ParameterType::kInt64Array);
        EXPECT_EQ(ParameterValueType<std::vector<double>>::type, ParameterType::kDoubleArray);
        EXPECT_EQ(ParameterValueType<std::vector<std::string>>::type, ParameterType::kStringArray);
    }

} // namespace
