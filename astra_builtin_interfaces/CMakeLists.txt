# astra_builtin_interfaces: Duration and Time, the two types every stamped message
# needs. This is the ROS 2 builtin_interfaces package under the Astra namespace
# (docs/design/astra_builtin_interfaces.md).
#
# A message package is an ordinary Astra module: astra_add_module() creates the library,
# the exported astra::builtin_interfaces target, the install COMPONENT the .deb of this
# package is staged from, and the module's own include/ directory;
# astra_generate_idl_types() turns idl/builtin_interfaces.idl into the C++ structs, the
# schema tables, the TypeSupportPtr bridge and the DDS descriptors of the two types
# (docs/07-idl-first-roadmap.md, docs/design/astra_typesupport.md section 9.10).

if (NOT COMMAND astra_add_module)
    message(FATAL_ERROR "astra_builtin_interfaces: include astra_module.cmake first")
endif ()
if (NOT COMMAND astra_generate_idl_types)
    message(FATAL_ERROR
        "astra_builtin_interfaces: astra_generate_idl_types is missing; astra_idl must be configured first")
endif ()

# Spelled out, not globbed: the install list below is per type, and a glob would silently
# start shipping whatever else the generator emits (see the comment on the install rule).
set(_astra_builtin_interfaces_types Duration Time)

astra_add_module(NAME astra_builtin_interfaces
    SOURCES
    src/package.cc
    PUBLIC_DEPS
    astra::idl)

# PACKAGE names the registry directory of docs/09-type-registry.md section 2
# (<prefix>/share/astra/types/astra_builtin_interfaces/), INSTALL_REGISTRY makes it part
# of the install, TYPE_SUPPORT_BRIDGE adds the one translation unit that binds the types
# to astra_typesupport.
astra_generate_idl_types(TARGET astra_builtin_interfaces
    IDLS idl/builtin_interfaces.idl
    PACKAGE astra_builtin_interfaces
    INSTALL_REGISTRY
    # The registry of this package ships in this package's .deb, not in astra-idl's.
    REGISTRY_COMPONENT astra_builtin_interfaces
    TYPE_SUPPORT_BRIDGE)

# The generated headers are the package's public API: a consumer writes
# #include "astra_builtin_interfaces_msg_Time.hpp" and links astra::builtin_interfaces.
# They are installed flat into <prefix>/include, which is the directory the exported
# target already advertises as its INSTALL_INTERFACE, so nothing else has to move.
# The list is explicit on purpose: a glob would also ship the types of a package this
# one only imports. The reverse case is astra_std_msgs, which imports this package through
# IDL_DEPENDS and therefore generates nothing of its own for these two types.
set(_astra_builtin_interfaces_generated_headers)
foreach (_type IN LISTS _astra_builtin_interfaces_types)
    list(APPEND _astra_builtin_interfaces_generated_headers
        "${CMAKE_CURRENT_BINARY_DIR}/astra_generated_idl/astra_builtin_interfaces/astra_builtin_interfaces_msg_${_type}.hpp")
endforeach ()
install(FILES ${_astra_builtin_interfaces_generated_headers}
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    COMPONENT astra_builtin_interfaces)

# Two of the include directories the generator attaches are build tree paths. Leaving
# them in the interface would write this machine's build directory into the installed
# astraTargets.cmake, and the vendored Cyclone path is not this package's interface
# either (the generated header only forward declares dds_topic_descriptor). Both filters
# are the ones astra_parameters uses for the same two reasons; the BUILD_INTERFACE copy
# keeps an in-tree consumer working.
get_target_property(_astra_builtin_interfaces_includes astra_builtin_interfaces
    INTERFACE_INCLUDE_DIRECTORIES)
list(FILTER _astra_builtin_interfaces_includes
    EXCLUDE REGEX "astra_generated_idl/astra_builtin_interfaces")
list(FILTER _astra_builtin_interfaces_includes
    EXCLUDE REGEX "TARGET_PROPERTY:(cyclone_dds|CycloneDDS)")
set_property(TARGET astra_builtin_interfaces PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    ${_astra_builtin_interfaces_includes}
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/astra_generated_idl/astra_builtin_interfaces>")
# A SYSTEM include directory attached by the generator lands in
# INTERFACE_SYSTEM_INCLUDE_DIRECTORIES instead of INTERFACE_INCLUDE_DIRECTORIES, so that
# property needs the same two filters: it carries the build tree's dds/ directory and a
# reference to the vendored Cyclone target, and either one makes a consumer's
# find_package(astra) fail.
get_target_property(_astra_builtin_interfaces_system_includes astra_builtin_interfaces
    INTERFACE_SYSTEM_INCLUDE_DIRECTORIES)
if (_astra_builtin_interfaces_system_includes)
    list(FILTER _astra_builtin_interfaces_system_includes
        EXCLUDE REGEX "astra_generated_idl/astra_builtin_interfaces")
    list(FILTER _astra_builtin_interfaces_system_includes
        EXCLUDE REGEX "TARGET_PROPERTY:(cyclone_dds|CycloneDDS)")
    set_property(TARGET astra_builtin_interfaces PROPERTY INTERFACE_SYSTEM_INCLUDE_DIRECTORIES
        ${_astra_builtin_interfaces_system_includes})
endif ()

# The DDS runtime is a link dependency of this library, not of whoever includes its
# generated headers: a consumer only ever sees the forward declaration of
# dds_topic_descriptor, and naming the vendored target in the installed interface would
# make find_package(astra) fail to resolve it.
get_target_property(_astra_builtin_interfaces_links astra_builtin_interfaces INTERFACE_LINK_LIBRARIES)
list(FILTER _astra_builtin_interfaces_links EXCLUDE REGEX "^(cyclone_dds|CycloneDDS)::")
set_property(TARGET astra_builtin_interfaces PROPERTY INTERFACE_LINK_LIBRARIES
    ${_astra_builtin_interfaces_links})

astra_add_header_check(MODULE astra_builtin_interfaces)

if (ASTRA_BUILD_TESTS)
    # One CTest per package: the round trip, the DDS descriptor and the registry count are
    # one story (docs/design/astra_builtin_interfaces.md section 6).
    astra_add_test(MODULE astra_builtin_interfaces NAME idl_package
        SOURCES test/test_builtin_interfaces.cc
        DEPS astra::typesupport)
    # The test reads dds_topic_descriptor::m_typename, so it needs the Cyclone header that
    # defines the struct -- nothing else of the vendored stack.
    target_include_directories(astra_builtin_interfaces_idl_package_test SYSTEM PRIVATE
        "$<TARGET_PROPERTY:cyclone_dds::ddsc,INTERFACE_INCLUDE_DIRECTORIES>")
    # The registry the install ships is this build product, so reading it here is what
    # keeps the count in the test and the count in the .deb from drifting apart.
    target_compile_definitions(astra_builtin_interfaces_idl_package_test PRIVATE
        "ASTRA_BUILTIN_INTERFACES_REGISTRY=\"${CMAKE_CURRENT_BINARY_DIR}/astra_generated_idl/astra_builtin_interfaces/types/index.json\"")
endif ()
