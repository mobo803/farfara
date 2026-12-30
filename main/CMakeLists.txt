get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
file(GLOB APP "${ROOT}/src/*/*.cpp")
file(GLOB BOARD "${CMAKE_CURRENT_LIST_DIR}/*.cpp")
set(OUT "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(GENERATED "${OUT}/assets.cpp" "${OUT}/vocabulary.cpp" "${OUT}/version.hpp" "${OUT}/ota_public.hpp")
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
  file(MAKE_DIRECTORY "${OUT}")
  set_source_files_properties(${GENERATED} PROPERTIES GENERATED TRUE)
endif()

idf_component_register(SRCS ${BOARD} ${APP} "${OUT}/assets.cpp" "${OUT}/vocabulary.cpp"
    INCLUDE_DIRS "." "${ROOT}/src" PRIV_INCLUDE_DIRS "${OUT}")

idf_build_get_property(PYTHON PYTHON)
file(GLOB TOOLS "${ROOT}/tools/*.py")
add_custom_command(OUTPUT ${GENERATED}
    COMMAND "${PYTHON}" "${ROOT}/tools/generate.py" "${OUT}" "${PROJECT_VERSION}"
    DEPENDS ${TOOLS} "${ROOT}/data/vocabulary.jsonl" "${ROOT}/CMakeLists.txt"
    VERBATIM)
