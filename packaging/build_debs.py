#!/usr/bin/env python3
"""/******************************************************************************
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

Build one Debian package per Astra module plus the "astra" metapackage.

Layout produced under --output-dir:

    <package>-<version>-<timestamp>_<codename>_<arch>.deb

where <package> is "astra-<module>" for a module and "astra" for the metapackage,
e.g.

    astra-rcutils-0.1.0-20261204135633_noble_amd64.deb
    astra-0.1.0-20261204135633_noble_amd64.deb

The Debian control field keeps a valid version string ("<version>-<timestamp>");
the timestamp and the codename live in the file name, as requested.

Each module is staged through its install COMPONENT (see astra_add_module), so the
package contents are exactly what the module installs -- no hand-maintained lists.
Dependencies are derived from the staged binaries: DT_NEEDED entries that point at
another libastra_*.so become an inter-package dependency, everything else is mapped
back to its Debian package with "dpkg -S".
"""

import argparse
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

MODULE_DIRS = [
    "astra_cyclonedds",
    "astra_fastdds",
    "astra_rcutils",
    "astra_rcpputils",
    "astra_logging",
    "astra_clock",
    "astra_idl",
    "astra_typesupport",
    "astra_rmw",
    "astra_rmw_cyclonedds_cpp",
    "astra_rmw_fastrtps_cpp",
    "astra_rcl",
    "astra_rclcpp",
    "astra_rclpy",
    "astra_parameters",
    "astra_components",
    "astra_tools",
    "astra_common_interfaces",
    "examples",
]

# One module directory may stage more than one install COMPONENT: astra_common_interfaces
# holds the ten message packages of the ROS 2 common_interfaces catalogue, and each one is
# its own .deb (docs/design/astra_common_interfaces.md section 6). A module that is not
# listed here stages exactly one component, the one astra_add_module() created.
MODULE_COMPONENTS = {
    "astra_common_interfaces": [
        "astra_builtin_interfaces",
        "astra_std_msgs",
        "astra_geometry_msgs",
        "astra_sensor_msgs",
        "astra_nav_msgs",
        "astra_stereo_msgs",
        "astra_trajectory_msgs",
        "astra_visualization_msgs",
        "astra_shape_msgs",
        "astra_diagnostic_msgs",
    ],
}

MAINTAINER = "xudaojin <xudaojin@waytous.com>"

# These packages ship headers together with the libraries, so a consumer compiles
# against them and needs the matching -dev packages. DT_NEEDED cannot see that (a
# header-only dependency leaves no trace in the ELF), hence the explicit table.
# Modules whose code is pure Python leave no DT_NEEDED entry, so their runtime
# dependency on another astra package cannot be derived from the ELF files.
# A pure Python module leaves no DT_NEEDED entry, so its runtime dependency on another
# astra package cannot be derived from the ELF files. Package names use dashes.
RUNTIME_DEPENDS = {
    "astra_tools": ["astra-rclpy"],
    # The message packages of astra_common_interfaces (docs/design/astra_common_interfaces.md
    # section 6). A package whose generated headers include another package's generated
    # headers cannot express that in the ELF: the header is compiled against, not linked
    # against, so a consumer of std_msgs/msg/header.hpp needs builtin_interfaces/msg/time.hpp
    # to be installed even where DT_NEEDED says nothing. The dependency chain of the
    # catalogue is builtin_interfaces <- std_msgs <- geometry_msgs <- sensor_msgs/nav_msgs,
    # and the five packages that came after it hang off the same chain. Each list below is
    # the .idl include closure of that package, not a guess: every cross package
    # #include multiplies into one entry (docs/design/astra_common_interfaces.md section 4).
    "astra_std_msgs": ["astra-builtin-interfaces"],
    "astra_geometry_msgs": ["astra-std-msgs", "astra-builtin-interfaces"],
    "astra_sensor_msgs": ["astra-std-msgs", "astra-geometry-msgs", "astra-builtin-interfaces"],
    "astra_nav_msgs": ["astra-std-msgs", "astra-geometry-msgs", "astra-builtin-interfaces"],
    # DisparityImage imports Header, Image and RegionOfInterest, so std_msgs and sensor_msgs,
    # and thereby builtin_interfaces through Header's stamp.
    "astra_stereo_msgs": ["astra-std-msgs", "astra-sensor-msgs", "astra-builtin-interfaces"],
    # JointTrajectory imports Header, MultiDOFJointTrajectoryPoint imports Transform and
    # Twist, and every point imports Duration.
    "astra_trajectory_msgs": [
        "astra-std-msgs",
        "astra-geometry-msgs",
        "astra-builtin-interfaces",
    ],
    # Marker and ImageMarker import Header/ColorRGBA, Pose/Point/Vector3/Quaternion,
    # CompressedImage and Duration.
    "astra_visualization_msgs": [
        "astra-std-msgs",
        "astra-geometry-msgs",
        "astra-sensor-msgs",
        "astra-builtin-interfaces",
    ],
    # Mesh imports Point, SolidPrimitive imports Polygon: geometry_msgs, and through it
    # builtin_interfaces. Nothing of shape_msgs imports std_msgs.
    "astra_shape_msgs": ["astra-geometry-msgs", "astra-builtin-interfaces"],
    # DiagnosticArray imports Header only: std_msgs, and through it builtin_interfaces.
    "astra_diagnostic_msgs": ["astra-std-msgs", "astra-builtin-interfaces"],
}
# No package needs an external -dev package any more: the protobuf entries
# (libprotobuf-dev, protobuf-compiler) went away with the protobuf path itself
# (docs/03-decisions.md D22). The table stays as the place a future external
# build dependency has to be declared in, next to RUNTIME_DEPENDS below.
BUILD_DEPENDS = {}
DESCRIPTIONS = {
    "astra_rclpy": "Python client library (rclpy-shaped API over the astra_rcl C ABI)",
    "astra_rcutils": "C foundation layer: allocator, error state, strings, files, time",
    "astra_rcpputils": "C++ helpers: scope guard, strings, files, shared library, exceptions",
    "astra_logging": "Logging: level filtering, sinks, asynchronous backend, rotating files",
    "astra_clock": "Time abstraction: system/steady/simulation clocks with jump events",
    "astra_idl": "Build-time code generation: .idl -> types, schema tables and type registry",
    "astra_typesupport": "Runtime type support: registry, schema hash, XCDR1 (de)serialization",
    "astra_rmw": "Communication abstraction: participant/publisher/subscription/QoS/wait set",
    "astra_cyclonedds": "Vendored Cyclone DDS (find_package(cyclone_dds))",
    "astra_fastdds": "Vendored Fast DDS (find_package(fast_dds))",
    "astra_rmw_cyclonedds_cpp": "Cyclone DDS backend for the Astra RMW interface",
    "astra_rmw_fastrtps_cpp": "Fast DDS backend for the Astra RMW interface",
    "astra_rcl": "C runtime: context/node/publisher/subscription/timer/wait set over RMW",
    "astra_rclcpp": "C++ client API: Node, Publisher<T>, Subscription<T>, executors, intra-process",
    "astra_parameters": "Node parameter system: declare/get/set, on-set callbacks, events, YAML subset",
    "astra_components": "Component system: registry, dynamic loading, lifecycle, container",
    "astra_tools": "Command line and diagnostics tools",
    "astra_builtin_interfaces": "Message package: builtin_interfaces/msg Duration and Time (ROS 2 counterpart)",
    "astra_std_msgs": "Message package: the 30 std_msgs/msg messages (ROS 2 counterpart, ten escaped)",
    "astra_geometry_msgs": "Message package: the 33 geometry_msgs/msg messages (ROS 2 counterpart)",
    "astra_sensor_msgs": "Message package: the 27 sensor_msgs/msg messages (ROS 2 counterpart)",
    "astra_nav_msgs": "Message package: the 8 nav_msgs/msg messages (ROS 2 counterpart)",
    "astra_stereo_msgs": "Message package: stereo_msgs/msg DisparityImage (ROS 2 counterpart)",
    "astra_trajectory_msgs": "Message package: the 4 trajectory_msgs/msg messages (ROS 2 counterpart)",
    "astra_visualization_msgs": (
        "Message package: the 12 visualization_msgs/msg messages (ROS 2 counterpart)"
    ),
    "astra_shape_msgs": "Message package: the 4 shape_msgs/msg messages (ROS 2 counterpart)",
    "astra_diagnostic_msgs": "Message package: the 3 diagnostic_msgs/msg messages (ROS 2 counterpart)",
    "examples": "Astra example nodes (publisher/subscriber, README snippet, external consumer)",
}


def run(command, **kwargs):
    return subprocess.run(command, check=True, capture_output=True, text=True, **kwargs)


def module_to_package(module):
    """astra_rmw_cyclonedds_cpp -> astra-rmw-cyclonedds-cpp"""
    return module.replace("_", "-")


def stage_component(build_dir, component, destdir):
    """Install one COMPONENT under @p destdir; return the staged file paths.

    DESTDIR (not --prefix) is used on purpose: it keeps the configured install
    prefix in the paths, so the tree is "what the .deb root must look like".
    With --prefix the files would land in <destdir>/lib instead of <destdir>/usr/lib.
    """
    environment = dict(os.environ)
    environment["DESTDIR"] = str(destdir)
    result = subprocess.run(
        ["cmake", "--install", str(build_dir), "--component", component],
        capture_output=True,
        text=True,
        env=environment,
    )
    if result.returncode != 0:
        raise RuntimeError(f"cmake --install --component {component} failed:\n{result.stderr}")
    files = []
    for path in pathlib.Path(destdir).rglob("*"):
        if path.is_file() or path.is_symlink():
            files.append(path)
    return files


def elf_needed(path):
    """DT_NEEDED entries of @p path, or [] when it is not an ELF file."""
    try:
        with open(path, "rb") as handle:
            if handle.read(4) != b"\x7fELF":
                return []
    except OSError:
        return []
    result = subprocess.run(["objdump", "-p", str(path)], capture_output=True, text=True)
    if result.returncode != 0:
        return []
    needed = []
    for line in result.stdout.splitlines():
        marker = "NEEDED"
        if marker in line:
            needed.append(line.split(marker, 1)[1].strip())
    return needed


def library_paths(names):
    """Resolve shared library names to files with ldconfig -p."""
    wanted = set(names)
    resolved = {}
    result = subprocess.run(["ldconfig", "-p"], capture_output=True, text=True)
    for line in result.stdout.splitlines():
        if "=>" not in line:
            continue
        left, right = line.split("=>", 1)
        soname = left.strip().split(" ")[0]
        if soname in wanted and soname not in resolved:
            resolved[soname] = right.strip()
    return resolved


def package_owning(path):
    """Debian package that ships @p path (dpkg -S), or None.

    dpkg records the real file (/usr/lib/.../libfoo.so.1.2.3), while ldconfig
    reports the soname path and often the /lib -> /usr/lib alias, so both the
    resolved file and the /usr-prefixed variant are tried.
    """
    candidates = [str(path)]
    resolved = str(pathlib.Path(path).resolve())
    if resolved != str(path):
        candidates.append(resolved)
    if str(path).startswith("/lib/"):
        candidates.append("/usr" + str(path))
    for candidate in candidates:
        result = subprocess.run(["dpkg", "-S", candidate], capture_output=True, text=True)
        if result.returncode != 0 or not result.stdout.strip():
            continue
        first = result.stdout.splitlines()[0]
        return first.split(":", 1)[0].strip()
    return None


def system_dependencies(files, own_libraries, own_packages):
    """Debian packages needed by the ELF files in @p files, excluding our own."""
    needed = set()
    for path in files:
        needed.update(elf_needed(path))
    externals = {name for name in needed if name not in own_libraries}
    resolved = library_paths(externals)
    dependencies = set()
    for _, library in resolved.items():
        owner = package_owning(library)
        if owner and owner not in own_packages:
            dependencies.add(owner)
    return sorted(dependencies)


def astra_dependencies(files, own_libraries, library_to_package, own_package):
    """Inter-package dependencies: libastra_x.so -> astra-x."""
    dependencies = set()
    for path in files:
        for name in elf_needed(path):
            if name in own_libraries:
                continue
            package = library_to_package.get(name)
            if package and package != own_package:
                dependencies.add(package)
    return sorted(dependencies)


def write_control(package_dir, fields):
    debian = package_dir / "DEBIAN"
    debian.mkdir(parents=True, exist_ok=True)
    lines = []
    for key, value in fields.items():
        if key == "Description":
            lines.append(f"Description: {value[0]}")
            for extra in value[1:]:
                lines.append(f" {extra}" if extra else " .")
        else:
            lines.append(f"{key}: {value}")
    (debian / "control").write_text("\n".join(lines) + "\n")


def build_package(package, version, description, files, stage_prefix, staging_root, output_dir, filename, depends):
    package_dir = staging_root / package
    if package_dir.exists():
        shutil.rmtree(package_dir)
    package_dir.mkdir(parents=True)

    for source in files:
        relative = source.relative_to(stage_prefix)
        target = package_dir / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target, follow_symlinks=False)

    fields = {
        "Package": package,
        "Version": version,
        "Architecture": ARCH,
        "Maintainer": MAINTAINER,
        "Section": "libs",
        "Priority": "optional",
        "Description": description,
    }
    if depends:
        fields["Depends"] = ", ".join(depends)
    write_control(package_dir, fields)

    target_deb = output_dir / filename
    run(["dpkg-deb", "--root-owner-group", "--build", str(package_dir), str(target_deb)])
    return target_deb


def main():
    parser = argparse.ArgumentParser(description="Build Astra Debian packages")
    parser.add_argument("--build-dir", required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--timestamp", default=os.environ.get("ASTRA_BUILD_TIMESTAMP") or STAMP)
    parser.add_argument("--codename", default=CODENAME)
    parser.add_argument("--output-dir", default=None)
    parser.add_argument("--source-dir", default=pathlib.Path(__file__).resolve().parent.parent)
    arguments = parser.parse_args()

    build_dir = pathlib.Path(arguments.build_dir).resolve()
    cache = build_dir / "CMakeCache.txt"
    if cache.exists():
        for line in cache.read_text().splitlines():
            if line.startswith("CMAKE_INSTALL_PREFIX:"):
                prefix = line.split("=", 1)[1].strip()
                if prefix not in ("/usr", "/opt/astra"):
                    print(
                        f"warning: build was configured with CMAKE_INSTALL_PREFIX={prefix}; "
                        "Astra installs to /opt/astra by default (configure with "
                        "-DCMAKE_INSTALL_PREFIX=/opt/astra), otherwise the .deb mirrors that odd prefix",
                        file=sys.stderr,
                    )
                break
    source_dir = pathlib.Path(arguments.source_dir).resolve()
    output_dir = pathlib.Path(arguments.output_dir or (build_dir / "distribution")).resolve()
    output_dir.mkdir(parents=True, exist_ok=True)

    control_version = f"{arguments.version}-{arguments.timestamp}"
    suffix = f"-{arguments.version}-{arguments.timestamp}_{arguments.codename}_{ARCH}.deb"

    staging_root = pathlib.Path(tempfile.mkdtemp(prefix="astra-debs-"))
    staged = {}
    try:
        for module in MODULE_DIRS:
            if not (source_dir / module / "CMakeLists.txt").exists():
                continue
            for component in MODULE_COMPONENTS.get(module, [module]):
                prefix = staging_root / "__stage__" / component
                prefix.mkdir(parents=True, exist_ok=True)
                try:
                    files = stage_component(build_dir, component, prefix)
                except RuntimeError as error:
                    print(f"skip {component}: {error}", file=sys.stderr)
                    continue
                if not files:
                    continue
                staged[component] = files

        # Map every libastra_*.so to the package that ships it. The staging key is the
        # install COMPONENT, and the package name follows from it, so a library that
        # belongs to a message package maps to that package and not to the module.
        library_to_package = {}
        for component, files in staged.items():
            for path in files:
                if ".so" in path.name:
                    library_to_package[path.name] = module_to_package(component)
        own_packages = {module_to_package(component) for component in staged}

        built = []
        module_packages = []
        for component, files in staged.items():
            package = module_to_package(component)
            module_packages.append(package)
            depends = astra_dependencies(files, set(), library_to_package, package)
            depends += system_dependencies(files, set(library_to_package), own_packages | {package})
            depends += BUILD_DEPENDS.get(component, [])
            depends += RUNTIME_DEPENDS.get(component, [])
            description = DESCRIPTIONS.get(component, f"Astra module {component}")
            built.append(
                build_package(
                    package,
                    control_version,
                    [description, "", f"Astra module package ({component})."],
                    files,
                    staging_root / "__stage__" / component,
                    staging_root,
                    output_dir,
                    package + suffix,
                    sorted(set(depends)),
                )
            )

        # Metapackage: the CMake package files plus one dependency per module.
        meta_prefix = staging_root / "__stage__" / "meta"
        meta_prefix.mkdir(parents=True, exist_ok=True)
        meta_files = stage_component(build_dir, "astra", meta_prefix)
        meta_depends = sorted(module_packages)
        built.append(
            build_package(
                "astra",
                control_version,
                ["Astra middleware (metapackage)", "", "Installs every Astra module."],
                meta_files,
                meta_prefix,
                staging_root,
                output_dir,
                "astra" + suffix,
                meta_depends,
            )
        )

        print(f"{len(built)} package(s) written to {output_dir}")
        for path in built:
            info = run(["dpkg-deb", "-f", str(path), "Package", "Version", "Depends"])
            summary = " ".join(line.strip() for line in info.stdout.splitlines())
            print(f"  {path.name}")
            print(f"    {summary}")
    finally:
        shutil.rmtree(staging_root, ignore_errors=True)


STAMP = subprocess.run(["date", "-u", "+%Y%m%d%H%M%S"], capture_output=True, text=True).stdout.strip()
ARCH = subprocess.run(["dpkg", "--print-architecture"], capture_output=True, text=True).stdout.strip()
CODENAME = (
    subprocess.run(["lsb_release", "-cs"], capture_output=True, text=True).stdout.strip() or "unknown"
)

if __name__ == "__main__":
    main()
