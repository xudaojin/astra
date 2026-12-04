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
#ifndef ASTRA_COMPONENTS_TEST_COMPONENT_TEST_HELPERS_HPP_
#define ASTRA_COMPONENTS_TEST_COMPONENT_TEST_HELPERS_HPP_

// Assertion helpers shared by the astra_components tests.

#include <functional>
#include <string>

#include <gtest/gtest.h>

#include "astra/components/exceptions.hpp"

namespace astra_components_test
{

    /// Run @p call and require it to throw ComponentError with @p expected code.
    inline void ExpectComponentError(const std::function<void()>& call, astra::components::ComponentErrorCode expected)
    {
        try
        {
            call();
        }
        catch (const astra::components::ComponentError& error)
        {
            EXPECT_EQ(error.code(), expected) << "actual message: " << error.what();
            return;
        }
        catch (const std::exception& error)
        {
            FAIL() << "threw a different exception: " << error.what();
            return;
        }
        FAIL() << "expected ComponentError " << astra::components::to_string(expected);
    }

} // namespace astra_components_test

#endif // ASTRA_COMPONENTS_TEST_COMPONENT_TEST_HELPERS_HPP_
