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

#include <cstring>

#include "astra/rcutils/error_handling.hpp"
#include "astra/rcutils/shared_library.hpp"

#ifndef ASTRA_RCUTILS_TEST_PLUGIN_PATH
#error "ASTRA_RCUTILS_TEST_PLUGIN_PATH must be defined by CMake"
#endif

namespace
{

    const char* const kPluginPath = ASTRA_RCUTILS_TEST_PLUGIN_PATH;
    const char* const kPluginSymbol = "astra_rcutils_test_plugin_add";
    const char* const kMissingSymbol = "astra_rcutils_test_plugin_missing_symbol";

    bool state_message_contains(const char* needle)
    {
        const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
        return state != nullptr && state->message != nullptr && std::strstr(state->message, needle) != nullptr;
    }

    using AddFunction = int (*)(int, int);

} // namespace

TEST(SharedLibraryTest, InitAndFiniAreIdempotent)
{
    astra_rcutils_shared_library_t library = astra_rcutils_get_zero_initialized_shared_library();
    EXPECT_EQ(nullptr, library.impl);
    EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_fini(&library));

    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_init(&library));
    EXPECT_NE(nullptr, library.impl);
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_STATE, astra_rcutils_shared_library_init(&library));

    EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_fini(&library));
    EXPECT_EQ(nullptr, library.impl);
    EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_fini(&library));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_shared_library_init(nullptr));
}

TEST(SharedLibraryTest, LoadResolveAndUnload)
{
    astra_rcutils_shared_library_t library = astra_rcutils_get_zero_initialized_shared_library();
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_init(&library));
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_load(&library, kPluginPath));

    void* symbol = nullptr;
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_get_symbol(&library, kPluginSymbol, &symbol));
    ASSERT_NE(nullptr, symbol);
    const AddFunction add = reinterpret_cast<AddFunction>(symbol);
    EXPECT_EQ(5, add(2, 3));

    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_STATE, astra_rcutils_shared_library_load(&library, kPluginPath));

    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_unload(&library));
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_STATE,
              astra_rcutils_shared_library_get_symbol(&library, kPluginSymbol, &symbol));
    EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_unload(&library));
    EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_fini(&library));
}

TEST(SharedLibraryTest, LoadFailureReportsDlError)
{
    const char* const missing_path = "/nonexistent/astra_rcutils_no_such_library.so";
    astra_rcutils_shared_library_t library = astra_rcutils_get_zero_initialized_shared_library();
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_init(&library));
    astra_rcutils_reset_error_state();

    EXPECT_EQ(ASTRA_RCUTILS_RET_ERROR, astra_rcutils_shared_library_load(&library, missing_path));
    const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
    ASSERT_NE(nullptr, state->message);
    EXPECT_NE(nullptr, std::strstr(state->message, "astra_rcutils_shared_library_load"));
    EXPECT_NE(nullptr, std::strstr(state->message, "dlopen"));
    EXPECT_NE(nullptr, std::strstr(state->message, missing_path));
    EXPECT_GT(std::strlen(state->message), std::strlen(missing_path));

    // A failed load leaves the handle initialized and usable.
    EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_load(&library, kPluginPath));
    EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_fini(&library));
}

TEST(SharedLibraryTest, MissingSymbolReportsDlError)
{
    astra_rcutils_shared_library_t library = astra_rcutils_get_zero_initialized_shared_library();
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_init(&library));
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_load(&library, kPluginPath));
    astra_rcutils_reset_error_state();

    void* symbol = reinterpret_cast<void*>(0x1);
    EXPECT_EQ(ASTRA_RCUTILS_RET_NOT_FOUND, astra_rcutils_shared_library_get_symbol(&library, kMissingSymbol, &symbol));
    EXPECT_EQ(nullptr, symbol);
    EXPECT_TRUE(state_message_contains("astra_rcutils_shared_library_get_symbol"));
    EXPECT_TRUE(state_message_contains(kMissingSymbol));
    EXPECT_TRUE(state_message_contains("dlsym"));
    EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_fini(&library));
}

TEST(SharedLibraryTest, StateMachineErrors)
{
    astra_rcutils_shared_library_t library = astra_rcutils_get_zero_initialized_shared_library();
    void* symbol = nullptr;
    astra_rcutils_reset_error_state();
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_STATE, astra_rcutils_shared_library_load(&library, kPluginPath));
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_STATE,
              astra_rcutils_shared_library_get_symbol(&library, kPluginSymbol, &symbol));
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_STATE, astra_rcutils_shared_library_unload(&library));
    EXPECT_NE(nullptr, astra_rcutils_get_error_state()->message);

    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_shared_library_load(nullptr, kPluginPath));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
              astra_rcutils_shared_library_get_symbol(nullptr, kPluginSymbol, &symbol));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_shared_library_unload(nullptr));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_shared_library_fini(nullptr));

    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_init(&library));
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_ARGUMENT, astra_rcutils_shared_library_load(&library, ""));
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_ARGUMENT, astra_rcutils_shared_library_get_symbol(&library, "", &symbol));
    EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_shared_library_fini(&library));
}
