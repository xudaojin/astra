# Protobuf discovery for Astra.
#
# The system protobuf installation ships pkg-config metadata but no CMake package
# config, so every module finds it through this one function instead of hand
# rolling find_path/find_library rules. Creates the imported target astra::protobuf.
function(astra_find_protobuf)
    if (TARGET astra::protobuf)
        return()
    endif ()

    find_package(PkgConfig QUIET)
    if (PkgConfig_FOUND)
        pkg_check_modules(ASTRA_PROTOBUF_PC QUIET protobuf)
    endif ()

    find_path(ASTRA_PROTOBUF_INCLUDE_DIR
        NAMES google/protobuf/message.h
        HINTS ${ASTRA_PROTOBUF_PC_INCLUDE_DIRS})
    find_library(ASTRA_PROTOBUF_LIBRARY
        NAMES protobuf
        HINTS ${ASTRA_PROTOBUF_PC_LIBRARY_DIRS})
    find_program(ASTRA_PROTOC_EXECUTABLE NAMES protoc)

    if (NOT ASTRA_PROTOBUF_INCLUDE_DIR OR NOT ASTRA_PROTOBUF_LIBRARY)
        message(FATAL_ERROR
            "astra_find_protobuf: protobuf headers or library not found "
            "(install libprotobuf-dev or set ASTRA_PROTOBUF_INCLUDE_DIR/ASTRA_PROTOBUF_LIBRARY)")
    endif ()
    if (NOT ASTRA_PROTOC_EXECUTABLE)
        message(FATAL_ERROR "astra_find_protobuf: protoc not found")
    endif ()

    add_library(astra_protobuf INTERFACE)
    add_library(astra::protobuf ALIAS astra_protobuf)
    # Keep the installed name identical to the in-tree alias (astra::protobuf).
    set_target_properties(astra_protobuf PROPERTIES EXPORT_NAME protobuf)
    target_include_directories(astra_protobuf SYSTEM INTERFACE ${ASTRA_PROTOBUF_INCLUDE_DIR})
    target_link_libraries(astra_protobuf INTERFACE ${ASTRA_PROTOBUF_LIBRARY})

    # Modules link astra::protobuf like any other Astra target, so it has to join the
    # install export set; otherwise install(EXPORT astraTargets) rejects the modules
    # that depend on it ("target ... not in any export set").
    install(TARGETS astra_protobuf EXPORT astraTargets)

    message(STATUS "astra: protobuf headers=${ASTRA_PROTOBUF_INCLUDE_DIR} "
        "lib=${ASTRA_PROTOBUF_LIBRARY} protoc=${ASTRA_PROTOC_EXECUTABLE}")
endfunction()
