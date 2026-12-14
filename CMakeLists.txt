file(READ "${CMAKE_CURRENT_LIST_DIR}/pack.json" PACK_JSON)
string(JSON PACK_NAME GET "${PACK_JSON}" name)

foreach(_dep IN ITEMS rigAudio rigImGui)
	if(NOT TARGET ${_dep})
		if(DEFINED RIGKIT_ROOT AND NOT RIGKIT_ROOT STREQUAL "")
			set(_dep_dir "${RIGKIT_ROOT}/packs/${_dep}")
		else()
			set(_dep_dir "${CMAKE_SOURCE_DIR}/packs/${_dep}")
		endif()
		if(EXISTS "${_dep_dir}/CMakeLists.txt")
			add_subdirectory("${_dep_dir}" "${CMAKE_BINARY_DIR}/packs/${_dep}")
		else()
			message(FATAL_ERROR "rigAudioUi requires ${_dep} under packs/${_dep}")
		endif()
	endif()
endforeach()

add_library(${PACK_NAME} STATIC
	src/rigAudioUi.cpp
	src/rigAudioUi.h
	src/AudioDraw.cpp
	src/AudioDraw.h
	src/ClipPool.cpp
	src/ClipPool.h
	src/Sampler.cpp
	src/Sampler.h
)
target_link_libraries(${PACK_NAME} PUBLIC rigkit rigAudio rigImGui)
target_include_directories(${PACK_NAME} PUBLIC
	$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/src>
)
target_compile_definitions(${PACK_NAME} PUBLIC RIGKIT_HAS_RIGAUDIOUI=1)
message(STATUS "Configured pack: ${PACK_NAME} (ImGui widgets over rigAudio)")
