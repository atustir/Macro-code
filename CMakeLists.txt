cmake_minimum_required(VERSION 3.22)

project(code_macro LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(MOD_ID "code_macro" CACHE STRING "LeviLauncher mod package directory name")
set(MOD_NAME "Code Macro" CACHE STRING "LeviLauncher mod display name")
set(MOD_AUTHOR "ATUSTIR | bad at inglish" CACHE STRING "LeviLauncher mod author")
set(MOD_VERSION "1.0.0 beta" CACHE STRING "LeviLauncher mod version")
set(MOD_LIBRARY_NAME "CodeMacro" CACHE STRING "Native library name without lib prefix or .so suffix")
set(MOD_MINECRAFT_VERSIONS "[\"1.26.*\"]" CACHE STRING "Raw JSON array for manifest minecraft_versions")
set(MOD_ICON "icon.png" CACHE STRING "Optional package-relative icon path")
set(CODE_MACRO_DEX "" CACHE FILEPATH "Path to the classes.dex built from the Java sources")

set(MOD_SOURCES
 main.cpp
 Config.cpp
 CodeMacroMod.cpp
 JavaBridge.cpp
 Actuator.cpp
 CameraTap.cpp
 BlockActions.cpp
 BlockApi.cpp
 ScriptEngine.cpp
)

include(FetchContent)

FetchContent_Declare(
 preloader_android
 GIT_REPOSITORY https://github.com/LiteLDev/preloader-android.git
 GIT_TAG main
 SOURCE_SUBDIR cmake/preloader-sdk
)
FetchContent_Declare(nlohmann_json GIT_REPOSITORY https://github.com/nlohmann/json.git GIT_TAG v3.11.3)
FetchContent_Declare(boost_pfr GIT_REPOSITORY https://github.com/boostorg/pfr.git GIT_TAG boost-1.88.0)
FetchContent_Declare(magic_enum GIT_REPOSITORY https://github.com/Neargye/magic_enum.git GIT_TAG v0.9.7)
FetchContent_Declare(fmt GIT_REPOSITORY https://github.com/fmtlib/fmt.git GIT_TAG 11.2.0)
FetchContent_Declare(lua_src GIT_REPOSITORY https://github.com/lua/lua.git GIT_TAG v5.4.8)
set(FMT_DOC OFF CACHE BOOL "Disable fmt docs" FORCE)
set(FMT_TEST OFF CACHE BOOL "Disable fmt tests" FORCE)
set(FMT_INSTALL OFF CACHE BOOL "Disable fmt install rules" FORCE)
FetchContent_MakeAvailable(preloader_android nlohmann_json boost_pfr magic_enum fmt)

FetchContent_GetProperties(preloader_android)
set(LEVI_PRELOADER_INCLUDE_DIR "${preloader_android_SOURCE_DIR}/include")

if(NOT ANDROID)
 set(LEVI_GENERATED_CONFIG_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated-config")
 add_executable(levi_config_generator config_generator.cpp Config.cpp)
 target_include_directories(levi_config_generator PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${LEVI_PRELOADER_INCLUDE_DIR}")
 target_compile_definitions(levi_config_generator PRIVATE PL_CONFIG_NO_RUNTIME)
 target_link_libraries(levi_config_generator PRIVATE nlohmann_json::nlohmann_json Boost::pfr magic_enum::magic_enum)
 add_custom_target(levi_generate_config
 COMMAND levi_config_generator "${LEVI_GENERATED_CONFIG_DIR}"
 DEPENDS levi_config_generator
 COMMENT "Generating config.json and config.schema.json"
 VERBATIM)
 return()
endif()

FetchContent_MakeAvailable(lua_src)
set(LUA_SOURCES)
foreach(f lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject lopcodes lparser lstate lstring ltable ltm lundump lvm lzio lauxlib lbaselib lcorolib lmathlib lstrlib ltablib lutf8lib)
 list(APPEND LUA_SOURCES "${lua_src_SOURCE_DIR}/${f}.c")
endforeach()
set_source_files_properties(${LUA_SOURCES} PROPERTIES LANGUAGE CXX COMPILE_OPTIONS "-w;-fexceptions")

if(NOT DEFINED LEVI_PACKAGE_CONFIG_DIR)
 set(LEVI_PACKAGE_CONFIG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/config" CACHE PATH "Directory containing config.json and config.schema.json")
endif()
get_filename_component(LEVI_PACKAGE_CONFIG_DIR "${LEVI_PACKAGE_CONFIG_DIR}" ABSOLUTE)
if(NOT IS_DIRECTORY "${LEVI_PACKAGE_CONFIG_DIR}")
 message(FATAL_ERROR "LEVI_PACKAGE_CONFIG_DIR must be a directory: ${LEVI_PACKAGE_CONFIG_DIR}")
endif()
if(NOT EXISTS "${LEVI_PACKAGE_CONFIG_DIR}/config.json" OR NOT EXISTS "${LEVI_PACKAGE_CONFIG_DIR}/config.schema.json")
 message(FATAL_ERROR "config.json / config.schema.json missing in ${LEVI_PACKAGE_CONFIG_DIR}")
endif()
if(NOT CODE_MACRO_DEX OR NOT EXISTS "${CODE_MACRO_DEX}")
 message(FATAL_ERROR "CODE_MACRO_DEX must point to the classes.dex built from the Java sources (got '${CODE_MACRO_DEX}')")
endif()
if(NOT CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a" AND NOT CMAKE_ANDROID_ARCH_ABI STREQUAL "armeabi-v7a")
 message(FATAL_ERROR "Unsupported Android ABI: ${CMAKE_ANDROID_ARCH_ABI}")
endif()

file(READ "${CODE_MACRO_DEX}" CM_DEX_HEX HEX)
string(LENGTH "${CM_DEX_HEX}" CM_DEX_HEX_LEN)
math(EXPR CM_DEX_SIZE "${CM_DEX_HEX_LEN} / 2")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," CM_DEX_BYTES "${CM_DEX_HEX}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/dex_data.cpp"
"#include <cstddef>\nnamespace cm {\nextern const unsigned char kDexData[];\nextern const std::size_t kDexSize;\nconst unsigned char kDexData[] = {${CM_DEX_BYTES}};\nconst std::size_t kDexSize = ${CM_DEX_SIZE};\n}\n")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CODE_MACRO_DEX}")
list(APPEND MOD_SOURCES "${CMAKE_CURRENT_BINARY_DIR}/dex_data.cpp")

option(LEVI_LINK_PRELOADER "Build and link the preloader target" ON)
if(LEVI_LINK_PRELOADER AND NOT TARGET preloader)
 add_subdirectory("${preloader_android_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/_preloader_android")
endif()

add_library(${MOD_LIBRARY_NAME} SHARED ${MOD_SOURCES} ${LUA_SOURCES})
set_target_properties(${MOD_LIBRARY_NAME} PROPERTIES OUTPUT_NAME "${MOD_LIBRARY_NAME}")
target_include_directories(${MOD_LIBRARY_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${LEVI_PRELOADER_INCLUDE_DIR}")
target_include_directories(${MOD_LIBRARY_NAME} SYSTEM PRIVATE "${lua_src_SOURCE_DIR}")
target_compile_options(${MOD_LIBRARY_NAME} PRIVATE $<$<COMPILE_LANG_AND_ID:CXX,Clang,GNU>:-fvisibility=hidden -fvisibility-inlines-hidden>)
target_link_options(${MOD_LIBRARY_NAME} PRIVATE "-Wl,-z,max-page-size=16384")

find_library(log-lib log REQUIRED)
target_link_libraries(${MOD_LIBRARY_NAME} PRIVATE ${log-lib} nlohmann_json::nlohmann_json Boost::pfr magic_enum::magic_enum fmt::fmt)
if(TARGET preloader)
 target_link_libraries(${MOD_LIBRARY_NAME} PRIVATE preloader)
else()
 target_link_options(${MOD_LIBRARY_NAME} PRIVATE "-Wl,--unresolved-symbols=ignore-all")
endif()

if(NOT CMAKE_STRIP)
 message(FATAL_ERROR "CMAKE_STRIP is required to strip the generated library.")
endif()
add_custom_command(TARGET ${MOD_LIBRARY_NAME} POST_BUILD
 COMMAND "${CMAKE_STRIP}" --strip-unneeded "$<TARGET_FILE:${MOD_LIBRARY_NAME}>"
 COMMENT "Stripping symbols" VERBATIM)

set(LEVI_PACKAGE_ICON_COMMAND)
if(NOT MOD_ICON STREQUAL "")
 if(IS_ABSOLUTE "${MOD_ICON}" OR NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${MOD_ICON}")
 message(WARNING "Icon ${MOD_ICON} not found next to CMakeLists.txt, building without an icon")
 set(MOD_ICON "")
 else()
 list(APPEND LEVI_PACKAGE_ICON_COMMAND
 COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/${MOD_ICON}" "${CMAKE_CURRENT_BINARY_DIR}/package/${MOD_ID}/${MOD_ICON}")
 endif()
endif()

configure_file("${CMAKE_CURRENT_SOURCE_DIR}/manifest.json.in" "${CMAKE_CURRENT_BINARY_DIR}/manifest.json" @ONLY)

set(LEVI_PACKAGE_ROOT "${CMAKE_CURRENT_BINARY_DIR}/package")
set(LEVI_PACKAGE_MOD_DIR "${LEVI_PACKAGE_ROOT}/${MOD_ID}")
set(LEVI_PACKAGE_FILE "${CMAKE_CURRENT_BINARY_DIR}/${MOD_ID}-${MOD_VERSION}-${CMAKE_ANDROID_ARCH_ABI}.levipack")

add_custom_target(levi_package
 COMMAND "${CMAKE_COMMAND}" -E rm -rf "${LEVI_PACKAGE_ROOT}"
 COMMAND "${CMAKE_COMMAND}" -E make_directory "${LEVI_PACKAGE_MOD_DIR}"
 COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:${MOD_LIBRARY_NAME}>" "${LEVI_PACKAGE_MOD_DIR}/lib${MOD_LIBRARY_NAME}.so"
 COMMAND "${CMAKE_COMMAND}" -E copy "${CODE_MACRO_DEX}" "${LEVI_PACKAGE_MOD_DIR}/classes.dex"
 COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_BINARY_DIR}/manifest.json" "${LEVI_PACKAGE_MOD_DIR}/manifest.json"
 ${LEVI_PACKAGE_ICON_COMMAND}
 COMMAND "${CMAKE_COMMAND}" -E copy_directory "${LEVI_PACKAGE_CONFIG_DIR}" "${LEVI_PACKAGE_MOD_DIR}/config"
 COMMAND "${CMAKE_COMMAND}" -E chdir "${LEVI_PACKAGE_ROOT}" "${CMAKE_COMMAND}" -E tar "cf" "${LEVI_PACKAGE_FILE}" --format=zip "${MOD_ID}"
 WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
 DEPENDS ${MOD_LIBRARY_NAME}
 COMMENT "Packaging ${MOD_ID} for LeviLauncher"
 VERBATIM)
