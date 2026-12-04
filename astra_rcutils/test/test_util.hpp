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
#ifndef ASTRA_RCUTILS_TEST_UTIL_HPP_
#define ASTRA_RCUTILS_TEST_UTIL_HPP_

#include <cstddef>
#include <cstdlib>

#include "astra/rcutils/allocator.hpp"

namespace astra_rcutils_test
{

    /// Counters observed by the counting allocator below.
    struct CountingAllocatorState
    {
        size_t allocations;
        size_t deallocations;
        size_t reallocations;
        size_t zero_allocations;
    };

    inline void* counting_allocate(void* state, size_t size)
    {
        static_cast<CountingAllocatorState*>(state)->allocations++;
        return std::malloc(size);
    }

    inline void counting_deallocate(void* state, void* pointer)
    {
        static_cast<CountingAllocatorState*>(state)->deallocations++;
        std::free(pointer);
    }

    inline void* counting_reallocate(void* state, void* pointer, size_t size)
    {
        static_cast<CountingAllocatorState*>(state)->reallocations++;
        return std::realloc(pointer, size);
    }

    inline void* counting_zero_allocate(void* state, size_t number_of_elements, size_t size_of_element)
    {
        static_cast<CountingAllocatorState*>(state)->zero_allocations++;
        return std::calloc(number_of_elements, size_of_element);
    }

    inline astra_rcutils_allocator_t make_counting_allocator(CountingAllocatorState* state)
    {
        astra_rcutils_allocator_t allocator = {state, counting_allocate, counting_deallocate, counting_reallocate,
                                               counting_zero_allocate};
        return allocator;
    }

    inline void* failing_allocate(void* /*state*/, size_t /*size*/) { return nullptr; }

    inline void failing_deallocate(void* /*state*/, void* /*pointer*/) {}

    inline void* failing_reallocate(void* /*state*/, void* /*pointer*/, size_t /*size*/) { return nullptr; }

    inline void* failing_zero_allocate(void* /*state*/, size_t /*number_of_elements*/, size_t /*size_of_element*/)
    {
        return nullptr;
    }

    /// A structurally valid allocator whose every allocation fails.
    inline astra_rcutils_allocator_t make_failing_allocator()
    {
        astra_rcutils_allocator_t allocator = {nullptr, failing_allocate, failing_deallocate, failing_reallocate,
                                               failing_zero_allocate};
        return allocator;
    }

} // namespace astra_rcutils_test

#endif // ASTRA_RCUTILS_TEST_UTIL_HPP_
