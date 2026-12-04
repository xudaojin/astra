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
#ifndef ASTRA_RCL_NODE_HPP_
#define ASTRA_RCL_NODE_HPP_

/// A named grouping of entities under one context (docs/design/astra_rcl.md §3.5).

#include "astra/rcl/context.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/// The runtime handle; treat @c impl as private. A zero-initialized handle is
/// the "not initialized" value.
struct astra_rcl_node_t
{
    void* impl;
};
typedef struct astra_rcl_node_t astra_rcl_node_t;

/// Create a node in @p context.
///
/// Preconditions: @p node is zero-initialized, @p context is initialized, @p name
/// is non-empty, @p namespace_ is null/empty (meaning "/") or a "/"-prefixed path
/// without a trailing slash other than the root itself.
///
/// Ownership: the node belongs to the caller and is registered in @p context
/// while it lives; @p context refuses to shut down until every node it created
/// was finished (astra_rcl_shutdown_context → ASTRA_RCL_RET_INVALID_STATE).
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null handle, null/empty name,
/// malformed namespace), ASTRA_RCL_RET_NOT_INITIALIZED (context not initialized
/// or already shut down), ASTRA_RCL_RET_ALREADY_INITIALIZED, ASTRA_RCL_RET_BAD_ALLOC.
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_node_init(astra_rcl_node_t* node, const char* name, const char* namespace_,
                                                     const astra_rcl_context_t* context);

/// Finish the node: every publisher and subscription created from it is finished
/// first (their handles become "not initialized", so a later fini of those
/// handles is a no-op), then the node leaves its context. Idempotent.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p node).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_node_fini(astra_rcl_node_t* node);

/// The name passed to init; null when @p node is not initialized. The string
/// stays valid for the lifetime of the node.
ASTRA_RCL_EXPORT const char* astra_rcl_node_get_name(const astra_rcl_node_t* node);

/// The normalized namespace ("/" when none was given); null when @p node is not
/// initialized.
ASTRA_RCL_EXPORT const char* astra_rcl_node_get_namespace(const astra_rcl_node_t* node);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ASTRA_RCL_NODE_HPP_ */
