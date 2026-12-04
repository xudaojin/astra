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

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "astra/typesupport/protobuf_type_support.hpp"
#include "astra/typesupport/type_support.hpp"
#include "vehicle_state.pb.h"

// This file deliberately does NOT replace the global operator new/delete. Such a
// replacement cannot be scoped to the object under test: it intercepts the whole
// process, including libprotobuf's own static-initialization allocations, and
// freeing operator-new memory with free() is exactly the alloc-dealloc mismatch
// AddressSanitizer reports. The deleter's correctness is therefore judged by
// the sanitizers (no leak, no double free, no allocator mismatch) plus the
// functional round trips below, which prove the erased pointer addresses the
// right google::protobuf::Message subobject (docs/design/astra_typesupport.md §7.3).

namespace
{

    using astra::msg::v1::VehicleState;
    using astra::typesupport::MessageDeleter;
    using astra::typesupport::ProtobufTypeSupport;

    constexpr const char kTypeName[] = "astra.msg.v1.VehicleState";
    constexpr const char kSchemaHash[] = "92ef11c1b9d65819860bd1e3d64d4bc1";

    VehicleState* as_vehicle_state(void* message)
    {
        return dynamic_cast<VehicleState*>(static_cast<::google::protobuf::Message*>(message));
    }

} // namespace

TEST(MessageDeleterTest, IgnoresANullMessage)
{
    MessageDeleter deleter;
    deleter(nullptr); // a failed create_message() must be destroyable
    SUCCEED();
}

TEST(MessageDeleterTest, DestroyingAFailedCreateIsSafe)
{
    std::unique_ptr<void, MessageDeleter> failed(nullptr, MessageDeleter());
    EXPECT_EQ(nullptr, failed.get());

    failed.reset(); // no deleter call, no crash
    EXPECT_EQ(nullptr, failed.release()); // releasing a null pointer is a no-op too
}

TEST(MessageDeleterTest, CreatedMessageIsAUsableVehicleState)
{
    ProtobufTypeSupport<VehicleState> support(kTypeName, kSchemaHash);
    std::unique_ptr<void, MessageDeleter> message = support.create_message();
    ASSERT_NE(nullptr, message.get());

    // The type erased pointer must address the Message subobject of a real
    // VehicleState, so both the base interface and the concrete type are usable.
    auto* erased = static_cast<::google::protobuf::Message*>(message.get());
    EXPECT_EQ(kTypeName, erased->GetDescriptor()->full_name());
    auto* typed = dynamic_cast<VehicleState*>(erased);
    ASSERT_NE(nullptr, typed);
    typed->set_vehicle_id("created");
    typed->set_speed_mps(3.5);
    typed->set_stamp_ns(7);
    typed->add_wheel_speeds(1.0);
    typed->add_wheel_speeds(2.0);

    std::vector<std::uint8_t> buffer;
    ASSERT_TRUE(support.serialize(message.get(), buffer));
    EXPECT_EQ(typed->ByteSizeLong(), buffer.size());

    // Serialization must not borrow from the message: destroy it first, then parse
    // the bytes into a second message produced by the same factory.
    message.reset();
    EXPECT_EQ(nullptr, message.get());

    std::unique_ptr<void, MessageDeleter> parsed = support.create_message();
    ASSERT_NE(nullptr, parsed.get());
    ASSERT_TRUE(support.deserialize(buffer.data(), buffer.size(), parsed.get()));

    auto* parsed_typed = as_vehicle_state(parsed.get());
    ASSERT_NE(nullptr, parsed_typed);
    EXPECT_EQ("created", parsed_typed->vehicle_id());
    EXPECT_DOUBLE_EQ(3.5, parsed_typed->speed_mps());
    EXPECT_EQ(7, parsed_typed->stamp_ns());
    ASSERT_EQ(2, parsed_typed->wheel_speeds_size());
    EXPECT_DOUBLE_EQ(1.0, parsed_typed->wheel_speeds(0));
    EXPECT_DOUBLE_EQ(2.0, parsed_typed->wheel_speeds(1));
}

TEST(MessageDeleterTest, RepeatedCreateAndDestroyIsLeakFree)
{
    ProtobufTypeSupport<VehicleState> support(kTypeName, kSchemaHash);
    constexpr int kIterations = 1000;

    for (int iteration = 0; iteration < kIterations; ++iteration)
    {
        std::unique_ptr<void, MessageDeleter> message = support.create_message();
        ASSERT_NE(nullptr, message.get()) << "iteration " << iteration;
        VehicleState* typed = as_vehicle_state(message.get());
        ASSERT_NE(nullptr, typed) << "iteration " << iteration;
        typed->set_vehicle_id("loop");
        typed->add_wheel_speeds(static_cast<double>(iteration));
        // Destruction at the end of every iteration is the assertion: under
        // ASAN/LSan a leak, a double free or an allocator mismatch fails the run.
    }
    SUCCEED();
}

TEST(MessageDeleterTest, MovingTheUniquePtrReleasesTheMessageExactlyOnce)
{
    ProtobufTypeSupport<VehicleState> support(kTypeName, kSchemaHash);
    std::unique_ptr<void, MessageDeleter> first = support.create_message();
    ASSERT_NE(nullptr, first.get());
    void* const raw = first.get();
    as_vehicle_state(first.get())->set_vehicle_id("moved");

    std::unique_ptr<void, MessageDeleter> second = std::move(first);
    EXPECT_EQ(nullptr, first.get()); // the moved-from pointer owns nothing
    EXPECT_EQ(raw, second.get());

    first.reset(); // no-op: must not release the message a second time
    second.reset(); // the one and only release
    EXPECT_EQ(nullptr, second.get());
    EXPECT_EQ(nullptr, first.get());
}
