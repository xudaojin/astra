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

#include "astra/rcutils/error_handling.hpp"
#include "astra/typesupport/idl_type_support_bridge.hpp"
#include "astra/typesupport/type_support.hpp"

#include "astra_msg_v1_VehicleState.hpp"

// The messages under test are the IDL generated aggregate of
// test/idl/vehicle_state.idl, reached through the TypeSupportPtr adapter of
// astra/typesupport/idl_type_support_bridge.hpp (docs/design/astra_typesupport.md §9.10).
//
// This file deliberately does NOT replace the global operator new/delete. Such a
// replacement cannot be scoped to the object under test: it intercepts the whole
// process, gtest included, and freeing operator-new memory with free() is exactly the
// alloc-dealloc mismatch AddressSanitizer reports. The deleter's correctness is
// therefore judged by the sanitizers (no leak, no double free, no allocator mismatch)
// plus the functional round trips below, which prove the erased pointer is released by
// the destroy_message() of the type it was created from (§7.3).

namespace
{

    using astra::msg::v1::VehicleState;
    using astra::typesupport::MessageDeleter;
    using astra::typesupport::TypeSupportPtr;

    /// The ops table astra_idl_gen emitted for VehicleState (vehicle_state_type_support.cc).
    const astra::typesupport::IdlTypeSupportOps& vehicle_state_ops()
    {
        return *astra_idl_type_support_ops(static_cast<const VehicleState*>(nullptr));
    }

    TypeSupportPtr vehicle_state_type_support()
    {
        TypeSupportPtr support = astra::typesupport::make_idl_type_support(vehicle_state_ops());
        EXPECT_NE(nullptr, support);
        return support;
    }

    /// The erased pointer of an IDL sample is the aggregate itself: there is no base
    /// subobject to cast through.
    VehicleState* as_vehicle_state(void* message) { return static_cast<VehicleState*>(message); }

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
    TypeSupportPtr support = vehicle_state_type_support();
    std::unique_ptr<void, MessageDeleter> message = support->create_message();
    ASSERT_NE(nullptr, message.get());

    // The deleter of the adapter releases the sample through the table's own
    // destroy_message(), so the pointer is a real VehicleState and stays one.
    VehicleState* typed = as_vehicle_state(message.get());
    typed->vehicle_id = "created";
    typed->speed_mps = 3.5;
    typed->stamp_ns = 7;
    typed->wheel_speeds = {1.0, 2.0};

    std::vector<std::uint8_t> buffer;
    ASSERT_TRUE(support->serialize(message.get(), buffer));
    EXPECT_FALSE(buffer.empty());

    // Serialization must not borrow from the message: destroy it first, then parse
    // the bytes into a second message produced by the same factory.
    message.reset();
    EXPECT_EQ(nullptr, message.get());

    std::unique_ptr<void, MessageDeleter> parsed = support->create_message();
    ASSERT_NE(nullptr, parsed.get());
    ASSERT_TRUE(support->deserialize(buffer.data(), buffer.size(), parsed.get()));

    const VehicleState* parsed_typed = as_vehicle_state(parsed.get());
    ASSERT_NE(nullptr, parsed_typed);
    EXPECT_EQ("created", parsed_typed->vehicle_id);
    EXPECT_DOUBLE_EQ(3.5, parsed_typed->speed_mps);
    EXPECT_EQ(7, parsed_typed->stamp_ns);
    ASSERT_EQ(2U, parsed_typed->wheel_speeds.size());
    EXPECT_DOUBLE_EQ(1.0, parsed_typed->wheel_speeds[0]);
    EXPECT_DOUBLE_EQ(2.0, parsed_typed->wheel_speeds[1]);
}

TEST(MessageDeleterTest, RepeatedCreateAndDestroyIsLeakFree)
{
    TypeSupportPtr support = vehicle_state_type_support();
    constexpr int kIterations = 1000;

    for (int iteration = 0; iteration < kIterations; ++iteration)
    {
        std::unique_ptr<void, MessageDeleter> message = support->create_message();
        ASSERT_NE(nullptr, message.get()) << "iteration " << iteration;
        VehicleState* typed = as_vehicle_state(message.get());
        ASSERT_NE(nullptr, typed) << "iteration " << iteration;
        typed->vehicle_id = "loop";
        typed->wheel_speeds.push_back(static_cast<double>(iteration));
        // Destruction at the end of every iteration is the assertion: under
        // ASAN/LSan a leak, a double free or an allocator mismatch fails the run.
    }
    SUCCEED();
}

TEST(MessageDeleterTest, MovingTheUniquePtrReleasesTheMessageExactlyOnce)
{
    TypeSupportPtr support = vehicle_state_type_support();
    std::unique_ptr<void, MessageDeleter> first = support->create_message();
    ASSERT_NE(nullptr, first.get());
    void* const raw = first.get();
    as_vehicle_state(first.get())->vehicle_id = "moved";

    std::unique_ptr<void, MessageDeleter> second = std::move(first);
    EXPECT_EQ(nullptr, first.get()); // the moved-from pointer owns nothing
    EXPECT_EQ(raw, second.get());

    first.reset(); // no-op: must not release the message a second time
    second.reset(); // the one and only release
    EXPECT_EQ(nullptr, second.get());
    EXPECT_EQ(nullptr, first.get());
}

TEST(MessageDeleterTest, ReportsAMessageTheTypeSupportCannotRelease)
{
    // A TypeSupportHandle that hands out a message without naming its release function breaks
    // the type erasure contract: an IDL aggregate has no base class, so nothing generic
    // can destroy it. The deleter reports that instead of calling a null function
    // pointer (type_support.hpp).
    MessageDeleter deleter;
    ASSERT_EQ(nullptr, deleter.destroy);

    int sample = 0;
    deleter(&sample);
    const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
    ASSERT_NE(nullptr, state);
    ASSERT_NE(nullptr, state->message);
    EXPECT_NE(std::string(state->message).find("destroy is null"), std::string::npos)
        << state->message;
}

