add_subdirectory(3rdparty/simple-protobuf)

spb_protobuf_generate(
        OUT_VAR PROTO_SRCS_HDRS
        PROTOS ../core/server/gen/libcore.proto
        IMPORT_DIRS ${CMAKE_SOURCE_DIR}/..
        PROTOC_OUT_DIR ${CMAKE_CURRENT_BINARY_DIR}
)

add_library(myproto STATIC ${PROTO_SRCS_HDRS})
target_link_libraries(myproto
        PUBLIC
        spb-proto
        )
target_include_directories(myproto
        PUBLIC
        ${CMAKE_CURRENT_BINARY_DIR}
        )
