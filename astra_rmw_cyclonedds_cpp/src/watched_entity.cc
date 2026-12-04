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
#include "astra/rmw_cyclonedds/detail/watched_entity.hpp"

#include <algorithm>
#include <cstddef>

#include "astra/rmw_cyclonedds/detail/wait_set.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            WatchedEntity::~WatchedEntity() = default;

            bool WatchedEntity::RegisterWaitSet(CycloneWaitSet* wait_set)
            {
                if (std::find(wait_sets_.begin(), wait_sets_.end(), wait_set) != wait_sets_.end())
                {
                    return false;
                }
                wait_sets_.push_back(wait_set);
                return true;
            }

            void WatchedEntity::UnregisterWaitSet(CycloneWaitSet* wait_set)
            {
                wait_sets_.erase(std::remove(wait_sets_.begin(), wait_sets_.end(), wait_set), wait_sets_.end());
            }

            std::size_t WatchedEntity::ForgetAllWaitSets()
            {
                const std::size_t count = wait_sets_.size();
                for (CycloneWaitSet* wait_set : wait_sets_)
                {
                    wait_set->ForgetObserver(this);
                }
                wait_sets_.clear();
                return count;
            }

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra
