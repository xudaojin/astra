# astra_common_interfaces: the ROS 2 common_interfaces message catalogue of this tree
# (docs/design/astra_common_interfaces.md).
#
# One module directory holds ten message packages, the way ros2/common_interfaces does:
#
#   builtin_interfaces/msg/*.idl    2 messages   -> astra-builtin-interfaces.deb
#   std_msgs/msg/*.idl             30 messages   -> astra-std-msgs.deb
#   geometry_msgs/msg/*.idl        33 messages   -> astra-geometry-msgs.deb
#   sensor_msgs/msg/*.idl          27 messages   -> astra-sensor-msgs.deb
#   nav_msgs/msg/*.idl              8 messages   -> astra-nav-msgs.deb
#   stereo_msgs/msg/*.idl           1 message    -> astra-stereo-msgs.deb
#   trajectory_msgs/msg/*.idl       4 messages   -> astra-trajectory-msgs.deb
#   visualization_msgs/msg/*.idl   12 messages   -> astra-visualization-msgs.deb
#   shape_msgs/msg/*.idl            4 messages   -> astra-shape-msgs.deb
#   diagnostic_msgs/msg/*.idl       3 messages   -> astra-diagnostic-msgs.deb
#
# Everything the catalogue ships is generated: the C++ structs, the schema tables, the
# XCDR1 type support bridge, the dds_topic_descriptor_t of every type, the type registry and
# the Python message classes (docs/07-idl-first-roadmap.md, docs/09-type-registry.md,
# docs/design/astra_rclpy.md section 5). This module adds no hand written codec and no hand
# written type.
#
# Python: each package also installs share/astra/python/<package>/, so a user of the
# Python client writes "from std_msgs.msg import Header" exactly as with ROS 2
# (docs/06-install-layout.md section 6.1, docs/design/astra_common_interfaces.md section 5.1).
#
# Why the packages are created here instead of through astra_add_module(): that helper
# installs one target's library and include/ directory under one COMPONENT, i.e. one .deb
# per directory. Five packages share this directory, so each one carries its own COMPONENT
# (astra_<package>) and ships only its own library, its own generated headers and its own
# registry; the shape of the install rules below is the one astra_add_module would emit.
# The CMake target of a package is "astra_common_interfaces__<package>" (one module,
# several packages), its in-tree user facing name is astra::<package> (astra::std_msgs),
# which is also the name it exports, and its .deb is astra-<package-with-dashes>.

if (NOT COMMAND astra_target_defaults OR NOT COMMAND astra_add_test)
    message(FATAL_ERROR "astra_common_interfaces: include astra_module.cmake first")
endif ()
if (NOT COMMAND astra_generate_idl_types)
    message(FATAL_ERROR
        "astra_common_interfaces: astra_generate_idl_types is missing; astra_idl must be configured first")
endif ()

# One message package of the module.
#
#   astra_common_interfaces_package(PACKAGE std_msgs
#                                   UPSTREAM astra_common_interfaces__builtin_interfaces)
#
# The .idl inputs are globbed from <package>/msg/: they are source tree files, one per
# message, so the glob is the package's message list and nothing else. The *install* list
# of generated headers is the namespace directory of this package alone (<package>/msg),
# never the whole generation directory, because that one also holds the headers of the
# types this package imports -- those belong to the package that declares them (a
# directory-wide install would put the same header into two .debs).
function(astra_common_interfaces_package)
    cmake_parse_arguments(ARG "" "PACKAGE" "UPSTREAM" ${ARGN})
    if (NOT ARG_PACKAGE)
        message(FATAL_ERROR "astra_common_interfaces_package: PACKAGE is required")
    endif ()

    set(_target "astra_common_interfaces__${ARG_PACKAGE}")
    # The generation directory astra_generate_idl_types() writes into (one per target).
    set(_gen "${CMAKE_CURRENT_BINARY_DIR}/astra_generated_idl/${_target}")

    file(GLOB _idls "${CMAKE_CURRENT_SOURCE_DIR}/${ARG_PACKAGE}/msg/*.idl")
    list(SORT _idls)
    if (NOT _idls)
        message(FATAL_ERROR "astra_common_interfaces: ${ARG_PACKAGE}/msg/ holds no .idl file")
    endif ()

    # No source files of our own: the generated tables, bridges and DDS descriptors are
    # the whole library, and astra_generate_idl_types() attaches them below.
    add_library(${_target} SHARED)
    astra_target_defaults(${_target})
    target_link_libraries(${_target} PUBLIC astra::idl)

    # EXPORT_NAME is the short name an installed consumer links: astra::std_msgs, the same
    # spelling the in-tree alias has, so a consumer never sees the module/package split.
    set_target_properties(${_target} PROPERTIES
        EXPORT_NAME ${ARG_PACKAGE}
        BUILD_RPATH "\$ORIGIN;\$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"
        INSTALL_RPATH "\$ORIGIN;\$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
    add_library(astra::${ARG_PACKAGE} ALIAS ${_target})
    target_include_directories(${_target}
        PUBLIC
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")

    # The top level file installs astraTargets.cmake only when a module exported a target;
    # this directory exports five, and it creates them itself (see the comment above), so
    # the flag is set here instead of inside astra_add_module().
    set(ASTRA_TARGETS_EXPORT_NONEMPTY TRUE CACHE INTERNAL "astra: at least one module exports targets")

    # One COMPONENT per package: CPackDeb stages it into one .deb (packaging/cpack.cmake).
    install(TARGETS ${_target} EXPORT astraTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT astra_${ARG_PACKAGE}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT astra_${ARG_PACKAGE}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT astra_${ARG_PACKAGE})

    # INCLUDE_DIRS is the module root: every .idl of this catalogue spells a reference the
    # way ROS 2 does, as #include "<package>/msg/<Type>.idl", which only resolves when the
    # directory that holds all five package directories is on the -I list of the generator
    # and of idlc. UPSTREAM (IDL_DEPENDS) contributes the same root for another module and
    # is what carries a cross package import: the -I list, the generated header directory,
    # the link and the build order (cmake/astra_generate_idl_types.cmake).
    astra_generate_idl_types(TARGET ${_target}
        IDLS ${_idls}
        INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
        IDL_DEPENDS ${ARG_UPSTREAM}
        PACKAGE ${ARG_PACKAGE}
        INSTALL_REGISTRY
        # The registry of a package ships in that package's .deb, never in astra-idl's.
        REGISTRY_COMPONENT astra_${ARG_PACKAGE}
        # The generated headers of this package, installed with the layout of the type
        # names: <prefix>/include/std_msgs/msg/header.hpp, which is what a consumer of
        # this package writes in its own source (docs/08-type-model.md).
        INSTALL_HEADERS ${ARG_PACKAGE}/msg
        HEADER_COMPONENT astra_${ARG_PACKAGE}
        TYPE_SUPPORT_BRIDGE
        # The Python interface of this package (docs/design/astra_rclpy.md section 5):
        # share/astra/python/<package>/msg/__init__.py, one class per message, written by
        # the same generator run as the C++ types. A type this package only imports is not
        # generated again -- the module takes that class from the module of the package
        # that declares it -- and the files ship in this package's .deb, never in astra-idl.
        PYTHON_PACKAGE ${ARG_PACKAGE}
        PYTHON_COMPONENT astra_${ARG_PACKAGE})

    # idlc writes one flat pair per input .idl (dds/<stem>.{c,h}), but the #include it emits
    # keeps the spelling of the .idl: std_msgs/msg/Header.idl becomes an #include of
    # "std_msgs/msg/Header.h". The generated C of a package therefore needs an include root
    # whose layout mirrors the module, <root>/<package>/msg/<stem>.h. One root serves the five
    # packages; a symlink per message points at the file idlc writes, so nothing is copied and
    # the compiler reads the file the build produced instead of one _types.cc includes.
    set(_dds_include "${CMAKE_CURRENT_BINARY_DIR}/dds_include")
    foreach (_idl IN LISTS _idls)
        get_filename_component(_stem "${_idl}" NAME_WE)
        file(MAKE_DIRECTORY "${_dds_include}/${ARG_PACKAGE}/msg")
        file(REMOVE "${_dds_include}/${ARG_PACKAGE}/msg/${_stem}.h")
        file(CREATE_LINK "${_gen}/dds/${_stem}.h"
            "${_dds_include}/${ARG_PACKAGE}/msg/${_stem}.h" SYMBOLIC)
    endforeach ()
    target_include_directories(${_target} SYSTEM PRIVATE "${_dds_include}")

    # Two of the include directories the generator attaches are build tree details. Leaving
    # them in the interface would write this machine's build directory into the installed
    # astraTargets.cmake, and the vendored Cyclone path is not this package's interface
    # either (the generated header only forward declares dds_topic_descriptor). The
    # BUILD_INTERFACE copy keeps an in-tree consumer working.
    get_target_property(_includes ${_target} INTERFACE_INCLUDE_DIRECTORIES)
    list(FILTER _includes EXCLUDE REGEX "astra_generated_idl/${_target}")
    list(FILTER _includes EXCLUDE REGEX "TARGET_PROPERTY:(cyclone_dds|CycloneDDS)")
    set_property(TARGET ${_target} PROPERTY INTERFACE_INCLUDE_DIRECTORIES
        ${_includes}
        "$<BUILD_INTERFACE:${_gen}>")

    # A SYSTEM include directory lands in INTERFACE_SYSTEM_INCLUDE_DIRECTORIES instead, so
    # that property needs the same two filters: it carries the generation directory's dds/
    # and a reference to the vendored Cyclone target, and either one makes a consumer's
    # find_package(astra) fail.
    get_target_property(_system_includes ${_target} INTERFACE_SYSTEM_INCLUDE_DIRECTORIES)
    if (_system_includes)
        list(FILTER _system_includes EXCLUDE REGEX "astra_generated_idl/${_target}")
        list(FILTER _system_includes EXCLUDE REGEX "TARGET_PROPERTY:(cyclone_dds|CycloneDDS)")
        set_property(TARGET ${_target} PROPERTY INTERFACE_SYSTEM_INCLUDE_DIRECTORIES
            ${_system_includes})
    endif ()

    # The DDS runtime is this library's dependency, not its consumers': an installed
    # astraTargets.cmake must not name a vendored target a consumer never sees.
    get_target_property(_links ${_target} INTERFACE_LINK_LIBRARIES)
    list(FILTER _links EXCLUDE REGEX "^(cyclone_dds|CycloneDDS)::")
    set_property(TARGET ${_target} PROPERTY INTERFACE_LINK_LIBRARIES ${_links})
endfunction()

# One CTest per package: the type count, the registry scope, the m_typename of the DDS
# descriptor and a round trip of the package's structural types
# (docs/design/astra_common_interfaces.md section 7).
#
#   astra_common_interfaces_test(PACKAGE std_msgs SOURCES test/test_std_msgs.cc)
#
# MODULE of astra_add_test() is the package label, so the test is astra_std_msgs.idl_package
# and it links astra::std_msgs -- the alias the five targets above define.
function(astra_common_interfaces_test)
    cmake_parse_arguments(ARG "" "PACKAGE" "SOURCES" ${ARGN})
    if (NOT ASTRA_BUILD_TESTS)
        return()
    endif ()
    string(TOUPPER ${ARG_PACKAGE} _upper)
    astra_add_test(MODULE astra_${ARG_PACKAGE} NAME idl_package
        SOURCES ${ARG_SOURCES}
        DEPS astra::typesupport)
    # The test reads dds_topic_descriptor::m_typename, so it needs the Cyclone header that
    # defines the struct -- nothing else of the vendored stack.
    target_include_directories(astra_${ARG_PACKAGE}_idl_package_test SYSTEM PRIVATE
        "$<TARGET_PROPERTY:cyclone_dds::ddsc,INTERFACE_INCLUDE_DIRECTORIES>")
    # The registry the install ships is this build product, so reading it here keeps the
    # count in the test and the count in the .deb from drifting apart.
    target_compile_definitions(astra_${ARG_PACKAGE}_idl_package_test PRIVATE
        "ASTRA_${_upper}_REGISTRY=\"${CMAKE_CURRENT_BINARY_DIR}/astra_generated_idl/astra_common_interfaces__${ARG_PACKAGE}/types/index.json\"")
endfunction()

# Dependency order: builtin_interfaces <- std_msgs <- geometry_msgs <- sensor_msgs/nav_msgs.
# sensor_msgs and nav_msgs both import std_msgs and geometry_msgs directly, and the closure
# (geometry_msgs imports std_msgs, which imports builtin_interfaces) resolves the rest. The
# five packages that came later hang off that chain the same way: stereo_msgs and
# diagnostic_msgs on std_msgs (+ sensor_msgs for stereo), trajectory_msgs on std_msgs and
# geometry_msgs, visualization_msgs on all three, shape_msgs on geometry_msgs alone.
astra_common_interfaces_package(PACKAGE builtin_interfaces)

astra_common_interfaces_package(PACKAGE std_msgs
    UPSTREAM astra_common_interfaces__builtin_interfaces)

astra_common_interfaces_package(PACKAGE geometry_msgs
    UPSTREAM astra_common_interfaces__std_msgs)

astra_common_interfaces_package(PACKAGE sensor_msgs
    UPSTREAM astra_common_interfaces__std_msgs astra_common_interfaces__geometry_msgs)

astra_common_interfaces_package(PACKAGE nav_msgs
    UPSTREAM astra_common_interfaces__std_msgs astra_common_interfaces__geometry_msgs)

astra_common_interfaces_package(PACKAGE stereo_msgs
    UPSTREAM astra_common_interfaces__std_msgs astra_common_interfaces__sensor_msgs)

astra_common_interfaces_package(PACKAGE trajectory_msgs
    UPSTREAM astra_common_interfaces__std_msgs astra_common_interfaces__geometry_msgs)

astra_common_interfaces_package(PACKAGE visualization_msgs
    UPSTREAM astra_common_interfaces__std_msgs astra_common_interfaces__geometry_msgs
             astra_common_interfaces__sensor_msgs)

astra_common_interfaces_package(PACKAGE shape_msgs
    UPSTREAM astra_common_interfaces__geometry_msgs)

astra_common_interfaces_package(PACKAGE diagnostic_msgs
    UPSTREAM astra_common_interfaces__std_msgs)

if (ASTRA_BUILD_TESTS)
    astra_common_interfaces_test(PACKAGE builtin_interfaces
        SOURCES test/test_builtin_interfaces.cc)
    astra_common_interfaces_test(PACKAGE std_msgs
        SOURCES test/test_std_msgs.cc)
    astra_common_interfaces_test(PACKAGE geometry_msgs
        SOURCES test/test_geometry_msgs.cc)
    astra_common_interfaces_test(PACKAGE sensor_msgs
        SOURCES test/test_sensor_msgs.cc)
    astra_common_interfaces_test(PACKAGE nav_msgs
        SOURCES test/test_nav_msgs.cc)
    astra_common_interfaces_test(PACKAGE stereo_msgs
        SOURCES test/test_stereo_msgs.cc)
    astra_common_interfaces_test(PACKAGE trajectory_msgs
        SOURCES test/test_trajectory_msgs.cc)
    astra_common_interfaces_test(PACKAGE visualization_msgs
        SOURCES test/test_visualization_msgs.cc)
    astra_common_interfaces_test(PACKAGE shape_msgs
        SOURCES test/test_shape_msgs.cc)
    astra_common_interfaces_test(PACKAGE diagnostic_msgs
        SOURCES test/test_diagnostic_msgs.cc)
endif ()

astra_add_header_check(MODULE astra_common_interfaces)
