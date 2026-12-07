# ==============================================================================
# Copyright 2026 The Waytous Authors. All Rights Reserved.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# @author  xudaojin
# @email   xudaojin@waytous.com
# @date    2026-12-08
# ==============================================================================

"""The Python client of Astra: rclpy's counterpart on top of the astra_rcl C ABI.

    import astra_rclpy as astra

    astra.init(domain_id=42, backend='fastrtps')
    node = astra.create_node('talker')
    pub = node.create_publisher(Chatter, '/chatter', 10)
    pub.publish(Chatter(content='hello'))
    astra.spin(node)
    astra.shutdown()

The layers (docs/design/astra_rclpy.md section 2):

    astra_rclpy (this package)  -- the user API: Context, Node, Publisher, Spin
    astra_rcl C ABI             -- libastra_rcl.so, reached through ctypes (rcl.py)
    astra_rmw                   -- the middleware abstraction
    a DDS backend               -- cyclonedds, fastrtps

A message class is generated from an .idl by astra_idl_gen --python-out; it carries
the type name, the schema hash and the schema document, and astra_rclpy.codec turns an
instance into the bytes astra_rcl_publish_serialized() sends (section 5).

Nothing below the API layer holds a Python reference the C library could call back
into: publishing hands over bytes, receiving takes bytes, and a timer callback runs in
the executor, not inside astra_rcl (section 6).
"""

from . import rcl
from . import codec
from . import registry
from . import message
from . import qos
from . import node
from . import executor

from .codec import CodecError, DecodeError, EncodeError, UnsupportedSchema
from .executor import (Executor, ExitCode, MultiThreadedExecutor, SingleThreadedExecutor,
                       spin, spin_once)
from .message import Message, MessageTypeNotFound
from .node import (Context, GenericSubscription, Node, Publisher, Subscription, Timer,
                   TopicEndpointInfo, UnsupportedApi)
from .qos import (QoSDurabilityPolicy, QoSHistoryPolicy, QoSLivelinessPolicy, QoSProfile,
                  QoSReliabilityPolicy, qos_profile_default, qos_profile_sensor_data,
                  qos_profile_system_default)
from .registry import Registry, RegistryError, TypeNotInstalled
from .rcl import RclError, RclLibraryNotFound

__version__ = "0.1.0"

__all__ = [
    # lifecycle
    "init",
    "shutdown",
    "ok",
    "try_shutdown",
    "get_default_context",
    "create_node",
    # entities
    "Context",
    "Node",
    "Publisher",
    "Subscription",
    "GenericSubscription",
    "Timer",
    "TopicEndpointInfo",
    # execution
    "spin",
    "spin_once",
    "Executor",
    "SingleThreadedExecutor",
    "MultiThreadedExecutor",
    "ExitCode",
    # messages and their codec
    "Message",
    "MessageTypeNotFound",
    "CodecError",
    "DecodeError",
    "EncodeError",
    "UnsupportedSchema",
    # QoS
    "QoSProfile",
    "QoSHistoryPolicy",
    "QoSReliabilityPolicy",
    "QoSDurabilityPolicy",
    "QoSLivelinessPolicy",
    "qos_profile_default",
    "qos_profile_sensor_data",
    "qos_profile_system_default",
    # type registry and errors
    "Registry",
    "RegistryError",
    "TypeNotInstalled",
    "RclError",
    "RclLibraryNotFound",
    "UnsupportedApi",
    # submodules, for the parts a user reaches into directly
    "rcl",
    "codec",
    "registry",
    "message",
    "qos",
    "node",
    "executor",
    "__version__",
]

#: The process default context astra.init() created, if any.
_default_context = None


def init(args=None, *, domain_id=0, backend=None, backend_library_path=None):
    """Initialize the default context and return it (rclpy.init()).

    args is accepted for rclpy compatibility and ignored: Astra's runtime takes no
    command line arguments of its own (a program that has them parses them itself).
    Calling init() twice returns the context that is already there, so a test that
    imports a helper which calls it cannot break the process (section 3).
    """
    del args
    global _default_context
    if _default_context is not None and _default_context.ok:
        return _default_context
    _default_context = Context(domain_id=domain_id, backend=backend,
                               backend_library_path=backend_library_path)
    return _default_context


def try_shutdown():
    """Shut the default context down if there is one; a second call is a no-op."""
    global _default_context
    if _default_context is not None:
        _default_context.shutdown()
        _default_context = None


def shutdown():
    """Shut the default context down (rclpy.shutdown()); idempotent."""
    try_shutdown()


def ok():
    """True while the default context may be used (rclpy.ok())."""
    return _default_context is not None and _default_context.ok


def get_default_context():
    """The context astra.init() created, or None when init() was never called."""
    return _default_context


def create_node(name, namespace="/", context=None):
    """A node of context (rclpy.create_node()); the default context when it is omitted."""
    owner = context
    if owner is None:
        owner = _default_context
    if owner is None:
        raise RuntimeError(
            "astra_rclpy is not initialized: call astra_rclpy.init() first, or pass a "
            "Context (every context is independent, docs/design/astra_rclpy.md section 3)")
    return owner.create_node(name, namespace)
