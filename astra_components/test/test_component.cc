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
// Component lifecycle: the state machine of
// docs/design/astra_components.md §3.2, including every illegal transition and
// the "a throwing callback does not change the state" guarantee.

#include <gtest/gtest.h>

#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "astra/components/component.hpp"
#include "test/component_test_helpers.hpp"

namespace
{

    using astra::components::Component;
    using astra::components::ComponentErrorCode;
    using astra::components::LifecycleState;
    using astra_components_test::ExpectComponentError;

    class Probe final : public Component
    {
    public:
        explicit Probe(astra::rclcpp::Node::SharedPtr node) : Component(std::move(node)) {}

        std::function<void()> configure_hook;
        std::function<void()> activate_hook;
        std::function<void()> deactivate_hook;
        std::function<void()> cleanup_hook;
        std::function<void()> shutdown_hook;

        int configure_calls = 0;
        int activate_calls = 0;
        int deactivate_calls = 0;
        int cleanup_calls = 0;
        int shutdown_calls = 0;

        int TotalCalls() const
        {
            return configure_calls + activate_calls + deactivate_calls + cleanup_calls + shutdown_calls;
        }

    protected:
        void on_configure() override
        {
            ++configure_calls;
            if (configure_hook)
            {
                configure_hook();
            }
        }
        void on_activate() override
        {
            ++activate_calls;
            if (activate_hook)
            {
                activate_hook();
            }
        }
        void on_deactivate() override
        {
            ++deactivate_calls;
            if (deactivate_hook)
            {
                deactivate_hook();
            }
        }
        void on_cleanup() override
        {
            ++cleanup_calls;
            if (cleanup_hook)
            {
                cleanup_hook();
            }
        }
        void on_shutdown() override
        {
            ++shutdown_calls;
            if (shutdown_hook)
            {
                shutdown_hook();
            }
        }
    };

    std::shared_ptr<Probe> MakeProbe() { return std::make_shared<Probe>(nullptr); }

    enum class Operation
    {
        kConfigure,
        kActivate,
        kDeactivate,
        kCleanup
    };

    const char* OperationName(Operation operation)
    {
        switch (operation)
        {
        case Operation::kConfigure:
            return "configure";
        case Operation::kActivate:
            return "activate";
        case Operation::kDeactivate:
            return "deactivate";
        case Operation::kCleanup:
            return "cleanup";
        }
        return "?";
    }

    void Apply(Probe& probe, Operation operation)
    {
        switch (operation)
        {
        case Operation::kConfigure:
            probe.configure();
            return;
        case Operation::kActivate:
            probe.activate();
            return;
        case Operation::kDeactivate:
            probe.deactivate();
            return;
        case Operation::kCleanup:
            probe.cleanup();
            return;
        }
    }

    /// Bring @p probe into @p target using only legal transitions.
    void Reach(Probe& probe, LifecycleState target)
    {
        switch (target)
        {
        case LifecycleState::kUnconfigured:
            return;
        case LifecycleState::kInactive:
            probe.configure();
            return;
        case LifecycleState::kActive:
            probe.configure();
            probe.activate();
            return;
        case LifecycleState::kFinalized:
            probe.shutdown();
            return;
        }
    }

    TEST(ComponentLifecycle, FollowsTheDefinedPath)
    {
        auto probe = MakeProbe();
        EXPECT_EQ(probe->state(), LifecycleState::kUnconfigured);
        EXPECT_STREQ(probe->state_name(), "kUnconfigured");

        probe->configure();
        EXPECT_EQ(probe->state(), LifecycleState::kInactive);
        probe->activate();
        EXPECT_EQ(probe->state(), LifecycleState::kActive);
        probe->deactivate();
        EXPECT_EQ(probe->state(), LifecycleState::kInactive);
        probe->cleanup();
        EXPECT_EQ(probe->state(), LifecycleState::kUnconfigured);

        probe->configure();
        probe->activate();
        probe->shutdown();
        EXPECT_EQ(probe->state(), LifecycleState::kFinalized);

        EXPECT_EQ(probe->configure_calls, 2);
        EXPECT_EQ(probe->activate_calls, 2);
        EXPECT_EQ(probe->deactivate_calls, 1);
        EXPECT_EQ(probe->cleanup_calls, 1);
        EXPECT_EQ(probe->shutdown_calls, 1);
    }

    TEST(ComponentLifecycle, EveryIllegalTransitionThrowsAndKeepsTheState)
    {
        const std::vector<std::pair<LifecycleState, Operation>> cases = {
            {LifecycleState::kUnconfigured, Operation::kActivate},
            {LifecycleState::kUnconfigured, Operation::kDeactivate},
            {LifecycleState::kUnconfigured, Operation::kCleanup},
            {LifecycleState::kInactive, Operation::kConfigure},
            {LifecycleState::kInactive, Operation::kDeactivate},
            {LifecycleState::kActive, Operation::kConfigure},
            {LifecycleState::kActive, Operation::kActivate},
            {LifecycleState::kActive, Operation::kCleanup},
            {LifecycleState::kFinalized, Operation::kConfigure},
            {LifecycleState::kFinalized, Operation::kActivate},
            {LifecycleState::kFinalized, Operation::kDeactivate},
            {LifecycleState::kFinalized, Operation::kCleanup},
        };

        for (const auto& test_case : cases)
        {
            SCOPED_TRACE(std::string(astra::components::to_string(test_case.first)) + " + " +
                         OperationName(test_case.second));
            auto probe = MakeProbe();
            Reach(*probe, test_case.first);
            const int calls_before = probe->TotalCalls();
            ExpectComponentError([&probe, &test_case] { Apply(*probe, test_case.second); },
                                 ComponentErrorCode::kInvalidTransition);
            EXPECT_EQ(probe->state(), test_case.first);
            EXPECT_EQ(probe->TotalCalls(), calls_before);
        }
    }

    TEST(ComponentLifecycle, ShutdownFromAFinalizedComponentIsANoOp)
    {
        auto probe = MakeProbe();
        probe->shutdown();
        ASSERT_EQ(probe->state(), LifecycleState::kFinalized);
        ASSERT_EQ(probe->shutdown_calls, 1);
        probe->shutdown();
        EXPECT_EQ(probe->state(), LifecycleState::kFinalized);
        EXPECT_EQ(probe->shutdown_calls, 1);
    }

    TEST(ComponentLifecycle, ConfigureFailureLeavesTheStateUnconfigured)
    {
        auto probe = MakeProbe();
        probe->configure_hook = [] { throw std::runtime_error("configure rejected"); };
        ExpectComponentError([&probe] { probe->configure(); }, ComponentErrorCode::kCallbackFailed);
        EXPECT_EQ(probe->state(), LifecycleState::kUnconfigured);
        EXPECT_EQ(probe->configure_calls, 1);

        // The failure did not consume the transition: a retry is legal.
        probe->configure_hook = nullptr;
        probe->configure();
        EXPECT_EQ(probe->state(), LifecycleState::kInactive);
        EXPECT_EQ(probe->configure_calls, 2);
    }

    TEST(ComponentLifecycle, ActivateFailureLeavesTheStateInactive)
    {
        auto probe = MakeProbe();
        probe->configure();
        probe->activate_hook = [] { throw std::runtime_error("activate rejected"); };
        ExpectComponentError([&probe] { probe->activate(); }, ComponentErrorCode::kCallbackFailed);
        EXPECT_EQ(probe->state(), LifecycleState::kInactive);

        probe->activate_hook = nullptr;
        probe->activate();
        EXPECT_EQ(probe->state(), LifecycleState::kActive);
    }

    TEST(ComponentLifecycle, DeactivateAndCleanupFailuresLeaveTheState)
    {
        {
            auto probe = MakeProbe();
            Reach(*probe, LifecycleState::kActive);
            probe->deactivate_hook = [] { throw std::runtime_error("deactivate rejected"); };
            ExpectComponentError([&probe] { probe->deactivate(); }, ComponentErrorCode::kCallbackFailed);
            EXPECT_EQ(probe->state(), LifecycleState::kActive);
        }
        {
            auto probe = MakeProbe();
            Reach(*probe, LifecycleState::kInactive);
            probe->cleanup_hook = [] { throw std::runtime_error("cleanup rejected"); };
            ExpectComponentError([&probe] { probe->cleanup(); }, ComponentErrorCode::kCallbackFailed);
            EXPECT_EQ(probe->state(), LifecycleState::kInactive);
        }
    }

    TEST(ComponentLifecycle, ShutdownFailureLeavesTheStateAndCanBeRetried)
    {
        auto probe = MakeProbe();
        Reach(*probe, LifecycleState::kActive);
        probe->shutdown_hook = [] { throw std::runtime_error("shutdown rejected"); };
        ExpectComponentError([&probe] { probe->shutdown(); }, ComponentErrorCode::kCallbackFailed);
        EXPECT_EQ(probe->state(), LifecycleState::kActive);

        probe->shutdown_hook = nullptr;
        probe->shutdown();
        EXPECT_EQ(probe->state(), LifecycleState::kFinalized);
        EXPECT_EQ(probe->shutdown_calls, 2);
    }

    TEST(ComponentLifecycle, ErrorMessagesNameTheOperationAndTheStates)
    {
        auto probe = MakeProbe();
        probe->configure();
        try
        {
            probe->deactivate();
            FAIL() << "deactivate() from kInactive must throw";
        }
        catch (const astra::components::ComponentError& error)
        {
            const std::string message = error.what();
            EXPECT_NE(message.find("deactivate"), std::string::npos) << message;
            EXPECT_NE(message.find("kActive"), std::string::npos) << message;
            EXPECT_NE(message.find("kInactive"), std::string::npos) << message;
        }
    }

    TEST(ComponentLifecycle, ComponentWithoutSharedOwnershipCannotUseSharedFromThis)
    {
        // An instance created on the stack is not owned by a shared_ptr: the check a
        // plugin performs in on_configure() must fail loudly instead of aborting.
        Probe probe(nullptr);
        EXPECT_THROW(probe.shared_from_this(), std::bad_weak_ptr);
    }

} // namespace
