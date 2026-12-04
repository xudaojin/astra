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
#ifndef ASTRA_RMW_TEST_PLUGINS_MINIMAL_BACKEND_HPP_
#define ASTRA_RMW_TEST_PLUGINS_MINIMAL_BACKEND_HPP_

#include <memory>
#include <string>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/participant.hpp"

namespace astra
{
    namespace rmw
    {
        namespace test_plugin
        {

            /// A backend with no transport.
            ///
            /// The plugin fixtures exist to exercise BackendRegistry::LoadLibrary() (dlopen,
            /// symbol resolution, ABI check, teardown order), never delivery, so the entity
            /// factory refuses with kUnsupported and the object stays trivially valid.
            class MinimalBackend final : public Backend
            {
            public:
                explicit MinimalBackend(const char* name) : name_(name) {}

                const char* Name() const override { return name_; }

                Result Init(const BackendOptions& options) override
                {
                    (void)options;
                    initialized_ = true;
                    return Result::Ok();
                }

                Result Shutdown() override
                {
                    initialized_ = false;
                    return Result::Ok();
                }

                Result CreateParticipant(std::unique_ptr<Participant>* out) override
                {
                    if (out == nullptr)
                    {
                        return Result::Error(ErrorCode::kInvalidArgument,
                                             "astra_rmw: test_plugin: CreateParticipant: 'out' must not be null");
                    }
                    *out = nullptr;
                    return Result::Error(ErrorCode::kUnsupported,
                                         "astra_rmw: test_plugin: this backend has no transport");
                }

                bool IsInitialized() const override { return initialized_; }

            private:
                const char* name_;
                bool initialized_{false};
            };

        } // namespace test_plugin
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_TEST_PLUGINS_MINIMAL_BACKEND_HPP_
