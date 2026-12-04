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
#include "astra/rcl/detail/state.hpp"

#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace astra
{
    namespace rcl
    {
        namespace
        {

            constexpr std::size_t kMaxNameLength = 255;

            /// Reject the names the middleware cannot represent and report why.
            astra_rcl_ret_t NormalizeNamespace(const char* namespace_, std::string* out)
            {
                if (namespace_ == nullptr || namespace_[0] == '\0')
                {
                    *out = "/";
                    return ASTRA_RCL_RET_OK;
                }
                const std::size_t length = std::strlen(namespace_);
                if (namespace_[0] != '/')
                {
                    return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                     "node_init: the namespace '%s' must start with '/'", namespace_);
                }
                if (length > kMaxNameLength)
                {
                    return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                     "node_init: the namespace is %zu bytes, the limit is %zu", length, kMaxNameLength);
                }
                *out = namespace_;
                while (out->size() > 1 && out->back() == '/')
                {
                    out->pop_back();
                }
                return ASTRA_RCL_RET_OK;
            }

            astra_rcl_ret_t ValidateNodeName(const char* name)
            {
                if (name == nullptr || name[0] == '\0')
                {
                    return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "node_init: the node name must not be empty");
                }
                const std::size_t length = std::strlen(name);
                if (length > kMaxNameLength)
                {
                    return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                     "node_init: the node name is %zu bytes, the limit is %zu", length, kMaxNameLength);
                }
                for (std::size_t index = 0; index < length; ++index)
                {
                    const char value = name[index];
                    if (value == '/' || value == ' ')
                    {
                        return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                         "node_init: the node name '%s' must not contain '/' or a space", name);
                    }
                }
                return ASTRA_RCL_RET_OK;
            }

        } // namespace

        NodeState::NodeState(ContextState* context, std::string name, std::string namespace_) :
            context_(context), name_(std::move(name)), namespace_(std::move(namespace_))
        {
            context_->Retain();
        }

        NodeState::~NodeState() { context_->Release(); }

        astra_rcl_ret_t NodeState::Close()
        {
            std::vector<RefCounted*> children;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!alive_)
                {
                    return ASTRA_RCL_RET_OK;
                }
                alive_ = false;
                children.swap(children_);
            }
            // Closing a child may take its own lock (and, for a publisher, a backend lock);
            // none of them calls back into this node, so doing it outside the node lock is
            // what keeps the teardown order free of lock cycles.
            for (RefCounted* child : children)
            {
                static_cast<void>(child->Close());
            }
            context_->RemoveNode();
            return ASTRA_RCL_RET_OK;
        }

        rmw::Participant* NodeState::participant() noexcept
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!alive_)
            {
                return nullptr;
            }
            return context_->participant();
        }

        bool NodeState::AddChild(RefCounted* child) noexcept
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!alive_ || child == nullptr)
            {
                return false;
            }
            children_.push_back(child);
            return true;
        }

        void NodeState::RemoveChild(RefCounted* child) noexcept
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (std::size_t index = 0; index < children_.size(); ++index)
            {
                if (children_[index] == child)
                {
                    children_.erase(children_.begin() + static_cast<std::ptrdiff_t>(index));
                    return;
                }
            }
        }

    } // namespace rcl
} // namespace astra

extern "C" {

astra_rcl_ret_t astra_rcl_node_init(astra_rcl_node_t* node, const char* name, const char* namespace_,
                                    const astra_rcl_context_t* context)
{
    return astra::rcl::Guarded(
        "node_init",
        [&]() -> astra_rcl_ret_t
        {
            if (node == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "node_init: node is null");
            }
            if (node->impl != nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_ALREADY_INITIALIZED,
                                             "node_init: the node is already initialized");
            }
            if (context == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "node_init: context is null");
            }
            auto* context_state = astra::rcl::StateOf<astra::rcl::ContextState>(context->impl);
            if (context_state == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                             "node_init: the context is not initialized");
            }
            astra_rcl_ret_t status = astra::rcl::ValidateNodeName(name);
            if (status != ASTRA_RCL_RET_OK)
            {
                return status;
            }
            std::string normalized_namespace;
            status = astra::rcl::NormalizeNamespace(namespace_, &normalized_namespace);
            if (status != ASTRA_RCL_RET_OK)
            {
                return status;
            }
            auto state = std::make_unique<astra::rcl::NodeState>(context_state, std::string(name),
                                                                 std::move(normalized_namespace));
            status = context_state->AddNode(name);
            if (status != ASTRA_RCL_RET_OK)
            {
                return status;
            }
            node->impl = state.release();
            return ASTRA_RCL_RET_OK;
        });
}

astra_rcl_ret_t astra_rcl_node_fini(astra_rcl_node_t* node)
{
    return astra::rcl::Guarded("node_fini",
                               [&]() -> astra_rcl_ret_t
                               {
                                   if (node == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                                                    "node_fini: node is null");
                                   }
                                   auto* state = astra::rcl::StateOf<astra::rcl::NodeState>(node->impl);
                                   if (state == nullptr)
                                   {
                                       return ASTRA_RCL_RET_OK;
                                   }
                                   node->impl = nullptr;
                                   static_cast<void>(state->Close());
                                   state->Release();
                                   return ASTRA_RCL_RET_OK;
                               });
}

const char* astra_rcl_node_get_name(const astra_rcl_node_t* node)
{
    return astra::rcl::GuardedString("node_get_name",
                                     [&]() -> const char*
                                     {
                                         auto* state = node == nullptr
                                             ? nullptr
                                             : astra::rcl::StateOf<astra::rcl::NodeState>(node->impl);
                                         return state == nullptr ? nullptr : state->name();
                                     });
}

const char* astra_rcl_node_get_namespace(const astra_rcl_node_t* node)
{
    return astra::rcl::GuardedString("node_get_namespace",
                                     [&]() -> const char*
                                     {
                                         auto* state = node == nullptr
                                             ? nullptr
                                             : astra::rcl::StateOf<astra::rcl::NodeState>(node->impl);
                                         return state == nullptr ? nullptr : state->namespace_path();
                                     });
}

} // extern "C"
