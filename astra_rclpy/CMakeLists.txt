# astra_rclpy: the Python client of the stack, rclpy's counterpart
# (docs/design/astra_rclpy.md).
#
# Deliverable: a pure Python package, installed as files into
# ${CMAKE_INSTALL_DATADIR}/astra/python/astra_rclpy -- no pip, no wheel, no compiled
# extension -- plus the CTest cases that hold it against the C++ codec and against a real
# middleware round trip.
#
# There is no C++ library here on purpose: codec, registry and message classes work in a
# process that has no middleware at all (rcl.py loads libastra_rcl.so on first use), so a
# build without astra_rcl still configures, installs and tests this module. The cases that
# need generated message classes are registered when idl_msgs_gen is part of the build,
# and the middleware cases when astra_rcl plus a backend are.
#
# Dependencies: Python3. Optional: idl_msgs_gen (message generation), astra_rcl plus a
# backend plugin (the node and two process cases).

if (NOT COMMAND astra_add_module)
    message(FATAL_ERROR "astra_rclpy: include astra_module.cmake first")
endif ()

include(GNUInstallDirs)

# --- the installed package ----------------------------------------------------
#
# The layout of an installed prefix (docs/06-install-layout.md): the package lives under
# share/astra/python, so a user puts one directory on PYTHONPATH, and a message package
# installed next to it (share/astra/types) is found without configuration.
install(DIRECTORY python/astra_rclpy
    DESTINATION "${CMAKE_INSTALL_DATADIR}/astra/python"
    COMPONENT astra_rclpy
    FILES_MATCHING PATTERN "*.py"
    PATTERN "__pycache__" EXCLUDE)

if (NOT ASTRA_BUILD_TESTS)
    return()
endif ()

find_package(Python3 3.8 COMPONENTS Interpreter REQUIRED)

# --- the cases that need nothing but Python -----------------------------------
#
# unittest discovery, one CTest per file: a failure names the area, and ctest -j runs the
# independent files in parallel. These three cover the schema driven codec against hand
# written schemas, the registry reader and the message base class; each skips only the
# parts that need a generated message module (docs/design/astra_rclpy.md section 8).
set(_astra_rclpy_python_environment
    "PYTHONPATH=${CMAKE_CURRENT_SOURCE_DIR}/python")

function(_astra_rclpy_add_python_case name file)
    add_test(NAME astra_rclpy.python_${name}
        COMMAND ${CMAKE_COMMAND} -E env ${ARGN} ${Python3_EXECUTABLE}
                -m unittest discover -v -s . -p ${file})
    # Several cases wait for discovery and for a second process: a deadlock must fail the
    # case instead of hanging ctest.
    set_tests_properties(astra_rclpy.python_${name} PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/test/python"
        TIMEOUT 300)
endfunction()

_astra_rclpy_add_python_case(codec test_codec.py ${_astra_rclpy_python_environment})
_astra_rclpy_add_python_case(registry test_registry.py ${_astra_rclpy_python_environment})
_astra_rclpy_add_python_case(message test_message.py ${_astra_rclpy_python_environment})

if (NOT TARGET idl_msgs_gen)
    message(STATUS "astra_rclpy: no idl_msgs_gen in this build; the generated message classes "
        "and their cases are skipped")
    return()
endif ()

# --- generated message classes ------------------------------------------------
#
# One module per .idl run, one class per type, carrying the type name, the schema hash and
# the registry document of its type (docs/design/astra_rclpy.md section 5). Both directories
# below are build products: nothing generated is checked in.
set(_astra_rclpy_python_dir "${CMAKE_CURRENT_BINARY_DIR}/python")
set(_astra_rclpy_idl_dir "${CMAKE_CURRENT_SOURCE_DIR}/test/idl")
file(MAKE_DIRECTORY "${_astra_rclpy_python_dir}")

# chatter.idl: the message of the Python example pair (examples/python). The C++ half is
# written next to it but never compiled -- the examples are Python only.
add_custom_command(
    OUTPUT "${_astra_rclpy_python_dir}/chatter.py"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/generated/chatter"
    COMMAND $<TARGET_FILE:idl_msgs_gen>
            -o "${CMAKE_CURRENT_BINARY_DIR}/generated/chatter"
            -I "${CMAKE_SOURCE_DIR}/examples/python"
            --python-out "${_astra_rclpy_python_dir}"
            --python-module chatter
            "${CMAKE_SOURCE_DIR}/examples/python/chatter.idl"
    DEPENDS idl_msgs_gen "${CMAKE_SOURCE_DIR}/examples/python/chatter.idl"
    COMMENT "idl_msgs_gen: Python message classes of chatter.idl"
    VERBATIM)
add_custom_target(astra_rclpy_example_messages ALL
    DEPENDS "${_astra_rclpy_python_dir}/chatter.py")

# rclpy_codec.idl: the type of the cross language cases, generated twice from one model --
# the C++ structs plus their schema table (compiled below) and the Python classes.
set(_astra_rclpy_codec_gen "${CMAKE_CURRENT_BINARY_DIR}/generated/rclpy_codec")
add_custom_command(
    OUTPUT "${_astra_rclpy_codec_gen}/rclpy_codec_types.cc"
           "${_astra_rclpy_python_dir}/rclpy_codec.py"
           "${_astra_rclpy_codec_gen}/types/index.json"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${_astra_rclpy_codec_gen}"
    COMMAND $<TARGET_FILE:idl_msgs_gen>
            -o "${_astra_rclpy_codec_gen}"
            -I "${_astra_rclpy_idl_dir}"
            --python-out "${_astra_rclpy_python_dir}"
            --python-module rclpy_codec
            "${_astra_rclpy_idl_dir}/rclpy_codec.idl"
    DEPENDS idl_msgs_gen "${_astra_rclpy_idl_dir}/rclpy_codec.idl"
    COMMENT "idl_msgs_gen: C++ schema table and Python classes of rclpy_codec.idl"
    VERBATIM)

# The C++ half of the cross language case: the generated schema table in a library and the
# fixture executable that serializes and deserializes with astra::typesupport.
if (TARGET astra::typesupport)
    add_library(astra_rclpy_test_messages SHARED)
    astra_target_defaults(astra_rclpy_test_messages)
    target_link_libraries(astra_rclpy_test_messages PUBLIC astra::typesupport)
    target_sources(astra_rclpy_test_messages PRIVATE "${_astra_rclpy_codec_gen}/rclpy_codec_types.cc")
    target_include_directories(astra_rclpy_test_messages PUBLIC "${_astra_rclpy_codec_gen}")

    add_executable(astra_rclpy_codec_fixture test/codec_fixture.cc)
    astra_target_defaults(astra_rclpy_codec_fixture)
    target_link_libraries(astra_rclpy_codec_fixture PRIVATE
        astra::typesupport astra_rclpy_test_messages)
endif ()

set(_astra_rclpy_messages_environment
    "PYTHONPATH=${_astra_rclpy_python_dir}:${CMAKE_CURRENT_SOURCE_DIR}/python"
    "ASTRA_RCLPY_MESSAGES=${_astra_rclpy_python_dir}"
    "ASTRA_RCLPY_REGISTRY=${_astra_rclpy_codec_gen}/types")

if (TARGET astra_rclpy_codec_fixture)
    _astra_rclpy_add_python_case(cross_language test_cross_language.py
        ${_astra_rclpy_messages_environment}
        "ASTRA_RCLPY_CODEC_FIXTURE=$<TARGET_FILE:astra_rclpy_codec_fixture>")
endif ()

# --- the cases that need a middleware -----------------------------------------
#
# One process for the node behaviour, two for the example pair.
if (TARGET astra_rcl AND TARGET astra_rmw_fastrtps_cpp)
    set(_astra_rclpy_middleware_environment
        ${_astra_rclpy_messages_environment}
        "ASTRA_RCL_LIBRARY=$<TARGET_FILE:astra_rcl>"
        "ASTRA_RMW_LIBRARY_DIR=$<TARGET_FILE_DIR:astra_rmw_fastrtps_cpp>")

    _astra_rclpy_add_python_case(node test_node.py ${_astra_rclpy_middleware_environment})

    # The Python counterpart of examples.two_process: talker.py and listener.py as two OS
    # processes, so the bytes really cross a process boundary (section 8).
    add_test(NAME astra_rclpy.python_examples
        COMMAND ${CMAKE_COMMAND} -E env ${_astra_rclpy_middleware_environment}
                bash "${CMAKE_SOURCE_DIR}/examples/python/two_process.sh"
                "${CMAKE_SOURCE_DIR}/examples/python/talker.py"
                "${CMAKE_SOURCE_DIR}/examples/python/listener.py" 43 3)
    set_tests_properties(astra_rclpy.python_examples PROPERTIES TIMEOUT 180)
else ()
    message(STATUS "astra_rclpy: no astra_rcl/astra_rmw_fastrtps_cpp in this build; the "
        "middleware cases are skipped")
endif ()
