# Captured at definition time: when the file is consumed from an installed
# package this is "<prefix>/lib/cmake/astra", so "../../.." is the prefix.
set(ASTRA_GENERATE_IDL_TYPES_FILE_DIR "${CMAKE_CURRENT_LIST_DIR}")

# CMAKE_INSTALL_DATADIR names the install destination of the type registry. A
# consumer that never included GNUInstallDirs would otherwise install into "astra"
# instead of "share/astra"; the module is also used outside this build tree, so it
# asks for the layout itself.
include(GNUInstallDirs)

# IDL message generation for Astra modules (the only generation path of the stack
# since docs/03-decisions.md D22 retired the protobuf one).
#
# astra_generate_idl_types(TARGET <target>
#                          IDLS <a.idl> [<b.idl> ...]
#                          [INCLUDE_DIRS <dir> ...]
#                          [INSTALL_HEADERS <tree-dir> ...]
#                          [HEADER_COMPONENT <component>]
#                          [PYTHON_PACKAGE <pkg>]
#                          [PYTHON_COMPONENT <component>])
#
# Runs idl_msgs_gen over every .idl listed in IDLS, inside the build tree:
#   * one header per type, at the path of the type's IDL name
#                                              <ns>/<snake_case>.hpp
#                                              (sensor_msgs::msg::Imu ->
#                                               sensor_msgs/msg/imu.hpp)
#     The file name is the rosidl snake_case spelling of the type name, i.e. the
#     name ROS 2 gives the header of the same type.
#   * one schema table per input .idl file     <stem>_types.cc
#   * the type registry                        types/index.json
#                                              types/<stem>/<full::name>.json
# then adds the .cc files to <target> and puts the generation directory on the
# target's include path (PUBLIC, so consumers of a generated header find it).
#
# INSTALL_HEADERS names the directories of that generation tree whose headers this
# target installs, each one being a namespace directory such as "sensor_msgs/msg".
# They are installed with their layout preserved, so a consumer of the prefix writes
# #include "sensor_msgs/msg/imu.hpp" against <prefix>/include (HEADER_COMPONENT is
# the install COMPONENT they ship in, astra_idl unless given). Only the directories
# listed are installed: the generation directory of one call also holds the headers
# of the packages it imports, and installing those would put the same file in two
# .debs. Without INSTALL_HEADERS the target installs no generated header.
#
# PYTHON_PACKAGE <pkg> also generates the Python interface of the message package <pkg>
# (docs/design/astra_rclpy.md section 5), in the layout ROS 2 gives a message package:
#
#   <gen>/python/<pkg>/__init__.py       empty, so <pkg> is importable
#   <gen>/python/<pkg>/msg/__init__.py   one class per type of that package
#
# and installs the directory into ${CMAKE_INSTALL_DATADIR}/astra/python (COMPONENT
# PYTHON_COMPONENT, astra_idl unless given), i.e. next to astra_rclpy, the directory
# setup.sh puts on PYTHONPATH. The module is written by the same idl_msgs_gen run as the
# C++ types -- same -I list, same IDL_DEPENDS closure -- so the two projections cannot
# describe different models. A type the call only imports is not generated again: the
# module imports its class from the module of the package that declares it, so
# "from std_msgs.msg import Header" and a geometry_msgs member of a nav_msgs type are the
# classes of those packages and never copies of them. Without PYTHON_PACKAGE nothing is
# generated and nothing is installed for Python.
#
# The registry of docs/09-type-registry.md is installed into
# ${CMAKE_INSTALL_DATADIR}/astra/types of the install prefix (COMPONENT astra_idl, or the
# COMPONENT named by REGISTRY_COMPONENT):
# that is the Astra equivalent of installing a ROS message package, i.e. what lets a
# tool decode a payload from the JSON alone instead of linking the generated C++ type.
# One install prefix carries one index.json, so the IDLS set of one call is the scope
# of the registry it installs -- a second target that installs a registry of its own
# into the same prefix replaces the index, so a package that wants one registry should
# generate its types through a single call.
#
# MUST be called after add_executable()/add_library() for <target>: it attaches
# sources and usage requirements to an existing target.
#
# TYPE_SUPPORT_BRIDGE also compiles "<stem>_type_support.cc", the table that binds the
# type to astra_typesupport's TypeSupportPtr (docs/design/astra_typesupport.md §9.10).
# Without it the generated C++ types and schema tables are complete, but
# astra_rclcpp::type_support_of<T>() for them fails to link: that layer needs a
# translation unit that instantiates the XCDR1 codec, and only this file may do so.
# The flag is opt in because the bridge file includes astra/typesupport, which the
# IDL-only projections of this path (the golden test, the schema table test) must not
# depend on.
#
# IDLS must list every .idl whose types belong to <target>. A type that is only
# reachable through #include is generated by the input that pulls it in, and a
# type declared twice (#include plus its own listing) is generated once, so
# listing both the base and the including file is the normal case and does not
# duplicate anything.
#
# INCLUDE_DIRS are the -I roots of the preprocessor; the directory of each .idl
# is added automatically. The generated headers include
# <astra/idl/idl_type_descriptor.hpp>, which is part of astra_idl, so a consumer
# needs astra_idl installed (or astra::idl in its build tree).
#
# IDL_DEPENDS <target>... names the message packages this one imports, i.e. targets
# generated by this same function. What a dependency has to contribute, and what this
# function therefore publishes for its own target (transitively, so the closure of a
# chain A -> B -> C resolves C from A):
#
#   ASTRA_IDL_INCLUDE_DIRS   the .idl roots of the package. They join the -I list of
#                            BOTH tools, so an #include "x.idl" of a sibling package
#                            resolves in idl_msgs_gen (the preprocessor) and in idlc.
#   ASTRA_IDL_HEADER_DIRS    the generated header directories. They join this target's
#                            include path as BUILD_INTERFACE, which is what makes the
#                            generated header of a type find the generated header of the
#                            imported type its members name (that include is written by
#                            the generator, never by hand).
#   ASTRA_IDL_DDS_DIRS       the idlc output directories. Only this target's own
#                            generated C needs them (the .h idlc writes for a file that
#                            #includes another one #includes the other's .h), so they are
#                            SYSTEM PRIVATE rather than part of the interface.
#
# IDL_DEPENDS also links the dependency PUBLIC (the imported types' descriptors and ops
# table live in that library) and orders the two generation steps with add_dependencies.
function(astra_generate_idl_types)
    cmake_parse_arguments(ARG "INSTALL_REGISTRY;TYPE_SUPPORT_BRIDGE"
        "TARGET;PACKAGE;REGISTRY_COMPONENT;HEADER_COMPONENT;PYTHON_PACKAGE;PYTHON_COMPONENT"
        "IDLS;INCLUDE_DIRS;IDL_DEPENDS;INSTALL_HEADERS" ${ARGN})

    if (NOT ARG_TARGET)
        message(FATAL_ERROR "astra_generate_idl_types: TARGET is required")
    endif ()
    if (NOT ARG_IDLS)
        message(FATAL_ERROR "astra_generate_idl_types(${ARG_TARGET}): IDLS is required")
    endif ()
    if (NOT TARGET ${ARG_TARGET})
        message(FATAL_ERROR
            "astra_generate_idl_types(${ARG_TARGET}): '${ARG_TARGET}' is not a target. Call this "
            "function after add_executable()/add_library().")
    endif ()

    # In-tree builds run the generator through its target; a consumer that only has
    # the installed package has bin/idl_msgs_gen instead.
    if (TARGET idl_msgs_gen)
        set(_idl_msgs_gen_command "$<TARGET_FILE:idl_msgs_gen>")
        set(_idl_msgs_gen_dep idl_msgs_gen)
    else ()
        get_filename_component(_astra_prefix_hint
            "${ASTRA_GENERATE_IDL_TYPES_FILE_DIR}/../../.." ABSOLUTE)
        find_program(ASTRA_IDL_GEN_EXECUTABLE
            NAMES idl_msgs_gen
            HINTS "${_astra_prefix_hint}" ${CMAKE_PREFIX_PATH} ${CMAKE_INSTALL_PREFIX}
            PATH_SUFFIXES bin)
        if (NOT ASTRA_IDL_GEN_EXECUTABLE)
            message(FATAL_ERROR
                "astra_generate_idl_types(${ARG_TARGET}): neither the 'idl_msgs_gen' target nor an "
                "installed idl_msgs_gen executable was found. Set ASTRA_IDL_GEN_EXECUTABLE or add "
                "astra_idl to this build.")
        endif ()
        set(_idl_msgs_gen_command "${ASTRA_IDL_GEN_EXECUTABLE}")
        set(_idl_msgs_gen_dep "")
    endif ()

    # A sub directory per target: two targets may generate from the same .idl.
    set(_gen_dir "${CMAKE_CURRENT_BINARY_DIR}/astra_generated_idl/${ARG_TARGET}")
    file(MAKE_DIRECTORY "${_gen_dir}")

    set(_include_flags)
    set(_idl_directories)
    foreach (_directory IN LISTS ARG_INCLUDE_DIRS)
        get_filename_component(_absolute "${_directory}" ABSOLUTE)
        list(APPEND _idl_directories "${_absolute}")
        if (NOT "-I${_absolute}" IN_LIST _include_flags)
            list(APPEND _include_flags "-I${_absolute}")
        endif ()
    endforeach ()

    set(_absolute_idls)
    set(_idl_sources)
    foreach (_idl IN LISTS ARG_IDLS)
        get_filename_component(_absolute "${_idl}" ABSOLUTE)
        list(APPEND _absolute_idls "${_absolute}")
        get_filename_component(_stem "${_absolute}" NAME_WE)
        list(APPEND _idl_sources "${_gen_dir}/${_stem}_types.cc")
        # The input's own directory, so a bare #include "x.idl" resolves even when
        # INCLUDE_DIRS does not list it.
        get_filename_component(_directory "${_absolute}" DIRECTORY)
        list(APPEND _idl_directories "${_directory}")
        if (NOT "-I${_directory}" IN_LIST _include_flags)
            list(APPEND _include_flags "-I${_directory}")
        endif ()
    endforeach ()

    # --- the message packages this one imports (see the comment on IDL_DEPENDS) ---
    set(_astra_dep_idl_dirs)
    set(_astra_dep_header_dirs)
    set(_astra_dep_dds_dirs)
    foreach (_dep IN LISTS ARG_IDL_DEPENDS)
        if (NOT TARGET ${_dep})
            message(FATAL_ERROR
                "astra_generate_idl_types(${ARG_TARGET}): IDL_DEPENDS '${_dep}' is not a target")
        endif ()
        get_target_property(_dep_idl_dirs ${_dep} ASTRA_IDL_INCLUDE_DIRS)
        if (NOT _dep_idl_dirs)
            message(FATAL_ERROR
                "astra_generate_idl_types(${ARG_TARGET}): IDL_DEPENDS '${_dep}' publishes no "
                "ASTRA_IDL_INCLUDE_DIRS; only a target generated by astra_generate_idl_types() can "
                "be a dependency")
        endif ()
        foreach (_directory IN LISTS _dep_idl_dirs)
            list(APPEND _astra_dep_idl_dirs "${_directory}")
            if (NOT "-I${_directory}" IN_LIST _include_flags)
                list(APPEND _include_flags "-I${_directory}")
            endif ()
        endforeach ()
        get_target_property(_dep_header_dirs ${_dep} ASTRA_IDL_HEADER_DIRS)
        if (_dep_header_dirs)
            list(APPEND _astra_dep_header_dirs ${_dep_header_dirs})
        endif ()
        get_target_property(_dep_dds_dirs ${_dep} ASTRA_IDL_DDS_DIRS)
        if (_dep_dds_dirs)
            list(APPEND _astra_dep_dds_dirs ${_dep_dds_dirs})
        endif ()
        target_link_libraries(${ARG_TARGET} PUBLIC ${_dep})
        add_dependencies(${ARG_TARGET} ${_dep})
    endforeach ()

    # The TypeSupportPtr bridge of every input, opt in (see the comment above).
    if (ARG_TYPE_SUPPORT_BRIDGE)
        if (NOT TARGET astra::typesupport)
            message(FATAL_ERROR
                "astra_generate_idl_types(${ARG_TARGET}): TYPE_SUPPORT_BRIDGE needs astra::typesupport "
                "in this build; the generated bridge includes astra/typesupport/idl_type_support.hpp "
                "and uses the astra_rcutils error state behind it.")
        endif ()
        set(_idl_bridge_sources)
        foreach (_absolute IN LISTS _absolute_idls)
            get_filename_component(_stem "${_absolute}" NAME_WE)
            list(APPEND _idl_bridge_sources "${_gen_dir}/${_stem}_type_support.cc")
        endforeach ()
    endif ()

    # --- the Python interface of this message package (see PYTHON_PACKAGE above) ---
    set(_python_output)
    set(_python_flags)
    if (ARG_PYTHON_PACKAGE)
        set(_python_dir "${_gen_dir}/python/${ARG_PYTHON_PACKAGE}")
        # The package layout of ROS 2, from one generator run: <pkg>/msg/__init__.py holds
        # the classes, and <pkg>/__init__.py is what makes <pkg> importable at all.
        set(_python_flags --python-out "${_python_dir}/msg" --python-module __init__)
        # The package marker is empty by construction, so configure time is soon enough for
        # it; the msg/ module next to it is an output of the run below.
        file(MAKE_DIRECTORY "${_python_dir}")
        file(WRITE "${_python_dir}/__init__.py" "")
        set(_python_output "${_python_dir}/msg/__init__.py")
        if (NOT ARG_PYTHON_COMPONENT)
            set(ARG_PYTHON_COMPONENT astra_idl)
        endif ()
        # No trailing slash: the directory itself is copied, so the prefix carries
        # <datadir>/astra/python/<pkg>/msg/__init__.py. *.py only, like the astra_rclpy
        # package: a __pycache__ of a build tree import is not part of the prefix.
        install(DIRECTORY "${_python_dir}"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/astra/python"
            COMPONENT ${ARG_PYTHON_COMPONENT}
            FILES_MATCHING PATTERN "*.py" PATTERN "__pycache__" EXCLUDE)
    endif ()

    # The per type headers are not declared as outputs: their names depend on the
    # IDL content (one per type), and Ninja only needs the .cc files it compiles.
    # They are written by the same command, so they exist before the first compile.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_absolute_idls})
    add_custom_command(
        # The bridge files are outputs of the same run; without them Ninja has no rule
        # for the translation unit the opt in flag adds to the target. The Python module is
        # one more output of it, so "build the target" and "no Python module" cannot happen.
        OUTPUT ${_idl_sources} ${_idl_bridge_sources} ${_python_output}
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_gen_dir}"
        COMMAND ${_idl_msgs_gen_command} -o "${_gen_dir}" ${_include_flags} ${_python_flags}
                ${_absolute_idls}
        DEPENDS ${_absolute_idls} ${_idl_msgs_gen_dep}
        COMMENT "astra_idl: generating IDL types, schema tables and type registry for '${ARG_TARGET}'"
        VERBATIM)

    # The registry is a build product of the command above, so it exists by the time
    # anything can install: a build that skipped the generator fails loudly here
    # instead of shipping a prefix without types.
    # The type registry is installed per *package*: one shared index.json per install
    # prefix cannot work, because every generator call emits an install rule for it and
    # CMake copies whichever comes first (docs/09-type-registry.md section 2).
    if (ARG_INSTALL_REGISTRY)
        if (NOT ARG_PACKAGE)
            message(FATAL_ERROR
                "astra_generate_idl_types(${ARG_TARGET}): INSTALL_REGISTRY needs PACKAGE <name>, so the "
                "registry lands in its own directory instead of over another package index")
        endif ()
        # Trailing slash: the *contents* of the generated types directory become the
        # package directory, so the layout is types/<package>/index.json.
        #
        # REGISTRY_COMPONENT is the install COMPONENT the registry ships in, i.e. which
        # .deb carries it. The default keeps the historical behaviour (astra-idl owns the
        # registry); a message package that is a module of its own passes its own name, so
        # astra-<package>.deb carries share/astra/types/<package>/ and no package ships the
        # registry of another one.
        if (NOT ARG_REGISTRY_COMPONENT)
            set(ARG_REGISTRY_COMPONENT astra_idl)
        endif ()
        install(DIRECTORY "${_gen_dir}/types/"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/astra/types/${ARG_PACKAGE}"
            COMPONENT ${ARG_REGISTRY_COMPONENT})
    endif ()

    # The generated headers of the namespace directories this target owns. The layout
    # of the generation tree is the layout of the prefix: include/<ns>/<snake_case>.hpp
    # is exactly what the generator wrote to <gen>/<ns>/<snake_case>.hpp.
    if (ARG_INSTALL_HEADERS)
        if (NOT ARG_HEADER_COMPONENT)
            set(ARG_HEADER_COMPONENT astra_idl)
        endif ()
        foreach (_directory IN LISTS ARG_INSTALL_HEADERS)
            install(DIRECTORY "${_gen_dir}/${_directory}/"
                DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/${_directory}"
                COMPONENT ${ARG_HEADER_COMPONENT})
        endforeach ()
    endif ()

    target_sources(${ARG_TARGET} PRIVATE ${_idl_sources})
    target_include_directories(${ARG_TARGET} PUBLIC "${_gen_dir}")

    # The generated headers of the dependencies: the generated header of a type
    # #includes the generated header of the types its members name, so the directory has
    # to be reachable while this target compiles. BUILD_INTERFACE only: an installed
    # package resolves that include from <prefix>/include, where the dependency installed
    # its own headers, and a build tree path must never reach an installed export.
    foreach (_directory IN LISTS _astra_dep_header_dirs)
        target_include_directories(${ARG_TARGET} PUBLIC "$<BUILD_INTERFACE:${_directory}>")
    endforeach ()
    # The .h idlc writes for a dependency is only needed by this target's own generated C
    # (the .h of a file that #includes another one #includes the other's .h), never by a
    # consumer of the descriptors, so it stays PRIVATE.
    foreach (_directory IN LISTS _astra_dep_dds_dirs)
        target_include_directories(${ARG_TARGET} SYSTEM PRIVATE "${_directory}")
    endforeach ()

    if (_idl_bridge_sources)
        # PRIVATE: the generated headers name no astra_typesupport type, so a consumer of
        # them does not inherit the dependency; only this translation unit needs it.
        target_sources(${ARG_TARGET} PRIVATE ${_idl_bridge_sources})
        target_link_libraries(${ARG_TARGET} PRIVATE astra::typesupport)
    endif ()

    # --- the DDS descriptor of the very same types -------------------------------
    #
    # A type is a real DDS type only if a dds_topic_descriptor_t describes it, and
    # that descriptor is what idlc -l c generates. The same .idl therefore runs
    # through two tools at build time:
    #
    #   idl_msgs_gen   -> the C++ structs and the schema tables (the XCDR1 codec)
    #   idlc -l c      -> the C structs and the dds_topic_descriptor_t (the DDS type)
    #
    # and the generated headers refer to the descriptor through the flattened C
    # symbol the generator computed, so nothing here is written by hand. The C code
    # is compiled into <target>: the descriptor is data plus marshalling ops, not a
    # header only declaration.
    if (TARGET cyclone_dds::idlc)
        set(_astra_idlc_command "$<TARGET_FILE:cyclone_dds::idlc>")
        set(_astra_idlc_dep cyclone_dds::idlc)
    elseif (ASTRA_IDLC_EXECUTABLE)
        set(_astra_idlc_command "${ASTRA_IDLC_EXECUTABLE}")
        set(_astra_idlc_dep "")
    else ()
        get_filename_component(_astra_prefix_hint
            "${ASTRA_GENERATE_IDL_TYPES_FILE_DIR}/../../.." ABSOLUTE)
        find_program(ASTRA_IDLC_EXECUTABLE
            NAMES idlc
            HINTS "${_astra_prefix_hint}" ${CMAKE_PREFIX_PATH} ${CMAKE_INSTALL_PREFIX}
            PATH_SUFFIXES bin)
        if (NOT ASTRA_IDLC_EXECUTABLE)
            message(FATAL_ERROR
                "astra_generate_idl_types(${ARG_TARGET}): neither the 'cyclone_dds::idlc' target nor an "
                "installed idlc executable was found. Set ASTRA_IDLC_EXECUTABLE or add astra_cyclonedds "
                "to this build.")
        endif ()
        set(_astra_idlc_command "${ASTRA_IDLC_EXECUTABLE}")
        set(_astra_idlc_dep "")
    endif ()

    # The generated C code is C, not C++.
    if (NOT CMAKE_C_COMPILER)
        include(CheckLanguage)
        check_language(C)
        if (NOT CMAKE_C_COMPILER)
            message(FATAL_ERROR
                "astra_generate_idl_types(${ARG_TARGET}): the DDS descriptors of the generated types are C "
                "code (idlc -l c), but this project enables no C compiler.")
        endif ()
        enable_language(C)
    endif ()

    # One idlc run per input: idlc takes a single FILE argument, and the C header of a
    # file that #includes another one includes the other's generated header in turn,
    # which is why every input of this call shares one output directory. idlc gets the
    # same -I list as the generator: without it a cross package #include would not
    # resolve at all, and the .h it writes names the dependency's .h by its bare name,
    # which is why a dependency's dds directory is on this target's include path above.
    set(_dds_dir "${_gen_dir}/dds")
    set(_dds_sources)
    file(MAKE_DIRECTORY "${_dds_dir}")
    foreach (_absolute IN LISTS _absolute_idls)
        get_filename_component(_stem "${_absolute}" NAME_WE)
        add_custom_command(
            OUTPUT "${_dds_dir}/${_stem}.c" "${_dds_dir}/${_stem}.h"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${_dds_dir}"
            COMMAND ${_astra_idlc_command} -l c ${_include_flags} -o "${_dds_dir}" "${_absolute}"
            DEPENDS "${_absolute}" ${_astra_idlc_dep}
            COMMENT "idlc: DDS descriptors for '${ARG_TARGET}' (${_stem}.c)"
            VERBATIM)
        list(APPEND _dds_sources "${_dds_dir}/${_stem}.c")
    endforeach ()

    if (TARGET cyclone_dds::ddsc)
        set(_astra_ddsc_target cyclone_dds::ddsc)
    elseif (TARGET CycloneDDS::ddsc)
        set(_astra_ddsc_target CycloneDDS::ddsc)
    else ()
        find_package(CycloneDDS REQUIRED CONFIG)
        set(_astra_ddsc_target CycloneDDS::ddsc)
    endif ()

    target_sources(${ARG_TARGET} PRIVATE ${_dds_sources})
    target_link_libraries(${ARG_TARGET} PUBLIC ${_astra_ddsc_target})
    # The C header of a generated type is what a consumer includes to spell the C
    # sample (the astra_typesupport differential test does exactly that), so its
    # directory joins the target's include path. SYSTEM: idlc output is third party
    # code and its warnings are not this project's to fix.
    target_include_directories(${ARG_TARGET} SYSTEM PUBLIC "${_dds_dir}")
    # The stage of the vendored Cyclone stack only exists once its ExternalProject has
    # installed, so its include directory is named through a generator expression: a
    # configure time path would be a non-existent one (astra_typesupport and
    # astra_rmw_cyclonedds_cpp carry the same expression for the same reason).
    if (_astra_ddsc_target STREQUAL "cyclone_dds::ddsc")
        target_include_directories(${ARG_TARGET} SYSTEM PUBLIC
            "$<TARGET_PROPERTY:cyclone_dds::ddsc,INTERFACE_INCLUDE_DIRECTORIES>")
    endif ()
    # The idlc binary comes from the vendored Cyclone ExternalProject, which no
    # imported target orders against.
    if (TARGET astra_cyclonedds_vendored)
        add_dependencies(${ARG_TARGET} astra_cyclonedds_vendored)
    endif ()

    # What a target that names this one in IDL_DEPENDS reads. The inherited entries are
    # carried along, which is what makes the closure transitive (A depends on B depends on
    # C resolves C from A).
    set_property(TARGET ${ARG_TARGET} PROPERTY ASTRA_IDL_INCLUDE_DIRS
        ${_idl_directories} ${_astra_dep_idl_dirs})
    set_property(TARGET ${ARG_TARGET} PROPERTY ASTRA_IDL_HEADER_DIRS
        "${_gen_dir}" ${_astra_dep_header_dirs})
    set_property(TARGET ${ARG_TARGET} PROPERTY ASTRA_IDL_DDS_DIRS
        "${_dds_dir}" ${_astra_dep_dds_dirs})
endfunction()
