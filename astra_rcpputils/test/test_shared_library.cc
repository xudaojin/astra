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
#include <gtest/gtest.h>

#include <stdexcept>
#include <string>
#include <utility>

#include "astra/rcpputils/shared_library.hpp"

#ifndef ASTRA_RCPPUTILS_TEST_PLUGIN_PATH
#error "ASTRA_RCPPUTILS_TEST_PLUGIN_PATH must be defined by CMake"
#endif

namespace
{

    using AddFunction = int (*)(int, int);

    const char* const kPluginPath = ASTRA_RCPPUTILS_TEST_PLUGIN_PATH;
    const char* const kAddSymbol = "astra_rcpputils_test_plugin_add";
    const char* const kMissingSymbol = "astra_rcpputils_test_plugin_missing_symbol";

} // namespace

TEST(SharedLibraryTest, LoadsAndResolvesSymbol)
{
    astra::rcpputils::SharedLibrary library(kPluginPath);
    const AddFunction add = library.get_symbol<AddFunction>(kAddSymbol);
    ASSERT_NE(nullptr, add);
    EXPECT_EQ(5, add(2, 3));
}

TEST(SharedLibraryTest, LoadFailureThrowsWithTheLoaderText)
{
    try
    {
        astra::rcpputils::SharedLibrary library("/nonexistent/astra_rcpputils_no_such_library.so");
        FAIL() << "the constructor must throw for a missing library";
    }
    catch (const std::runtime_error& error)
    {
        const std::string message = error.what();
        EXPECT_EQ(0u, message.rfind("ASTRA_RCUTILS_RET_ERROR: ", 0)) << message;
        EXPECT_NE(std::string::npos, message.find("dlopen")) << message;
        EXPECT_NE(std::string::npos, message.find("/nonexistent/astra_rcpputils_no_such_library.so")) << message;
    }
}

TEST(SharedLibraryTest, MissingSymbolThrowsWithTheSymbolName)
{
    astra::rcpputils::SharedLibrary library(kPluginPath);
    try
    {
        (void)library.get_symbol<AddFunction>(kMissingSymbol);
        FAIL() << "get_symbol must throw for a missing symbol";
    }
    catch (const std::runtime_error& error)
    {
        const std::string message = error.what();
        EXPECT_EQ(0u, message.rfind("ASTRA_RCUTILS_RET_NOT_FOUND: ", 0)) << message;
        EXPECT_NE(std::string::npos, message.find(kMissingSymbol)) << message;
        EXPECT_NE(std::string::npos, message.find("dlsym")) << message;
    }
}

TEST(SharedLibraryTest, MoveConstructionTransfersOwnership)
{
    astra::rcpputils::SharedLibrary source(kPluginPath);
    const AddFunction before = source.get_symbol<AddFunction>(kAddSymbol);
    EXPECT_EQ(7, before(3, 4));

    astra::rcpputils::SharedLibrary moved(std::move(source));
    const AddFunction after = moved.get_symbol<AddFunction>(kAddSymbol);
    ASSERT_NE(nullptr, after);
    EXPECT_EQ(9, after(4, 5));

    // The moved-from object owns nothing and can no longer resolve symbols.
    EXPECT_THROW(source.get_symbol<AddFunction>(kAddSymbol), std::runtime_error);
}

TEST(SharedLibraryTest, MoveAssignmentFinalizesThePreviousLibrary)
{
    astra::rcpputils::SharedLibrary target(kPluginPath);
    astra::rcpputils::SharedLibrary source(kPluginPath);
    target = std::move(source);

    const AddFunction add = target.get_symbol<AddFunction>(kAddSymbol);
    ASSERT_NE(nullptr, add);
    EXPECT_EQ(11, add(5, 6));
    EXPECT_THROW(source.get_symbol<AddFunction>(kAddSymbol), std::runtime_error);
}
