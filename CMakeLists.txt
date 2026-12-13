cmake_minimum_required(VERSION 3.16)

# The Python package owns the version; the library reports the same one.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/python/dunnock/__init__.py" version_line REGEX "^__version__ = ")
string(REGEX REPLACE "^__version__ = \"([^\"]+)\"$" "\\1" DUNNOCK_VERSION "${version_line}")

# A library built elsewhere, for the wheel only: CI builds the Windows DLL with MinGW-w64 in a Linux container
# (CONTRIBUTING.md, "Windows") and packs it into the Windows wheel here, with no compiler.
set(DUNNOCK_PREBUILT_LIBRARY "" CACHE STRING "Path of a built dunnock library to put into the wheel")
if(DUNNOCK_PREBUILT_LIBRARY)
  project(dunnock VERSION ${DUNNOCK_VERSION} LANGUAGES NONE)
  if(NOT SKBUILD)
    message(FATAL_ERROR "DUNNOCK_PREBUILT_LIBRARY is for building the wheel only.")
  endif()
  file(TO_CMAKE_PATH "${DUNNOCK_PREBUILT_LIBRARY}" prebuilt)
  get_filename_component(prebuilt "${prebuilt}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
  if(NOT EXISTS "${prebuilt}")
    message(FATAL_ERROR "DUNNOCK_PREBUILT_LIBRARY: ${prebuilt} does not exist.")
  endif()
  install(FILES "${prebuilt}" DESTINATION dunnock)
  return()
endif()

project(dunnock VERSION ${DUNNOCK_VERSION} LANGUAGES CXX)

if(MSVC)
  message(FATAL_ERROR "dunnock builds with GCC or Clang. On Windows use MinGW-w64; see CONTRIBUTING.md.")
endif()

include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Plain IEEE arithmetic: no contraction into fused multiply-add, no fast math, no -march. These flags are the
# whole optimisation set, so every build type compiles the same code (and keeps assert()).
set(DUNNOCK_FLAGS_LIST -O2 -ffp-contract=off -fno-fast-math -fvisibility=hidden -fvisibility-inlines-hidden)
foreach(config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
  set(CMAKE_CXX_FLAGS_${config} "")
endforeach()

set(CLIPPER2_TAG "Clipper2_2.0.1")
set(CLIPPER2_COMMIT "21ebba05db8894f0c7217ad35ea518080f324946")
set(CLIPPER2_LIB "${CMAKE_CURRENT_SOURCE_DIR}/third_party/clipper2/CPP/Clipper2Lib")

file(GLOB ENGINE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
add_library(dunnock SHARED ${ENGINE_SOURCES}
            "${CLIPPER2_LIB}/src/clipper.engine.cpp" "${CLIPPER2_LIB}/src/clipper.offset.cpp")
target_compile_options(dunnock PRIVATE ${DUNNOCK_FLAGS_LIST})
target_include_directories(dunnock
  PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>" "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
  PRIVATE "${CLIPPER2_LIB}/include")

# sha256 over the engine source, the same text that `sha256sum` prints for the sorted file list:
#   find include src third_party -type f | LC_ALL=C sort | xargs sha256sum | sha256sum
file(GLOB_RECURSE digest_files RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/include/*" "${CMAKE_CURRENT_SOURCE_DIR}/src/*"
     "${CMAKE_CURRENT_SOURCE_DIR}/third_party/*")
list(SORT digest_files)
set(digest_text "")
foreach(path IN LISTS digest_files)
  file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/${path}" file_digest)
  string(APPEND digest_text "${file_digest}  ${path}\n")
endforeach()
string(SHA256 DUNNOCK_SOURCE_SHA256 "${digest_text}")

string(REPLACE ";" " " DUNNOCK_FLAGS "${DUNNOCK_FLAGS_LIST}")
target_compile_definitions(dunnock PRIVATE
  DUNNOCK_VERSION="${PROJECT_VERSION}"
  DUNNOCK_SOURCE_SHA256="${DUNNOCK_SOURCE_SHA256}"
  DUNNOCK_DEPENDENCIES="clipper2=${CLIPPER2_TAG}@${CLIPPER2_COMMIT}"
  DUNNOCK_FLAGS="${DUNNOCK_FLAGS}")

# The C++ runtime is linked in, and only the dunnock_* functions are exported.
if(WIN32)
  # No link time in the PE header or the export table, so two builds of the same source give the same bytes.
  target_link_options(dunnock PRIVATE -static -static-libgcc -static-libstdc++ -Wl,--exclude-all-symbols
                      -Wl,--no-insert-timestamp -s)
  set_target_properties(dunnock PROPERTIES PREFIX "")
elseif(APPLE)
  # The system's libc++ is always present; -fvisibility=hidden leaves only the dunnock_* functions exported.
else()
  target_link_options(dunnock PRIVATE -static-libgcc -static-libstdc++ -Wl,--exclude-libs,ALL -Wl,--no-undefined
                      -Wl,-z,defs "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/cmake/exports.map" -s)
  set_property(TARGET dunnock APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/exports.map")
endif()

if(SKBUILD)
  # The wheel holds the library inside the Python package, which loads it by path.
  install(FILES "$<TARGET_FILE:dunnock>" DESTINATION dunnock)
else()
  include(CMakePackageConfigHelpers)
  set(config_dir "${CMAKE_INSTALL_LIBDIR}/cmake/dunnock")
  install(TARGETS dunnock EXPORT dunnockTargets
          LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
          ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
          RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
  install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
  install(EXPORT dunnockTargets NAMESPACE dunnock:: DESTINATION "${config_dir}")
  configure_package_config_file(cmake/dunnockConfig.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/dunnockConfig.cmake"
                                INSTALL_DESTINATION "${config_dir}")
  write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/dunnockConfigVersion.cmake"
                                   COMPATIBILITY SameMajorVersion)
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/dunnockConfig.cmake" "${CMAKE_CURRENT_BINARY_DIR}/dunnockConfigVersion.cmake"
          DESTINATION "${config_dir}")
  install(FILES LICENSE NOTICE DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/dunnock")
  install(FILES third_party/clipper2/LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/dunnock" RENAME LICENSE.clipper2)
endif()
