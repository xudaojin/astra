# Captured at definition time: when the file is consumed from an installed
# package this is "<prefix>/lib/cmake/astra", so "../../.." is the prefix.
set(ASTRA_GENERATE_MESSAGES_FILE_DIR "${CMAKE_CURRENT_LIST_DIR}")

# Message generation for Astra modules.
#
# astra_generate_messages(TARGET <target>
#                         PROTOS <a.proto> [<b.proto> ...]
#                         [INCLUDE_DIRS <dir> ...])
#
# Generates, inside the build tree:
#   * the protoc message classes  <stem>.pb.h / <stem>.pb.cc
#   * the Astra type metadata     <stem>.astra.hpp / <stem>.astra.cc
# for every .proto listed in PROTOS, then adds the .cc files to <target>, puts
# the generation directory on the target's include path (PUBLIC, so consumers of
# the generated headers see <stem>.pb.h) and links astra::protobuf (also PUBLIC:
# the generated headers include protobuf headers).
#
# MUST be called after add_executable()/add_library() for <target>: it attaches
# sources and usage requirements to an existing target. The target also has to
# link astra::typesupport itself, because the generated .astra.cc calls
# astra::typesupport::register_type_support(); astra_idl does not depend on any
# runtime module, so it cannot add that link for you.
#
# PROTOS must list every .proto that carries a message you want generated: the
# files are passed to protoc by absolute path with their own directory as an
# include root, so the output is flat (<gen_dir>/<stem>.pb.h) and imports have
# to resolve through the import root of the listing (bare file names, or
# INCLUDE_DIRS). Files without messages are skipped by astra_gen; their .pb.h is
# still generated, so an enum-only dependency can be listed too.
#
# The generated sources are build products; do not add them to an install
# export set (astra::protobuf is a build tree target and is not exportable).

function(astra_generate_messages)
    cmake_parse_arguments(ARG "" "TARGET" "PROTOS;INCLUDE_DIRS" ${ARGN})

    if (NOT ARG_TARGET)
        message(FATAL_ERROR "astra_generate_messages: TARGET is required")
    endif ()
    if (NOT ARG_PROTOS)
        message(FATAL_ERROR "astra_generate_messages(${ARG_TARGET}): PROTOS is required")
    endif ()
    if (NOT TARGET ${ARG_TARGET})
        message(FATAL_ERROR
            "astra_generate_messages(${ARG_TARGET}): '${ARG_TARGET}' is not a target. Call this "
            "function after add_executable()/add_library().")
    endif ()
    # In-tree builds run the generator through its target; a consumer that only has
    # the installed package has bin/astra_gen instead, so fall back to a discovered
    # executable. Without this the installed middleware could not generate messages,
    # which is the main thing a consumer needs it for.
    if (TARGET astra_gen)
        set(_astra_gen_command "$<TARGET_FILE:astra_gen>")
        set(_astra_gen_dep astra_gen)
    else ()
        get_filename_component(_astra_prefix_hint
            "${ASTRA_GENERATE_MESSAGES_FILE_DIR}/../../.." ABSOLUTE)
        find_program(ASTRA_GEN_EXECUTABLE
            NAMES astra_gen
            HINTS "${_astra_prefix_hint}" ${CMAKE_PREFIX_PATH} ${CMAKE_INSTALL_PREFIX}
            PATH_SUFFIXES bin)
        if (NOT ASTRA_GEN_EXECUTABLE)
            message(FATAL_ERROR
                "astra_generate_messages(${ARG_TARGET}): neither the 'astra_gen' target nor an installed "
                "astra_gen executable was found. Set ASTRA_GEN_EXECUTABLE or add astra_idl to this build.")
        endif ()
        set(_astra_gen_command "${ASTRA_GEN_EXECUTABLE}")
        set(_astra_gen_dep "")
    endif ()

    if (NOT TARGET astra::protobuf)
        include(astra_protobuf)
        astra_find_protobuf()
    endif ()
    if (NOT ASTRA_PROTOC_EXECUTABLE)
        message(FATAL_ERROR
            "astra_generate_messages(${ARG_TARGET}): ASTRA_PROTOC_EXECUTABLE is not set; "
            "astra_find_protobuf() must run before this function.")
    endif ()

    set(_gen_dir "${CMAKE_CURRENT_BINARY_DIR}/astra_generated/${ARG_TARGET}")
    file(MAKE_DIRECTORY "${_gen_dir}")

    set(_include_flags)
    foreach (_directory IN LISTS ARG_INCLUDE_DIRS)
        get_filename_component(_absolute "${_directory}" ABSOLUTE)
        list(APPEND _include_flags "-I${_absolute}")
    endforeach ()

    set(_absolute_protos)
    set(_protobuf_sources)
    set(_protobuf_headers)
    set(_astra_sources)
    set(_astra_headers)
    set(_stems)

    foreach (_proto IN LISTS ARG_PROTOS)
        get_filename_component(_absolute "${_proto}" ABSOLUTE)
        get_filename_component(_file_name "${_absolute}" NAME)
        string(REGEX REPLACE "\\.[^.]*$" "" _stem "${_file_name}")
        if (_stem IN_LIST _stems)
            message(FATAL_ERROR
                "astra_generate_messages(${ARG_TARGET}): two PROTOS entries generate '${_stem}.astra.*'")
        endif ()
        list(APPEND _stems "${_stem}")
        get_filename_component(_directory "${_absolute}" DIRECTORY)
        list(APPEND _absolute_protos "${_absolute}")
        if (NOT "-I${_directory}" IN_LIST _include_flags)
            list(APPEND _include_flags "-I${_directory}")
        endif ()
        list(APPEND _protobuf_sources "${_gen_dir}/${_stem}.pb.cc")
        list(APPEND _protobuf_headers "${_gen_dir}/${_stem}.pb.h")

        # astra_gen writes nothing for a .proto without messages, and a declared
        # build product that never appears would break the build. Ask protoc once
        # per file at configure time which files declare a message; the .proto files
        # are registered as configure dependencies below, so adding a message to a
        # previously empty file re-runs this decision.
        set(_probe "${_gen_dir}/.probe.descriptor.pb")
        execute_process(
            COMMAND "${ASTRA_PROTOC_EXECUTABLE}" "--descriptor_set_out=${_probe}"
            ${_include_flags} "${_absolute}"
            RESULT_VARIABLE _probe_result
            OUTPUT_QUIET
            ERROR_VARIABLE _probe_error)
        if (NOT _probe_result EQUAL 0)
            message(FATAL_ERROR
                "astra_generate_messages(${ARG_TARGET}): protoc rejected '${_absolute}':\n${_probe_error}")
        endif ()
        execute_process(
            COMMAND "${ASTRA_PROTOC_EXECUTABLE}" --decode=google.protobuf.FileDescriptorSet
            "--proto_path=${ASTRA_PROTOBUF_INCLUDE_DIR}" google/protobuf/descriptor.proto
            INPUT_FILE "${_probe}"
            RESULT_VARIABLE _decode_result
            OUTPUT_VARIABLE _decoded
            ERROR_VARIABLE _decode_error)
        if (NOT _decode_result EQUAL 0)
            message(FATAL_ERROR
                "astra_generate_messages(${ARG_TARGET}): cannot inspect the descriptor of "
                "'${_absolute}' (is ASTRA_PROTOBUF_INCLUDE_DIR='${ASTRA_PROTOBUF_INCLUDE_DIR}' the "
                "protobuf include directory?):\n${_decode_error}")
        endif ()
        file(REMOVE "${_probe}")
        string(FIND "${_decoded}" "message_type {" _message_position)
        if (NOT _message_position EQUAL -1)
            list(APPEND _astra_sources "${_gen_dir}/${_stem}.astra.cc")
            list(APPEND _astra_headers "${_gen_dir}/${_stem}.astra.hpp")
        endif ()
    endforeach ()

    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_absolute_protos})

    add_custom_command(
        OUTPUT ${_protobuf_sources} ${_protobuf_headers}
        COMMAND "${ASTRA_PROTOC_EXECUTABLE}" "--cpp_out=${_gen_dir}" ${_include_flags}
        ${_absolute_protos}
        DEPENDS ${_absolute_protos}
        COMMENT "astra_idl: generating protobuf classes for '${ARG_TARGET}'"
        VERBATIM)

    set(_descriptor "${_gen_dir}/${ARG_TARGET}.descriptor.pb")
    add_custom_command(
        OUTPUT "${_descriptor}"
        COMMAND "${ASTRA_PROTOC_EXECUTABLE}" "--descriptor_set_out=${_descriptor}"
        --include_imports ${_include_flags} ${_absolute_protos}
        DEPENDS ${_absolute_protos}
        COMMENT "astra_idl: collecting the descriptor set of '${ARG_TARGET}'"
        VERBATIM)

    if (_astra_sources)
        add_custom_command(
            OUTPUT ${_astra_sources} ${_astra_headers}
            COMMAND ${_astra_gen_command} "${_descriptor}" "${_gen_dir}"
            DEPENDS "${_descriptor}" ${_astra_gen_dep}
            COMMENT "astra_idl: generating Astra type metadata for '${ARG_TARGET}'"
            VERBATIM)
    else ()
        message(STATUS
            "astra_idl: '${ARG_TARGET}' lists no message definition, only protobuf classes are generated")
    endif ()

    target_sources(${ARG_TARGET} PRIVATE
        ${_protobuf_sources} ${_protobuf_headers} ${_astra_sources} ${_astra_headers})
    target_include_directories(${ARG_TARGET} PUBLIC "${_gen_dir}")
    target_link_libraries(${ARG_TARGET} PUBLIC astra::protobuf)
endfunction()
