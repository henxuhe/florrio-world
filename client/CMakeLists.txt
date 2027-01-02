cmake_minimum_required(VERSION 3.20)
project(florrio_client LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT EMSCRIPTEN)
  message(FATAL_ERROR
    "The client must be built with the Emscripten toolchain: emcmake cmake -S client -B <dir>")
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Strict numeric and ABI behavior: no fast math, no floating-point contraction,
# no exceptions or RTTI in the host layer.
add_compile_options(-fno-fast-math -ffp-contract=off -fno-exceptions -fno-rtti)

add_executable(florrio_client
  host/abi.cpp
  host/session_api.cpp
  host/content_api.cpp
)

set_target_properties(florrio_client PROPERTIES
  SUFFIX ".wasm"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/out"
)

target_link_options(florrio_client PRIVATE
  "-sSTANDALONE_WASM=1"
  "--no-entry"
  "-sERROR_ON_UNDEFINED_SYMBOLS=1"
  "-sALLOW_MEMORY_GROWTH=0"
  "-sINITIAL_MEMORY=1048576"
  "-sSTACK_SIZE=65536"
  "-sEXPORTED_FUNCTIONS=_client_abi_version,_client_alloc,_client_free,_client_roundtrip,_florr_session_create,_florr_session_destroy,_florr_session_receive,_florr_session_build_hello,_florr_session_build_resume,_florr_session_build_protocol_request,_florr_session_build_world_receipt,_florr_session_build_input,_florr_session_build_ready,_florr_session_build_world_loaded,_florr_session_build_request,_florr_session_last_frame,_florr_session_protocol_version,_florr_session_v2_active,_florr_session_connected,_florr_session_entity_count,_florr_session_last_error,_florr_content_add_rarity,_florr_content_add_petal,_florr_content_rarity_color,_florr_content_rarity_info,_florr_content_petal_info,_florr_content_custom_rarity_count,_florr_content_custom_petal_count"
)
