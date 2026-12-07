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
# @date    2026-12-07
# ==============================================================================

"""The installed type registry (docs/09-type-registry.md).

The registry is what makes a type decodable without linking it: astra_idl
installs one JSON file per type plus an index under share/astra/types, and every
process (this package included) reads the same projection of the same TypeModel
the C++ codec is driven by.

The layout is one directory per message package, so two packages never overwrite
each other's index:

    <prefix>/share/astra/types/<package>/index.json
    <prefix>/share/astra/types/<package>/<idl-stem>/<mangled>.json

A registry root is therefore loaded by scanning every <directory>/*/index.json
and merging the type maps of all of them. The single index.json at the root of a
root directory is still read, for a tree installed before the layout changed, but
nothing depends on it.

This file reads that format and nothing else. It imports no other module of this
package, so it can be lifted into a standalone package without editing it.
"""

import json
import os
import warnings

__all__ = [
    "REGISTRY_DIR_ENV",
    "SCHEMA_VERSION",
    "RegistryError",
    "RegistryNotFound",
    "TypeNotInstalled",
    "SchemaError",
    "Registry",
    "default_directories",
]

#: The only registry version this reader understands (docs/09 section 2).
SCHEMA_VERSION = 1

#: Environment variable that overrides every default registry directory.
REGISTRY_DIR_ENV = "ASTRA_TYPE_REGISTRY_DIR"

_INDEX_FILE = "index.json"


class RegistryError(RuntimeError):
    """Base class of every registry failure."""


class RegistryNotFound(RegistryError):
    """No directory carries an index.json."""


class TypeNotInstalled(RegistryError):
    """The registry is there but it does not describe the type asked about.

    The wording is the actionable one docs/09 section 4.3 asks for: the type is
    not installed and the fallback is the raw view, never a silent one.
    """

    def __init__(self, type_name, known):
        self.type_name = type_name
        self.known = known
        hint = ("the type registry has no schema for '%s': the message package that ships it "
                "is not installed (or is older than the data on the topic); pass --raw to see "
                "the payload bytes instead" % type_name)
        if known:
            hint += " (installed types: %s)" % ", ".join(known)
        super().__init__(hint)


class SchemaError(RegistryError):
    """A registry file exists but is not a usable schema."""


def default_directories():
    """The registry roots of this process, most specific first.

    ASTRA_TYPE_REGISTRY_DIR wins; otherwise every ancestor of this file that
    carries share/astra/types (the install prefix of the tools), then the two
    conventional prefixes of a system installation.
    """
    directories = []
    override = os.environ.get(REGISTRY_DIR_ENV)
    if override:
        directories.extend(part for part in override.split(os.pathsep) if part)
    here = os.path.dirname(os.path.abspath(__file__))
    for _ in range(8):
        directories.append(os.path.join(here, "share", "astra", "types"))
        parent = os.path.dirname(here)
        if parent == here:
            break
        here = parent
    directories.append("/usr/share/astra/types")
    directories.append("/usr/local/share/astra/types")
    return directories


class Registry(object):
    """Read only view of the installed type registries of this process.

    Loading merges the index of every message package under every root. A type
    name that two packages claim keeps the first one and warns, because silently
    replacing a type is exactly how a decoder starts printing plausible numbers
    for the wrong type.

    lookup is lazy and cached per type, so a decoder that resolves a nested type
    on every sample pays for one file read per type per process.
    """

    def __init__(self, directories=None):
        self._directories = list(directories) if directories else default_directories()
        self._types = {}
        self._cache = {}
        self.warnings = []
        self._load()

    # -- locating ---------------------------------------------------------

    def _load(self):
        found = False
        for root in self._directories:
            if not os.path.isdir(root):
                continue
            for index_path, base in self._index_files(root):
                found = True
                self._merge(index_path, base)
        if not found:
            raise RegistryNotFound(
                "no type registry found (no %s under any root); install the message packages, "
                "or point %s at a registry root. Looked in: %s"
                % (_INDEX_FILE, REGISTRY_DIR_ENV, ", ".join(self._directories)))

    @staticmethod
    def _index_files(root):
        """(index path, base directory of its relative paths) for one root.

        One directory per message package is the layout; the index directly in
        the root is the older one and is read last so a package always wins.
        """
        entries = []
        try:
            names = sorted(os.listdir(root))
        except OSError:
            return entries
        for name in names:
            package = os.path.join(root, name)
            candidate = os.path.join(package, _INDEX_FILE)
            if os.path.isdir(package) and os.path.isfile(candidate):
                entries.append((candidate, package))
        legacy = os.path.join(root, _INDEX_FILE)
        if os.path.isfile(legacy):
            entries.append((legacy, root))
        return entries

    def _merge(self, index_path, base):
        try:
            with open(index_path, "r", encoding="utf-8") as handle:
                index = json.load(handle)
        except (OSError, ValueError) as failure:
            raise SchemaError("cannot read %s: %s" % (index_path, failure))
        for type_name, relative in self._validate_index(index, index_path).items():
            if not isinstance(relative, str) or not relative:
                raise SchemaError("%s: the entry of '%s' is not a path" % (index_path, type_name))
            if type_name in self._types:
                message = ("type '%s' is described by %s and by %s; keeping the first and "
                           "ignoring the second" % (type_name, self._types[type_name][0],
                                                    index_path))
                self.warnings.append(message)
                warnings.warn(message)
                continue
            self._types[type_name] = (index_path, os.path.join(base, relative))

    @staticmethod
    def _validate_index(index, path):
        if not isinstance(index, dict):
            raise SchemaError("%s is not a JSON object" % path)
        version = index.get("schema_version")
        if version != SCHEMA_VERSION:
            raise SchemaError(
                "%s declares schema_version %r; this reader understands %d"
                % (path, version, SCHEMA_VERSION))
        types = index.get("types")
        if not isinstance(types, dict):
            raise SchemaError("%s carries no 'types' object" % path)
        return types

    @property
    def directories(self):
        """The roots this registry was loaded from."""
        return list(self._directories)

    @property
    def index_files(self):
        """The index files that contributed a type, in load order."""
        seen = []
        for index_path, _ in self._types.values():
            if index_path not in seen:
                seen.append(index_path)
        return seen

    # -- queries ----------------------------------------------------------

    def type_names(self):
        """Every type name the merged index lists, sorted."""
        return sorted(self._types)

    def contains(self, type_name):
        return type_name in self._types

    def resolve(self, type_name):
        """The per type schema of type_name, as the JSON document declares it.

        Cached: one file read per type per process. Raises TypeNotInstalled when
        no index lists the type and SchemaError when the file is not a schema of
        this version.
        """
        if type_name in self._cache:
            return self._cache[type_name]
        entry = self._types.get(type_name)
        if entry is None:
            raise TypeNotInstalled(type_name, self.type_names())
        path = entry[1]
        try:
            with open(path, "r", encoding="utf-8") as handle:
                schema = json.load(handle)
        except (OSError, ValueError) as failure:
            raise SchemaError("cannot read %s for '%s': %s" % (path, type_name, failure))
        if not isinstance(schema, dict):
            raise SchemaError("%s is not a JSON object" % path)
        version = schema.get("schema_version")
        if version != SCHEMA_VERSION:
            raise SchemaError(
                "%s declares schema_version %r; this reader understands %d"
                % (path, version, SCHEMA_VERSION))
        declared = schema.get("type_name")
        if declared not in (None, type_name):
            raise SchemaError(
                "%s calls itself '%s' while the index lists it as '%s'"
                % (path, declared, type_name))
        is_enum = schema.get("is_enum")
        if is_enum is None:
            is_enum = "literals" in schema
        if not is_enum and not isinstance(schema.get("fields"), list):
            raise SchemaError("%s carries neither 'fields' nor an enumeration" % path)
        self._cache[type_name] = schema
        return schema
