# ONNX Runtime, prebuilt by Microsoft: the onnxruntime target to link, and the files that have to sit beside any
# executable that links it.
FetchContent_Declare(
    onnxruntime
    URL      https://github.com/microsoft/onnxruntime/releases/download/v1.32.0/onnxruntime-win-x64-1.32.0.zip
    URL_HASH SHA256=aaa1d04fcf86bd31e84b90bc0cbde80e632bd0720dcc5d8ba05c4fe45c09d127
    DOWNLOAD_EXTRACT_TIMESTAMP OFF
)
FetchContent_MakeAvailable(onnxruntime)

add_library(onnxruntime SHARED IMPORTED GLOBAL)
set_target_properties(onnxruntime PROPERTIES
    IMPORTED_LOCATION ${onnxruntime_SOURCE_DIR}/lib/onnxruntime.dll
    IMPORTED_IMPLIB ${onnxruntime_SOURCE_DIR}/lib/onnxruntime.lib
    INTERFACE_INCLUDE_DIRECTORIES ${onnxruntime_SOURCE_DIR}/include)

# The engine links the C++ runtime statically, but this DLL wants it as DLLs (dumpbin /dependents lists these four).
# Shipped beside it, the engine still needs no Visual C++ Redistributable.
set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP ON)
include(InstallRequiredSystemLibraries)
set(ADAGIO_RUNTIME_FILES ${onnxruntime_SOURCE_DIR}/lib/onnxruntime.dll)
foreach(name msvcp140.dll msvcp140_1.dll vcruntime140.dll vcruntime140_1.dll)
    set(found ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS})
    list(FILTER found INCLUDE REGEX "[/\\\\]${name}$")
    if(NOT found)
        message(FATAL_ERROR "${name} isn't in this Visual Studio's redistributable folder")
    endif()
    list(APPEND ADAGIO_RUNTIME_FILES ${found})
endforeach()

# Beside the executable, not on PATH: System32 has an older onnxruntime.dll of Windows' own, which is found last.
function(adagio_ship_runtime_files target)
    if(NOT TARGET AdagioRuntimeFiles)
        add_custom_target(AdagioRuntimeFiles
            COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${target}>
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ADAGIO_RUNTIME_FILES} $<TARGET_FILE_DIR:${target}>)
    endif()
    add_dependencies(${target} AdagioRuntimeFiles)
endfunction()