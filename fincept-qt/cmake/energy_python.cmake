# Provide a private stdlib interpreter for the Energy Intelligence worker on Windows x64.
if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    return()
endif()
set(_energy_arch "${CMAKE_SYSTEM_PROCESSOR}")
if(CMAKE_CXX_COMPILER_ARCHITECTURE_ID)
    set(_energy_arch "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
elseif(CMAKE_GENERATOR_PLATFORM)
    set(_energy_arch "${CMAKE_GENERATOR_PLATFORM}")
endif()
string(TOLOWER "${_energy_arch}" _energy_arch)
if(NOT _energy_arch MATCHES "^(amd64|x86_64|x64)$")
    return()
endif()

set(VELO_ENERGY_PYTHON_ARCHIVE "" CACHE FILEPATH "Local copy of the pinned official Windows x64 embedded CPython ZIP for offline builds")
set(_energy_python_dir "${CMAKE_CURRENT_BINARY_DIR}/_energy_python")
set(_energy_python_recipe "${CMAKE_CURRENT_LIST_DIR}/prepare_energy_python.cmake")
set(_energy_python_deps "${_energy_python_recipe}")
if(VELO_ENERGY_PYTHON_ARCHIVE)
    list(APPEND _energy_python_deps "${VELO_ENERGY_PYTHON_ARCHIVE}")
endif()

add_custom_command(
    OUTPUT "${_energy_python_dir}/prepared"
    COMMAND "${CMAKE_COMMAND}" "-DENERGY_PYTHON_DIR=${_energy_python_dir}"
        "-DENERGY_PYTHON_ARCHIVE=${VELO_ENERGY_PYTHON_ARCHIVE}"
        -P "${_energy_python_recipe}"
    DEPENDS ${_energy_python_deps}
    VERBATIM)
add_custom_target(velo_energy_python
    COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
        "${_energy_python_dir}/payload" "$<TARGET_FILE_DIR:VeloTerminal>/energy-runtime"
    DEPENDS "${_energy_python_dir}/prepared"
    VERBATIM)
add_dependencies(VeloTerminal velo_energy_python)
install(DIRECTORY "${_energy_python_dir}/payload/" DESTINATION energy-runtime COMPONENT core)
