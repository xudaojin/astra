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

"""The installed type registry as astra_rclpy reads it (docs/09-type-registry.md).

The behaviour asserted here is the one the tools already rely on: one directory per
message package, merged; a type two packages claim keeps the first and warns; a type
that is not installed is an actionable error, never a silent raw view.
"""

import json
import os
import shutil
import tempfile
import unittest
import warnings

from astra_rclpy.registry import (REGISTRY_DIR_ENV, Registry, RegistryError, RegistryNotFound,
                                 SchemaError, TypeNotInstalled, default_directories)


def _write(path, document):
    directory = os.path.dirname(path)
    if directory and not os.path.isdir(directory):
        os.makedirs(directory)
    with open(path, "w", encoding="utf-8") as handle:
        json.dump(document, handle)


def _schema(type_name, kind="struct"):
    if kind == "enum":
        return {"schema_version": 1, "type_name": type_name, "idl_file": "test.idl",
                "extensibility": "final", "fields": [], "underlying": "int32",
                "literals": [{"name": "RED", "value": 0}]}
    return {"schema_version": 1, "type_name": type_name, "idl_file": "test.idl",
            "extensibility": "appendable",
            "fields": [{"name": "value", "id": 0, "kind": "int32"}]}


class PackageRegistryTest(unittest.TestCase):
    """Two message packages under one root: the layout docs/09 section 2 describes."""

    def setUp(self):
        self.root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.root, True)
        _write(os.path.join(self.root, "package_a", "index.json"),
               {"schema_version": 1, "types": {"test::A": "test_a/test_A.json"}})
        _write(os.path.join(self.root, "package_a", "test_a", "test_A.json"),
               _schema("test::A"))
        _write(os.path.join(self.root, "package_b", "index.json"),
               {"schema_version": 1, "types": {"test::B": "test_b/test_B.json"}})
        _write(os.path.join(self.root, "package_b", "test_b", "test_B.json"),
               _schema("test::B", kind="enum"))


class RegistryMergeTest(PackageRegistryTest):

    def test_both_packages_contribute_their_types(self):
        registry = Registry([self.root])
        self.assertEqual(["test::A", "test::B"], registry.type_names())
        self.assertTrue(registry.contains("test::A"))
        self.assertEqual("[0]", json.dumps([field["id"] for field in
                                           registry.resolve("test::A")["fields"]]))

    def test_an_enumeration_resolves_with_its_literals(self):
        registry = Registry([self.root])
        schema = registry.resolve("test::B")
        self.assertTrue(schema["is_enum"] if "is_enum" in schema else "literals" in schema)
        self.assertEqual("RED", schema["literals"][0]["name"])

    def test_an_uninstalled_type_is_an_actionable_error(self):
        registry = Registry([self.root])
        with self.assertRaises(TypeNotInstalled) as raised:
            registry.resolve("test::Missing")
        message = str(raised.exception)
        self.assertIn("test::Missing", message)
        self.assertIn("not installed", message)
        self.assertIn("test::A", message, "the message lists the installed types")

    def test_a_root_without_an_index_is_reported(self):
        empty = os.path.join(self.root, "empty")
        os.makedirs(empty)
        with self.assertRaises(RegistryNotFound) as raised:
            Registry([empty])
        self.assertIn(REGISTRY_DIR_ENV, str(raised.exception))

    def test_a_schema_of_another_version_is_refused(self):
        _write(os.path.join(self.root, "package_c", "index.json"),
               {"schema_version": 1, "types": {"test::C": "test_c/test_C.json"}})
        _write(os.path.join(self.root, "package_c", "test_c", "test_C.json"),
               {"schema_version": 99, "type_name": "test::C", "fields": []})
        registry = Registry([self.root])
        with self.assertRaises(SchemaError) as raised:
            registry.resolve("test::C")
        self.assertIn("99", str(raised.exception))

    def test_a_broken_index_is_refused(self):
        _write(os.path.join(self.root, "package_d", "index.json"),
               {"schema_version": 7, "types": {}})
        with self.assertRaises(SchemaError) as raised:
            Registry([self.root])
        self.assertIn("schema_version", str(raised.exception))
        self.assertIsInstance(raised.exception, RegistryError)


class DuplicateTypeTest(unittest.TestCase):
    """A type two packages claim keeps the first and warns, docs/09 section 2."""

    def setUp(self):
        self.root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.root, True)
        for package, marker in (("first", "from-first"), ("second", "from-second")):
            _write(os.path.join(self.root, package, "index.json"),
                   {"schema_version": 1, "types": {"test::Dup": "dup/test_Dup.json"}})
            schema = _schema("test::Dup")
            schema["idl_file"] = marker
            _write(os.path.join(self.root, package, "dup", "test_Dup.json"), schema)


class DuplicateTypeBehaviourTest(DuplicateTypeTest):

    def test_the_first_package_wins_and_a_warning_is_emitted(self):
        with warnings.catch_warnings(record=True) as recorded:
            warnings.simplefilter("always")
            registry = Registry([self.root])
        messages = [str(entry.message) for entry in recorded]
        self.assertTrue(any("test::Dup" in message and "keeping the first" in message
                            for message in messages), messages)
        self.assertTrue(registry.warnings, "the registry keeps the warning for a caller")
        self.assertIn("from-first", registry.resolve("test::Dup")["idl_file"],
                      "the first package's schema is the one that survives")


class InstalledRegistryTest(unittest.TestCase):
    """The registry astra_idl_gen wrote, the one a real process reads."""

    def setUp(self):
        self.directory = os.environ.get("ASTRA_RCLPY_REGISTRY")
        if not self.directory or not os.path.isdir(self.directory):
            raise unittest.SkipTest("ASTRA_RCLPY_REGISTRY is not an installed registry tree")

    def test_the_generated_types_resolve(self):
        registry = Registry([self.directory])
        self.assertIn("astra::rclpy::test::Sample", registry.type_names())
        schema = registry.resolve("astra::rclpy::test::Sample")
        self.assertEqual("appendable", schema["extensibility"])
        names = [field["name"] for field in schema["fields"]]
        self.assertEqual("text", names[0])
        self.assertIn("note", names)

    def test_the_environment_variable_is_the_first_default_directory(self):
        previous = os.environ.get(REGISTRY_DIR_ENV)
        os.environ[REGISTRY_DIR_ENV] = self.directory
        try:
            directories = default_directories()
        finally:
            if previous is None:
                del os.environ[REGISTRY_DIR_ENV]
            else:
                os.environ[REGISTRY_DIR_ENV] = previous
        self.assertEqual(self.directory, directories[0])


if __name__ == "__main__":
    unittest.main()
