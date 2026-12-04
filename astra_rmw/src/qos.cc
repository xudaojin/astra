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
#include "astra/rmw/qos.hpp"

namespace astra
{
    namespace rmw
    {

        bool operator==(const Qos& lhs, const Qos& rhs)
        {
            return lhs.reliability == rhs.reliability && lhs.durability == rhs.durability &&
                lhs.history == rhs.history && lhs.depth == rhs.depth && lhs.deadline_ns == rhs.deadline_ns &&
                lhs.lifespan_ns == rhs.lifespan_ns && lhs.liveliness == rhs.liveliness &&
                lhs.liveliness_lease_ns == rhs.liveliness_lease_ns;
        }

        bool IsValid(const Qos& qos, std::string* error)
        {
            if (qos.history == History::kKeepLast && qos.depth == 0)
            {
                if (error != nullptr)
                {
                    *error = "Qos: history is kKeepLast but depth is 0";
                }
                return false;
            }
            if (qos.deadline_ns < 0)
            {
                if (error != nullptr)
                {
                    *error = "Qos: deadline_ns must not be negative";
                }
                return false;
            }
            if (qos.lifespan_ns < 0)
            {
                if (error != nullptr)
                {
                    *error = "Qos: lifespan_ns must not be negative";
                }
                return false;
            }
            if (qos.liveliness_lease_ns < 0)
            {
                if (error != nullptr)
                {
                    *error = "Qos: liveliness_lease_ns must not be negative";
                }
                return false;
            }
            if (error != nullptr)
            {
                error->clear();
            }
            return true;
        }

    } // namespace rmw
} // namespace astra
