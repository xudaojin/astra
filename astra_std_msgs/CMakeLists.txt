# astra_std_msgs: the 30 messages of ROS 2 std_msgs/msg under the Astra namespace
# (docs/design/astra_std_msgs.md). Ten of them are written with the IDL identifier escape
# (_Char, _Int8 ... _String) because their ROS 2 names are IDL built-in type names, so the
# emitted name is the ROS 2 one; the table is in idl/std_msgs.idl and in the design doc.
#
# A message package is an ordinary Astra module (astra_add_module gives it the library,
# the exported astra::std_msgs target and the install COMPONENT of its .deb) plus one
# astra_generate_idl_types() call that produces the C++ structs, the schema tables, the
# TypeSupportPtr bridge and the DDS descriptors of every type.

if (NOT COMMAND astra_add_module)
    message(FATAL_ERROR "astra_std_msgs: include astra_module.cmake first")
endif ()
if (NOT COMMAND astra_generate_idl_types)
    message(FATAL_ERROR "astra_std_msgs: astra_generate_idl_types is missing; astra_idl must be configured first")
endif ()
if (NOT TARGET astra_builtin_interfaces)
    message(FATAL_ERROR
        "astra_std_msgs: astra_builtin_interfaces must be configured first (Header carries its Time)")
endif ()

# The 30 types of the package in the Astra spelling, i.e. the names the generator emits: the
# escaped structs of idl/std_msgs.idl lose their underscore (_Char -> astra_std_msgs::msg::Char).
# Spelled out because the install list below is per type.
set(_astra_std_msgs_types
    Bool
    Byte
    ByteMultiArray
    Char
    ColorRGBA
    Empty
    Float32
    Float32MultiArray
    Float64
    Float64MultiArray
    Header
    Int8
    Int8MultiArray
    Int16
    Int16MultiArray
    Int32
    Int32MultiArray
    Int64
    Int64MultiArray
    MultiArrayDimension
    MultiArrayLayout
    String
    UInt8
    UInt8MultiArray
    UInt16
    UInt16MultiArray
    UInt32
    UInt32MultiArray
    UInt64
    UInt64MultiArray)

# astra::builtin_interfaces is NOT listed here: the import below is declared once, in
# IDL_DEPENDS, and that call is what links the package (and adds the build order).
astra_add_module(NAME astra_std_msgs
    SOURCES
    src/package.cc
    PUBLIC_DEPS
    astra::idl)

# --- the cross-package import -------------------------------------------------
#
# std_msgs.idl opens with #include "builtin_interfaces.idl" to reach the Time of Header;
# IDL_DEPENDS astra_builtin_interfaces is what makes that import work, for both tools of
# this function and for the C++ compile (cmake/astra_generate_idl_types.cmake documents
# the three properties it publishes and this function reads):
#
#   * the .idl directory of the dependency joins the -I list of astra_idl_gen AND of
#     idlc, so the #include resolves in both (the generated std_msgs.h names
#     "builtin_interfaces.h" by its bare name, which is why the dependency's dds
#     directory also lands on this target's include path);
#   * the generated header directory of the dependency joins this target's include path,
#     so the generated astra_std_msgs_msg_Header.hpp finds the generated
#     astra_builtin_interfaces_msg_Time.hpp it #includes -- written by the generator,
#     never by hand;
#   * the dependency is linked PUBLIC and ordered with add_dependencies.
#
# The type closure of the registry is unaffected by this: because Time comes in through
# #include, the registry of this package still describes the two imported builtin types
# (docs/design/astra_std_msgs.md section 7 says what that means for tools).
astra_generate_idl_types(TARGET astra_std_msgs
    IDLS idl/std_msgs.idl
    IDL_DEPENDS astra_builtin_interfaces
    PACKAGE astra_std_msgs
    INSTALL_REGISTRY
    # The registry of this package ships in this package's .deb, not in astra-idl's.
    REGISTRY_COMPONENT astra_std_msgs
    TYPE_SUPPORT_BRIDGE)

# The 30 generated headers are the package's public API; they are installed flat into
# <prefix>/include, the directory the exported target already advertises as its
# INSTALL_INTERFACE. Explicit, not globbed, so the list of what this package installs is
# the list of what it owns: the header of the imported Time is installed by
# astra_builtin_interfaces, and a glob would put the same file into two .debs.
set(_astra_std_msgs_generated_headers)
foreach (_type IN LISTS _astra_std_msgs_types)
    list(APPEND _astra_std_msgs_generated_headers
        "${CMAKE_CURRENT_BINARY_DIR}/astra_generated_idl/astra_std_msgs/astra_std_msgs_msg_${_type}.hpp")
endforeach ()
install(FILES ${_astra_std_msgs_generated_headers}
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    COMPONENT astra_std_msgs)

# Same two filters as astra_builtin_interfaces (and astra_parameters): the generation
# directory and the vendored Cyclone include path are build tree details, not part of the
# interface an installed astraTargets.cmake may name.
get_target_property(_astra_std_msgs_includes astra_std_msgs INTERFACE_INCLUDE_DIRECTORIES)
list(FILTER _astra_std_msgs_includes EXCLUDE REGEX "astra_generated_idl/astra_std_msgs")
list(FILTER _astra_std_msgs_includes EXCLUDE REGEX "TARGET_PROPERTY:(cyclone_dds|CycloneDDS)")
set_property(TARGET astra_std_msgs PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    ${_astra_std_msgs_includes}
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/astra_generated_idl/astra_std_msgs>")
# A SYSTEM include directory attached by the generator lands in
# INTERFACE_SYSTEM_INCLUDE_DIRECTORIES instead of INTERFACE_INCLUDE_DIRECTORIES, so that
# property needs the same two filters: it carries the build tree's dds/ directory and a
# reference to the vendored Cyclone target, and either one makes a consumer's
# find_package(astra) fail.
get_target_property(_astra_std_msgs_system_includes astra_std_msgs
    INTERFACE_SYSTEM_INCLUDE_DIRECTORIES)
if (_astra_std_msgs_system_includes)
    list(FILTER _astra_std_msgs_system_includes
        EXCLUDE REGEX "astra_generated_idl/astra_std_msgs")
    list(FILTER _astra_std_msgs_system_includes
        EXCLUDE REGEX "TARGET_PROPERTY:(cyclone_dds|CycloneDDS)")
    set_property(TARGET astra_std_msgs PROPERTY INTERFACE_SYSTEM_INCLUDE_DIRECTORIES
        ${_astra_std_msgs_system_includes})
endif ()

# Same rule for the link interface: the DDS runtime is this library's dependency, and an
# installed astraTargets.cmake must not name a vendored target a consumer never sees.
get_target_property(_astra_std_msgs_links astra_std_msgs INTERFACE_LINK_LIBRARIES)
list(FILTER _astra_std_msgs_links EXCLUDE REGEX "^(cyclone_dds|CycloneDDS)::")
set_property(TARGET astra_std_msgs PROPERTY INTERFACE_LINK_LIBRARIES ${_astra_std_msgs_links})

astra_add_header_check(MODULE astra_std_msgs)

if (ASTRA_BUILD_TESTS)
    # One CTest per package: Header (with its imported Time) and MultiArrayLayout (nested
    # struct plus sequence) round trip, the idlc descriptor names the IDL type, and the
    # registry counts are the ones the install ships
    # (docs/design/astra_std_msgs.md section 6).
    astra_add_test(MODULE astra_std_msgs NAME idl_package
        SOURCES test/test_std_msgs.cc
        DEPS astra::typesupport astra::builtin_interfaces)
    # The test reads dds_topic_descriptor::m_typename, so it needs the Cyclone header that
    # defines the struct -- nothing else of the vendored stack.
    target_include_directories(astra_std_msgs_idl_package_test SYSTEM PRIVATE
        "$<TARGET_PROPERTY:cyclone_dds::ddsc,INTERFACE_INCLUDE_DIRECTORIES>")
    target_compile_definitions(astra_std_msgs_idl_package_test PRIVATE
        "ASTRA_STD_MSGS_REGISTRY=\"${CMAKE_CURRENT_BINARY_DIR}/astra_generated_idl/astra_std_msgs/types/index.json\"")
endif ()
