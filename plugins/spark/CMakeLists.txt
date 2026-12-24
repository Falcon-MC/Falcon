# spark profiler as an internal Falcon plugin: everything spark needs is fetched here, nothing
# leaks into the server's own dependency set
cmake_minimum_required(VERSION 3.29)

# gcc's P1689 dependency scan through ccache emits an unusable depfile: no ccache for these
# third-party trees (the server keeps its own launcher)
set(CMAKE_CXX_COMPILER_LAUNCHER "")
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

include(FetchContent)

# the four header-only/library deps spark's CMakeLists find_package()s with no conan here
FetchContent_Declare(concurrentqueue
        GIT_REPOSITORY https://github.com/cameron314/concurrentqueue.git
        GIT_TAG v1.0.4)
FetchContent_Declare(tomlplusplus
        GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git
        GIT_TAG v3.4.0)
FetchContent_Declare(nlohmann_json
        GIT_REPOSITORY https://github.com/nlohmann/json.git
        GIT_TAG v3.12.0)
FetchContent_Declare(cpptrace
        GIT_REPOSITORY https://github.com/jeremy-rifkin/cpptrace.git
        GIT_TAG v1.0.4)
# gcc 16's module scanner chokes on cpptrace's optional C++20 module wrapper: cpptrace ships
# an official switch to skip it, the static library is complete without it
set(CPPTRACE_DISABLE_CXX_20_MODULES ON)
# spark's signal handler needs a signal-safe unwind: only the libunwind backend provides one
set(CPPTRACE_UNWIND_WITH_LIBUNWIND ON)
set(CPPTRACE_UNWIND_WITH_UNWIND OFF)
# cpptrace's pkg-config branch never matches (it checks libunwind_FOUND instead of
# LIBUNWIND_FOUND), so its find_library fallback always picks the shared system library,
# which crashes in-process at first unwind (function-pointer table only relocates inside
# an executable): pre-seed the cache variables the fallback consumes
set(SPARK_LIBUNWIND_DIR "${CMAKE_CURRENT_BINARY_DIR}/libunwind-static")
set(SPARK_LIBUNWIND_INSTALL "${SPARK_LIBUNWIND_DIR}/install")
set(SPARK_LIBUNWIND_STATIC "${SPARK_LIBUNWIND_INSTALL}/lib/libunwind.a")
set(LIBUNWIND "${SPARK_LIBUNWIND_STATIC}" CACHE FILEPATH "libunwind for cpptrace" FORCE)
set(LIBUNWIND_INCLUDE_DIRS "${SPARK_LIBUNWIND_INSTALL}/include" CACHE PATH "" FORCE)

FetchContent_MakeAvailable(concurrentqueue tomlplusplus nlohmann_json cpptrace)

if (NOT TARGET concurrentqueue::concurrentqueue)
    add_library(concurrentqueue::concurrentqueue ALIAS concurrentqueue)
endif ()
# spark includes "moodycamel/concurrentqueue.h": that layout only exists in the installed
# package, so mirror the repo headers under a moodycamel/ prefix for the build tree
set(CONCURRENTQUEUE_SHIM "${CMAKE_CURRENT_BINARY_DIR}/concurrentqueue-include")
file(COPY "${concurrentqueue_SOURCE_DIR}/" DESTINATION "${CONCURRENTQUEUE_SHIM}/moodycamel"
        FILES_MATCHING PATTERN "*.h")
target_include_directories(concurrentqueue INTERFACE "$<BUILD_INTERFACE:${CONCURRENTQUEUE_SHIM}>")
# toml.hpp lives at the repo root, the interface target only carries include/
if (TARGET tomlplusplus_tomlplusplus)
    target_include_directories(tomlplusplus_tomlplusplus INTERFACE "${tomlplusplus_SOURCE_DIR}")
endif ()

# spark runs find_package(<pkg> REQUIRED) for the deps above: empty config stubs route the calls
# to the targets FetchContent already created
set(SPARK_STUB_DIR "${CMAKE_CURRENT_BINARY_DIR}/spark-dep-stubs")
file(MAKE_DIRECTORY "${SPARK_STUB_DIR}")
foreach (pkg IN ITEMS concurrentqueue tomlplusplus nlohmann_json cpptrace)
    set(${pkg}_DIR "${SPARK_STUB_DIR}" CACHE STRING "" FORCE)
    file(WRITE "${SPARK_STUB_DIR}/${pkg}Config.cmake" "# targets provided by FetchContent in plugins/spark\n")
endforeach ()

# system libunwind ships shared-only and its function-pointer table fails to relocate inside a
# shared object (SIGSEGV/PLT errors at first unwind): build a static PIC copy, spark's conan
# package provides the same thing
include(ExternalProject)
set(SPARK_LIBUNWIND_SOURCE "${SPARK_LIBUNWIND_DIR}/src/spark_libunwind")
ExternalProject_Add(spark_libunwind
        URL https://github.com/libunwind/libunwind/releases/download/v1.8.1/libunwind-1.8.1.tar.gz
        PREFIX "${SPARK_LIBUNWIND_DIR}"
        CONFIGURE_COMMAND "${SPARK_LIBUNWIND_SOURCE}/configure" "--prefix=${SPARK_LIBUNWIND_INSTALL}"
                "--disable-shared" "--enable-static" "--disable-tests" "--disable-documentation"
                "--disable-minidebuginfo" "--disable-zlibdebuginfo"
                "CC=${CMAKE_C_COMPILER}" "CFLAGS=-fPIC -O2 -g -fno-omit-frame-pointer"
        BUILD_COMMAND make
        INSTALL_COMMAND make install
        BUILD_BYPRODUCTS "${SPARK_LIBUNWIND_STATIC}")

# spark expects a conan-style package folder; point the imported target at the static archive
file(MAKE_DIRECTORY "${SPARK_STUB_DIR}/libunwind-config")
set(libunwind_DIR "${SPARK_STUB_DIR}/libunwind-config" CACHE STRING "" FORCE)
file(WRITE "${SPARK_STUB_DIR}/libunwind-config/libunwindConfig.cmake" "\
if(NOT TARGET libunwind::unwind)
    add_library(libunwind::unwind UNKNOWN IMPORTED)
    set_target_properties(libunwind::unwind PROPERTIES
IMPORTED_LOCATION \"${SPARK_LIBUNWIND_STATIC}\")
endif()
")

set(ENDSTONE_SPARK_BUILD_SELFTEST OFF CACHE BOOL "" FORCE)
set(ENDSTONE_SPARK_BUILD_PLUGIN OFF CACHE BOOL "" FORCE)
set(ENDSTONE_SPARK_GATEWAY_SAMPLER_TESTS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(spark
        GIT_REPOSITORY https://github.com/EndstoneMC/spark.git
        GIT_TAG 2656b5315d17815fdabb420aa26c33d0eafea69f)
FetchContent_MakeAvailable(spark)

# the profile must identify its host as Falcon: upstream hardcodes Endstone/BDS
# branding in the proto writers and bytebin source tags. Rewritten on every
# configure (idempotent string swaps) so a fresh fetch lands correct too.
set(SPARK_SRC "${spark_SOURCE_DIR}/src")
foreach (pair IN ITEMS
        "proto/sampler_data.cpp|pw.string(2, \"Endstone\")|pw.string(2, \"Falcon\")"
        "proto/sampler_data.cpp|pw.string(8, \"Endstone\")|pw.string(8, \"Falcon\")"
        "proto/health_data.cpp|platform_writer.string(2, \"Endstone\")|platform_writer.string(2, \"Falcon\")"
        "proto/health_data.cpp|platform_writer.string(8, \"Endstone\")|platform_writer.string(8, \"Falcon\")"
        "core/profiler/profiler_export.cpp|endstone-spark |falcon-spark "
        "core/profiler/profiler_export.cpp|\"BDS executable SHA-256\"|\"Server executable SHA-256\""
        "application/command/command_registry.cpp|endstone-spark |falcon-spark "
        "application/health/health_command_report.cpp|endstone-spark/|falcon-spark/"
        "application/profiler/profile_exporter.cpp|endstone-spark/|falcon-spark/"
        "application/profiler/profiler_open_orchestrator.cpp|endstone-spark/|falcon-spark/")
    string(REPLACE "|" ";" parts "${pair}")
    list(GET parts 0 rel)
    list(GET parts 1 from)
    list(GET parts 2 to)
    set(path "${SPARK_SRC}/${rel}")
    if (EXISTS "${path}")
        file(READ "${path}" content)
        string(REPLACE "${from}" "${to}" content "${content}")
        file(WRITE "${path}" "${content}")
    endif ()
endforeach ()

file(GLOB SPARK_PLUGIN_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
falcon_add_internal_plugin(FalconSpark ${SPARK_PLUGIN_SOURCES})
target_include_directories(FalconSpark PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
# whole-archive: the archive renders before cpptrace on the link line, and a plain archive
# is only searched for symbols undefined at that point — whole loading guarantees the
# _U<arch>_* definitions are in, and --as-needed then drops the shared system libunwind.
# the generic archive alone suffices: it is built with the local-unwind symbols and the
# per-arch archive would duplicate its members
target_link_libraries(FalconSpark PRIVATE spark_application
        "-Wl,--whole-archive" "${SPARK_LIBUNWIND_STATIC}" "-Wl,--no-whole-archive")
target_link_options(FalconSpark PRIVATE "-Wl,--as-needed")
add_dependencies(FalconSpark spark_libunwind)
