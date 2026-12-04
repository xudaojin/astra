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
#include "astra/rcpputils/shared_library.hpp"

#include <string>

#include "astra/rcutils/types.hpp"

namespace astra::rcpputils
{

    SharedLibrary::SharedLibrary(const std::string& library_path) :
        library_(astra_rcutils_get_zero_initialized_shared_library())
    {
        astra_rcutils_ret_t ret = astra_rcutils_shared_library_init(&library_);
        if (ret != ASTRA_RCUTILS_RET_OK)
        {
            throw_from_rcutils_ret(ret);
        }
        ret = astra_rcutils_shared_library_load(&library_, library_path.c_str());
        if (ret != ASTRA_RCUTILS_RET_OK)
        {
            // Release the handle before throwing; the failing load leaves it in the
            // "initialized, not loaded" state and a throwing constructor would
            // otherwise leak the impl allocation.
            (void)astra_rcutils_shared_library_fini(&library_);
            throw_from_rcutils_ret(ret);
        }
    }

    SharedLibrary::SharedLibrary(SharedLibrary&& other) noexcept : library_(other.library_)
    {
        other.library_ = astra_rcutils_get_zero_initialized_shared_library();
    }

    SharedLibrary& SharedLibrary::operator=(SharedLibrary&& other) noexcept
    {
        if (this != &other)
        {
            (void)astra_rcutils_shared_library_fini(&library_);
            library_ = other.library_;
            other.library_ = astra_rcutils_get_zero_initialized_shared_library();
        }
        return *this;
    }

    SharedLibrary::~SharedLibrary() { (void)astra_rcutils_shared_library_fini(&library_); }

} // namespace astra::rcpputils
