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
// A pure C consumer of the astra_rcl C ABI.
//
// Compiled by a C compiler, not by a C++ one, and it includes only the public
// headers of the module: it creates a context, a node, a publisher and a
// subscription, publishes a message and takes it back. The message type is a plain
// C struct with a hand written vtable, so this file also proves that the C type
// support bridge carries a message without any C++ type in sight
// (docs/design/astra_rcl.md §7.2).

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "astra/rcl/context.hpp"
#include "astra/rcl/errors.hpp"
#include "astra/rcl/node.hpp"
#include "astra/rcl/publisher.hpp"
#include "astra/rcl/subscription.hpp"
#include "astra/rcl/type_support.hpp"
#include "astra/rcl/types.hpp"
#include "astra/rcl/wait_set.hpp"

#ifndef ASTRA_RCL_CYCLONEDDS_PLUGIN_PATH
#error "ASTRA_RCL_CYCLONEDDS_PLUGIN_PATH must name the plugin this build produced"
#endif

#define PING_TEXT_CAPACITY 32
#define ATTEMPTS_MAX 400
#define ATTEMPT_SLEEP_US 20000

#define CHECK(condition, ...)                                                                                          \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "c_consumer: FAILED at %s:%d: ", __FILE__, __LINE__);                                      \
            fprintf(stderr, __VA_ARGS__);                                                                              \
            fprintf(stderr, " [error state: %s]\n", astra_rcl_get_error_string());                                     \
            return 1;                                                                                                  \
        }                                                                                                              \
    }                                                                                                                  \
    while (0)

typedef struct ping_message_t
{
    int32_t sequence;
    double value;
    char text[PING_TEXT_CAPACITY];
} ping_message_t;

static bool ping_serialize(const void* message, astra_rcl_serialized_message_t* out,
                           const astra_rcl_allocator_t* allocator)
{
    void* storage = NULL;
    if (message == NULL || out == NULL || allocator == NULL)
    {
        return false;
    }
    storage = allocator->allocate(allocator->state, sizeof(ping_message_t));
    if (storage == NULL)
    {
        return false;
    }
    memcpy(storage, message, sizeof(ping_message_t));
    out->buffer = (uint8_t*)storage;
    out->size = sizeof(ping_message_t);
    out->capacity = sizeof(ping_message_t);
    return true;
}

static bool ping_deserialize(const astra_rcl_serialized_message_t* in, void* message)
{
    if (in == NULL || message == NULL)
    {
        return false;
    }
    if (in->size != sizeof(ping_message_t) || in->buffer == NULL)
    {
        return false;
    }
    memcpy(message, in->buffer, sizeof(ping_message_t));
    return true;
}

static void* ping_create(void) { return calloc(1, sizeof(ping_message_t)); }

static void ping_destroy(void* message) { free(message); }

int main(void)
{
    astra_rcl_ret_t ret = ASTRA_RCL_RET_OK;
    astra_rcl_init_options_t options;
    astra_rcl_context_t context = {0};
    astra_rcl_node_t node = {0};
    astra_rcl_publisher_t publisher = {0};
    astra_rcl_subscription_t subscription = {0};
    astra_rcl_wait_set_t wait_set = {0};
    astra_rcl_message_type_support_t type_support;
    astra_rcl_qos_t qos = astra_rcl_qos_default();
    ping_message_t outgoing;
    ping_message_t incoming;
    int sent = 0;
    int received = 0;
    int attempt = 0;

    memset(&outgoing, 0, sizeof(outgoing));
    memset(&incoming, 0, sizeof(incoming));

    memset(&type_support, 0, sizeof(type_support));
    type_support.type_name = "astra.test.cabi.Ping";
    type_support.schema_hash = "0123456789abcdef0123456789abcdef";
    type_support.serialize = &ping_serialize;
    type_support.deserialize = &ping_deserialize;
    type_support.create_message = &ping_create;
    type_support.destroy_message = &ping_destroy;
    type_support.impl = NULL;

    CHECK(astra_rcl_message_type_support_is_valid(&type_support), "the hand written type support must be accepted");

    ret = astra_rcl_init_options_init(&options);
    CHECK(ret == ASTRA_RCL_RET_OK, "init_options_init returned %s", astra_rcl_ret_to_string(ret));
    // The default backend (docs/03 D20); resolved by name, whatever path it lives at.
    options.backend_library_path = NULL;
    options.domain_id = 90;

    ret = astra_rcl_init_context(&context, &options);
    CHECK(ret == ASTRA_RCL_RET_OK, "init_context returned %s", astra_rcl_ret_to_string(ret));
    CHECK(astra_rcl_context_is_valid(&context), "the context must be valid after init");

    ret = astra_rcl_node_init(&node, "c_consumer", "/abi", &context);
    CHECK(ret == ASTRA_RCL_RET_OK, "node_init returned %s", astra_rcl_ret_to_string(ret));
    CHECK(strcmp(astra_rcl_node_get_name(&node), "c_consumer") == 0, "the node name must round trip");
    CHECK(strcmp(astra_rcl_node_get_namespace(&node), "/abi") == 0, "the node namespace must round trip");

    ret = astra_rcl_publisher_init(&publisher, &node, &type_support, "/c/abi", &qos);
    CHECK(ret == ASTRA_RCL_RET_OK, "publisher_init returned %s", astra_rcl_ret_to_string(ret));
    CHECK(strcmp(astra_rcl_publisher_get_topic_name(&publisher), "/c/abi") == 0, "the topic name must be normalized");

    ret = astra_rcl_subscription_init(&subscription, &node, &type_support, "/c/abi", &qos, 4);
    CHECK(ret == ASTRA_RCL_RET_OK, "subscription_init returned %s", astra_rcl_ret_to_string(ret));

    outgoing.sequence = 7;
    outgoing.value = 42.5;
    strcpy(outgoing.text, "hello from C");
    ret = astra_rcl_publish(&publisher, &outgoing);
    CHECK(ret == ASTRA_RCL_RET_OK, "publish returned %s", astra_rcl_ret_to_string(ret));
    ++sent;

    /* The wait set takes the context: from C it is just another opaque handle. */
    ret = astra_rcl_wait_set_init(&wait_set, &context, 1, 0);
    CHECK(ret == ASTRA_RCL_RET_OK, "wait_set_init returned %s", astra_rcl_ret_to_string(ret));
    {
        bool added = false;
        ret = astra_rcl_wait_set_add_subscription(&wait_set, &subscription, &added);
        CHECK(ret == ASTRA_RCL_RET_OK, "wait_set_add_subscription returned %s", astra_rcl_ret_to_string(ret));
        CHECK(added, "the subscription must be registered");
    }

    for (attempt = 0; attempt < ATTEMPTS_MAX; ++attempt)
    {
        bool taken = false;
        size_t ready = 0;
        ret = astra_rcl_wait(&wait_set, 50000000LL /* 50 ms */, &ready);
        CHECK(ret == ASTRA_RCL_RET_OK || ret == ASTRA_RCL_RET_TIMEOUT, "wait returned %s",
              astra_rcl_ret_to_string(ret));
        ret = astra_rcl_take(&subscription, &incoming, &taken);
        CHECK(ret == ASTRA_RCL_RET_OK, "take returned %s", astra_rcl_ret_to_string(ret));
        if (taken)
        {
            ++received;
            break;
        }
    }
    CHECK(received == 1, "the sample published from C never arrived");
    CHECK(incoming.sequence == outgoing.sequence, "sequence mismatch: %d", incoming.sequence);
    CHECK(incoming.value == outgoing.value, "value mismatch: %f", incoming.value);
    CHECK(strcmp(incoming.text, outgoing.text) == 0, "text mismatch: '%s'", incoming.text);

    ret = astra_rcl_wait_set_fini(&wait_set);
    CHECK(ret == ASTRA_RCL_RET_OK, "wait_set_fini returned %s", astra_rcl_ret_to_string(ret));
    ret = astra_rcl_subscription_fini(&subscription);
    CHECK(ret == ASTRA_RCL_RET_OK, "subscription_fini returned %s", astra_rcl_ret_to_string(ret));
    ret = astra_rcl_publisher_fini(&publisher);
    CHECK(ret == ASTRA_RCL_RET_OK, "publisher_fini returned %s", astra_rcl_ret_to_string(ret));
    ret = astra_rcl_node_fini(&node);
    CHECK(ret == ASTRA_RCL_RET_OK, "node_fini returned %s", astra_rcl_ret_to_string(ret));
    ret = astra_rcl_shutdown_context(&context);
    CHECK(ret == ASTRA_RCL_RET_OK, "shutdown_context returned %s", astra_rcl_ret_to_string(ret));
    CHECK(!astra_rcl_context_is_valid(&context), "the context must be invalid after shutdown");

    printf("c_consumer: OK (%d published, %d taken, last error '%s')\n", sent, received, astra_rcl_get_error_string());
    return 0;
}