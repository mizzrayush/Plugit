add_library(plugit_mcp_core STATIC
    McpServer.cpp
    McpToolsCatalog.cpp
    McpToolsBuilder.cpp
    McpToolsSceneAndConfig.cpp
)

target_include_directories(plugit_mcp_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(plugit_mcp_core
    PUBLIC
        plugit_export
)

add_executable(plugit-mcp
    main.cpp
)

target_link_libraries(plugit-mcp
    PRIVATE
        plugit_mcp_core
)

add_custom_command(TARGET plugit-mcp POST_BUILD
    COMMAND $<TARGET_FILE:plugit-mcp> --build-mcpb "$<TARGET_FILE_DIR:plugit-mcp>/plugit-docs.mcpb"
    COMMAND $<TARGET_FILE:plugit-mcp> --build-mcpb "${CMAKE_CURRENT_SOURCE_DIR}/plugit-docs.mcpb"
    COMMENT "Packaging zero-dependency offline plugit-docs.mcpb archive"
    VERBATIM
)
