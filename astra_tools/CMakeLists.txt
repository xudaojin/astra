# astra_tools: the command line tools of the stack (`astra topic ...`, `astra node ...`),
# `docs/design/astra_tools.md`.
#
# The tools are Python (rclpy fashion, like ros2) and live in python/astra_tools. They
# are built on astra_rclpy -- Context, Node, the graph queries, the type registry and the
# codec -- and bind no C ABI of their own: the layer below the commands is another
# package, and the interpreter is the system python3, so a pip environment is not needed.
# One generated shim in ${CMAKE_INSTALL_BINDIR} is the whole "executable": `astra`,
# whose module dispatches the topic and node groups.
#
# The module carries no C++ library: the reference implementation of argument handling,
# graph waiting and the output helpers was removed in S6-2 together with the last
# binary that used it (the Python tools are the one implementation), so what is left is
# the installed Python package, the shim and the test fixtures below.
#
# Dependencies: astra_rclpy (Python, installed under share/astra/python) + astra::rclcpp
# for the fixtures + Python3 for the tools.

include(GNUInstallDirs)

# --- the Python tools --------------------------------------------------------
#
# Layout of an installed prefix:
#   ${CMAKE_INSTALL_DATADIR}/astra/python/astra_tools/  the package
#   ${CMAKE_INSTALL_BINDIR}/astra                        the shim
#
# The package is installed as files, not through pip, so the install tree stays one
# prefix a user can tar up (docs/06-install-layout.md), and the shim adds that directory
# to sys.path itself.
set(ASTRA_TOOLS_PYTHON_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/python")
set(ASTRA_TOOLS_PYTHON_INSTALL_ROOT "${CMAKE_INSTALL_FULL_DATADIR}/astra/python")
set(ASTRA_TOOLS_PYTHON_INSTALL_DIR "${CMAKE_INSTALL_DATADIR}/astra/python")

# The layer under the tools: astra_rclpy installs its package into the same directory, so
# the shim puts both roots on sys.path and an installed tool needs no PYTHONPATH.
set(ASTRA_TOOLS_BINDING_SOURCE_DIR "${CMAKE_SOURCE_DIR}/astra_rclpy/python")
if (NOT EXISTS "${ASTRA_TOOLS_BINDING_SOURCE_DIR}/astra_rclpy/__init__.py")
    message(FATAL_ERROR
        "astra_tools: astra_rclpy is not in this build; the tools run on it "
        "(astra_rclpy/python/astra_rclpy/__init__.py is missing)")
endif ()

install(DIRECTORY python/astra_tools
    DESTINATION "${ASTRA_TOOLS_PYTHON_INSTALL_DIR}"
    COMPONENT astra_tools
    FILES_MATCHING PATTERN "*.py"
    PATTERN "__pycache__" EXCLUDE)

# The bash completion of bin/astra (docs/06-install-layout.md section 5): installed
# next to the package, sourced by the prefix setup.bash. It is a file of this
# component -- a prefix without astra_tools has no astra to complete -- and the
# command it completes is the one installed above.
install(DIRECTORY completion
    DESTINATION "${CMAKE_INSTALL_DATADIR}/astra"
    COMPONENT astra_tools
    FILES_MATCHING PATTERN "*.bash")

# configure_file() keeps the permission bits of the template, so the shim has to be
# made executable explicitly; install(PROGRAMS) sets that on the installed copy itself.
function(_astra_tools_make_executable path)
    if (CMAKE_VERSION VERSION_GREATER_EQUAL 3.19)
        file(CHMOD "${path}" PERMISSIONS
            OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
    else ()
        execute_process(COMMAND chmod 755 "${path}")
    endif ()
endfunction()

# One shim, one entry point: bin/astra. Its module (astra_cli) dispatches the groups,
# so "astra topic <command>" and "astra node <command>" share the argument parser of
# their group and there is no second command to keep in step with the first.
# The build tree copy points at the source directory (so ctest runs the files under
# version control) and the install copy at the installed package.
set(ASTRA_TOOLS_MODULE astra_cli)

set(ASTRA_TOOLS_PYTHON_ROOT "${ASTRA_TOOLS_PYTHON_SOURCE_DIR}")
set(ASTRA_TOOLS_BINDING_PYTHON_ROOT "${ASTRA_TOOLS_BINDING_SOURCE_DIR}")
configure_file(shim/astra_tools_shim.py.in
    "${CMAKE_CURRENT_BINARY_DIR}/bin/astra" @ONLY)
_astra_tools_make_executable("${CMAKE_CURRENT_BINARY_DIR}/bin/astra")

set(ASTRA_TOOLS_PYTHON_ROOT "${ASTRA_TOOLS_PYTHON_INSTALL_ROOT}")
set(ASTRA_TOOLS_BINDING_PYTHON_ROOT "${ASTRA_TOOLS_PYTHON_INSTALL_ROOT}")
configure_file(shim/astra_tools_shim.py.in
    "${CMAKE_CURRENT_BINARY_DIR}/install-bin/astra" @ONLY)

install(PROGRAMS "${CMAKE_CURRENT_BINARY_DIR}/install-bin/astra"
    DESTINATION "${CMAKE_INSTALL_BINDIR}"
    COMPONENT astra_tools)

if (ASTRA_BUILD_TESTS)
    find_package(Python3 3.8 COMPONENTS Interpreter REQUIRED)
    if (NOT COMMAND astra_generate_idl_types)
        message(FATAL_ERROR "astra_tools: astra_generate_idl_types is missing; astra_idl must be configured first")
    endif ()
    # --- the layering, checked without a middleware ------------------------------
    #
    # The tools bind no C ABI of their own and reach the stack only through astra_rclpy
    # (docs/design/astra_tools.md §4.4). Both halves hold on a build without a backend, so
    # they are registered before the early return below: a narrow build still checks them.
    add_test(NAME astra_tools.static_no_c_abi_binding
        COMMAND ${CMAKE_COMMAND}
            -DASTRA_TOOLS_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test/check_no_c_abi_binding.cmake)
    add_test(NAME astra_tools.python_layering
        COMMAND ${CMAKE_COMMAND} -E env
            "PYTHONPATH=${ASTRA_TOOLS_BINDING_SOURCE_DIR}"
            ${Python3_EXECUTABLE} -m unittest discover -v -s tests -p test_layering.py)
    set_tests_properties(astra_tools.python_layering PROPERTIES
        WORKING_DIRECTORY "${ASTRA_TOOLS_PYTHON_SOURCE_DIR}"
        TIMEOUT 120)

    # The command line itself: the group dispatcher, --help, the planned groups and the
    # usage errors. No domain and no backend is touched, so this half of the CLI contract
    # is checked in every configuration, and the cases below only add what needs a wire.
    add_test(NAME astra_tools.python_command_line
        COMMAND ${CMAKE_COMMAND} -E env
            "PYTHONPATH=${ASTRA_TOOLS_BINDING_SOURCE_DIR}"
            "ASTRA_TOOLS_ASTRA=${CMAKE_CURRENT_BINARY_DIR}/bin/astra"
            ${Python3_EXECUTABLE} -m unittest discover -v -s tests -p test_command_line.py)
    set_tests_properties(astra_tools.python_command_line PROPERTIES
        WORKING_DIRECTORY "${ASTRA_TOOLS_PYTHON_SOURCE_DIR}"
        TIMEOUT 120)

    if (NOT TARGET astra_rmw_fastrtps_cpp)
        message(STATUS "astra_tools: no Fast DDS backend in this build, skipping the process tests")
        return ()
    endif ()

    # --- the message the heartbeat fixture publishes (docs/design/astra_tools.md §6) ---
    # SHARED, like every message package: the generated ops table and the codec
    # instantiation are ordinary exported symbols, and the fixture process links them.
    # TYPE_SUPPORT_BRIDGE adds <stem>_type_support.cc, without which the fixture could not
    # create its publisher (docs/design/astra_typesupport.md §9.10).
    add_library(astra_tools_test_messages SHARED)
    astra_target_defaults(astra_tools_test_messages)
    astra_generate_idl_types(TARGET astra_tools_test_messages
        IDLS "${CMAKE_CURRENT_SOURCE_DIR}/test/idl/tools_test.idl" TYPE_SUPPORT_BRIDGE)
    target_link_libraries(astra_tools_test_messages PUBLIC astra::typesupport)

    # --- the fixture process the node cases drive ---
    # A real rclcpp node: it spins (so the 1 Hz heartbeat runs), publishes the IDL
    # Chatter and owns one writer and one reader, which is what "node list/info" report.
    # The heartbeat itself is the IDL type of astra_rclcpp, so the cases read it through
    # that module's type registry (see ASTRA_TOOLS_HEARTBEAT_REGISTRY below).
    add_executable(astra_tools_test_fixture test/fixture.cc)
    astra_target_defaults(astra_tools_test_fixture)
    target_link_libraries(astra_tools_test_fixture PRIVATE astra::rclcpp astra_tools_test_messages)

    # --- the reference codec of the anti drift case ---
    # One IDL generated type, serialized and deserialized by astra::typesupport, written to
    # a directory together with the values the C++ codec produced. The Python decoder reads
    # the same bytes through the type registry and must agree (test_codec_consistency.py).
    add_executable(astra_tools_codec_fixture test/codec_fixture.cc)
    astra_target_defaults(astra_tools_codec_fixture)
    target_link_libraries(astra_tools_codec_fixture PRIVATE astra::typesupport)
    astra_generate_idl_types(TARGET astra_tools_codec_fixture
        IDLS "${CMAKE_CURRENT_SOURCE_DIR}/test/idl/tools_codec.idl")

    # --- the Python cases -------------------------------------------------------
    #
    # unittest discovery, one CTest per file: a failure names the area instead of the whole
    # suite, and ctest -j runs the independent files in parallel. Every case is a real
    # process against a real domain (no test double of the C ABI).
    # PYTHONPATH: the tools import astra_rclpy, which the cases here reach from the build
    # tree (the two shims below put both roots on sys.path themselves).
    # The heartbeat is an IDL type of astra_rclcpp (docs/design/astra_rclcpp.md §3.10), and
    # the node cases decode it through the registry that module installs. It is a second
    # root next to the fixture registry, passed separately so a case can put the two
    # together (or leave one out on purpose); an empty value would silently turn "no node
    # in the domain" into the honest answer of a domain that has no registry, so it is an
    # error here instead.
    if (NOT ASTRA_RCLCPP_IDL_REGISTRY_DIR)
        message(FATAL_ERROR "astra_tools: ASTRA_RCLCPP_IDL_REGISTRY_DIR is unset; the node "
            "cases need the build-tree type registry root of astra_rclcpp")
    endif ()

    # The daemons these cases start listen under XDG_RUNTIME_DIR (design 3.8.1). The
    # build tree holds theirs: a test run neither needs the user's runtime directory to
    # be writable nor leaves a socket in it, and each file's domains keep the sockets
    # of two files apart.
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/test-runtime")

    set(_astra_tools_python_environment
        "PYTHONPATH=${ASTRA_TOOLS_BINDING_SOURCE_DIR}"
        "XDG_RUNTIME_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-runtime"
        "ASTRA_TOOLS_TEST_REGISTRY=${CMAKE_CURRENT_SOURCE_DIR}/test/registry"
        "ASTRA_TOOLS_HEARTBEAT_REGISTRY=${ASTRA_RCLCPP_IDL_REGISTRY_DIR}"
        "ASTRA_TOOLS_ASTRA=${CMAKE_CURRENT_BINARY_DIR}/bin/astra"
        "ASTRA_TOOLS_FIXTURE=$<TARGET_FILE:astra_tools_test_fixture>"
        "ASTRA_TOOLS_CODEC_FIXTURE=$<TARGET_FILE:astra_tools_codec_fixture>"
        "ASTRA_RCL_LIBRARY=$<TARGET_FILE:astra_rcl>"
        "ASTRA_RMW_LIBRARY_DIR=$<TARGET_FILE_DIR:astra_rmw_fastrtps_cpp>")

    foreach (_astra_tools_python_case
            "yaml:test_yamlprint.py"
            "codec_consistency:test_codec_consistency.py"
            "cli:test_cli_integration.py"
            "hz_resume:test_hz_resume.py"
            "hz_output:test_hz_output.py"
            "completion:test_completion.py"
            "daemon:test_daemon.py")
        string(REPLACE ":" ";" _astra_tools_python_pair "${_astra_tools_python_case}")
        list(GET _astra_tools_python_pair 0 _astra_tools_python_name)
        list(GET _astra_tools_python_pair 1 _astra_tools_python_file)
        add_test(NAME astra_tools.python_${_astra_tools_python_name}
            COMMAND ${CMAKE_COMMAND} -E env ${_astra_tools_python_environment}
                ${Python3_EXECUTABLE} -m unittest discover -v -s tests -p ${_astra_tools_python_file})
        # Several cases wait for discovery and for a fixture to shut down: a deadlock must
        # fail the case instead of hanging ctest.
        set_tests_properties(astra_tools.python_${_astra_tools_python_name} PROPERTIES
            WORKING_DIRECTORY "${ASTRA_TOOLS_PYTHON_SOURCE_DIR}"
            TIMEOUT 600)
    endforeach ()

    # --- the prefix, installed and then used the way a user uses it --------------
    #
    # cmake --install into a directory under this build tree, then the installed
    # bin/astra with nothing but the environment a prefix needs. That pins three things
    # the build tree cannot: the install rules run to completion, the bindir carries the
    # one entry point and none of the per-group binaries it replaced, and an installed
    # tool finds its package, its libraries and its backend outside the build tree.
    add_test(NAME astra_tools.installed_prefix
        COMMAND ${CMAKE_COMMAND}
            -DASTRA_TOOLS_BUILD_DIR=${CMAKE_BINARY_DIR}
            -DASTRA_TOOLS_INSTALL_DIR=${CMAKE_CURRENT_BINARY_DIR}/installed-prefix
            -DASTRA_TOOLS_PYTHON=${Python3_EXECUTABLE}
            -DASTRA_TOOLS_BINDIR=${CMAKE_INSTALL_BINDIR}
            -DASTRA_TOOLS_LIBDIR=${CMAKE_INSTALL_LIBDIR}
            -DASTRA_TOOLS_DATADIR=${CMAKE_INSTALL_DATADIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test/check_installed_prefix.cmake)
    set_tests_properties(astra_tools.installed_prefix PROPERTIES TIMEOUT 900)
endif ()