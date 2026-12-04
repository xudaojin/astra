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

#include <string>

#include "astra/rmw/qos.hpp"

namespace astra
{
    namespace rmw
    {
        namespace
        {

            TEST(RmwQosTest, DefaultsAreValidAndEqual)
            {
                const Qos qos;
                EXPECT_EQ(Reliability::kReliable, qos.reliability);
                EXPECT_EQ(Durability::kVolatile, qos.durability);
                EXPECT_EQ(History::kKeepLast, qos.history);
                EXPECT_EQ(10u, qos.depth);
                EXPECT_EQ(0, qos.deadline_ns);
                EXPECT_EQ(0, qos.lifespan_ns);
                EXPECT_EQ(Liveliness::kAutomatic, qos.liveliness);
                EXPECT_EQ(0, qos.liveliness_lease_ns);

                std::string error = "stale";
                EXPECT_TRUE(IsValid(qos, &error));
                EXPECT_TRUE(error.empty()) << "IsValid() must clear the reason on success";
                EXPECT_TRUE(qos == Qos{});
                EXPECT_TRUE(IsValid(qos, nullptr)) << "a null error sink must be accepted";
            }

            TEST(RmwQosTest, KeepLastWithoutDepthIsInvalid)
            {
                Qos qos;
                qos.history = History::kKeepLast;
                qos.depth = 0;
                std::string error;
                EXPECT_FALSE(IsValid(qos, &error));
                EXPECT_NE(std::string::npos, error.find("depth"));
                EXPECT_FALSE(IsValid(qos, nullptr));
            }

            TEST(RmwQosTest, KeepAllWithoutDepthIsValid)
            {
                Qos qos;
                qos.history = History::kKeepAll;
                qos.depth = 0;
                EXPECT_TRUE(IsValid(qos, nullptr));
            }

            TEST(RmwQosTest, NegativeDurationsAreInvalid)
            {
                Qos deadline;
                deadline.deadline_ns = -1;
                std::string error;
                EXPECT_FALSE(IsValid(deadline, &error));
                EXPECT_NE(std::string::npos, error.find("deadline_ns"));

                Qos lifespan;
                lifespan.lifespan_ns = -1;
                error.clear();
                EXPECT_FALSE(IsValid(lifespan, &error));
                EXPECT_NE(std::string::npos, error.find("lifespan_ns"));

                Qos lease;
                lease.liveliness_lease_ns = -1;
                error.clear();
                EXPECT_FALSE(IsValid(lease, &error));
                EXPECT_NE(std::string::npos, error.find("liveliness_lease_ns"));

                // The smallest non-negative duration is fine.
                Qos zero_lease;
                zero_lease.liveliness = Liveliness::kManualByTopic;
                zero_lease.liveliness_lease_ns = 0;
                EXPECT_TRUE(IsValid(zero_lease, nullptr));
            }

            TEST(RmwQosTest, EqualityCoversEveryDimension)
            {
                const Qos base;

                Qos reliability = base;
                reliability.reliability = Reliability::kBestEffort;
                EXPECT_FALSE(base == reliability);

                Qos durability = base;
                durability.durability = Durability::kTransientLocal;
                EXPECT_FALSE(base == durability);

                Qos history = base;
                history.history = History::kKeepAll;
                EXPECT_FALSE(base == history);

                Qos depth = base;
                depth.depth = 11;
                EXPECT_FALSE(base == depth);

                Qos deadline = base;
                deadline.deadline_ns = 1;
                EXPECT_FALSE(base == deadline);

                Qos lifespan = base;
                lifespan.lifespan_ns = 1;
                EXPECT_FALSE(base == lifespan);

                Qos liveliness = base;
                liveliness.liveliness = Liveliness::kManualByTopic;
                EXPECT_FALSE(base == liveliness);

                Qos lease = base;
                lease.liveliness_lease_ns = 1;
                EXPECT_FALSE(base == lease);

                Qos same = base;
                same.depth = base.depth;
                EXPECT_TRUE(base == same);
            }

        } // namespace
    } // namespace rmw
} // namespace astra
