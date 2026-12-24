add_library(plugit_export STATIC
    ExportPlanner.cpp
    ExportValidator.cpp
    EmbeddedAudioCodegen.cpp
    ManifestCodegen.cpp
    PortableExportGen.cpp
    WslLinuxBuilder.cpp
    OfflineRenderer.cpp
    ExportBuilder.cpp
    InstallerCodegen.cpp
    BatchSuiteExporter.cpp
)

target_include_directories(plugit_export
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(plugit_export
    PUBLIC
        plugit_model
)
