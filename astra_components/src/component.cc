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
#include "astra/components/component.hpp"

#include <exception>
#include <string>
#include <utility>

namespace astra::components
{

    const char* to_string(LifecycleState state) noexcept
    {
        switch (state)
        {
        case LifecycleState::kUnconfigured:
            return "kUnconfigured";
        case LifecycleState::kInactive:
            return "kInactive";
        case LifecycleState::kActive:
            return "kActive";
        case LifecycleState::kFinalized:
            return "kFinalized";
        }
        return "kUnknown";
    }

    Component::Component(rclcpp::Node::SharedPtr node) : node_(std::move(node)) {}

    Component::~Component() = default;

    void Component::run_transition(LifecycleState expected, LifecycleState next, const char* operation,
                                   Transition callback)
    {
        if (state_ != expected)
        {
            throw ComponentError(ComponentErrorCode::kInvalidTransition,
                                 std::string("astra_components: Component::") + operation + "(): only legal from " +
                                     to_string(expected) + ", current state is " + to_string(state_));
        }
        try
        {
            (this->*callback)();
        }
        catch (const std::exception& failure)
        {
            throw ComponentError(ComponentErrorCode::kCallbackFailed,
                                 std::string("astra_components: Component::") + operation +
                                     "() failed: " + failure.what());
        }
        catch (...)
        {
            throw ComponentError(ComponentErrorCode::kCallbackFailed,
                                 std::string("astra_components: Component::") + operation +
                                     "() failed: unknown exception");
        }
        // Reached only when the callback returned: a throwing callback leaves the
        // component in the state it was in, so configure() can be retried.
        state_ = next;
    }

    void Component::configure()
    {
        run_transition(LifecycleState::kUnconfigured, LifecycleState::kInactive, "configure", &Component::on_configure);
    }

    void Component::activate()
    {
        run_transition(LifecycleState::kInactive, LifecycleState::kActive, "activate", &Component::on_activate);
    }

    void Component::deactivate()
    {
        run_transition(LifecycleState::kActive, LifecycleState::kInactive, "deactivate", &Component::on_deactivate);
    }

    void Component::cleanup()
    {
        run_transition(LifecycleState::kInactive, LifecycleState::kUnconfigured, "cleanup", &Component::on_cleanup);
    }

    void Component::shutdown()
    {
        if (state_ == LifecycleState::kFinalized)
        {
            return;
        }
        try
        {
            on_shutdown();
        }
        catch (const std::exception& failure)
        {
            throw ComponentError(ComponentErrorCode::kCallbackFailed,
                                 std::string("astra_components: Component::shutdown() failed: ") + failure.what());
        }
        catch (...)
        {
            throw ComponentError(ComponentErrorCode::kCallbackFailed,
                                 "astra_components: Component::shutdown() failed: unknown exception");
        }
        state_ = LifecycleState::kFinalized;
    }

} // namespace astra::components
