add_executable(plugit-cli
    main.cpp
    CliPhase6ETools.cpp
)

target_link_libraries(plugit-cli
    PRIVATE
        plugit_export
)

plugit_copy_onnxruntime(plugit-cli)
