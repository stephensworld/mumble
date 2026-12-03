# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

cmake_minimum_required(VERSION 3.13)

project(mumble-gpio-ptt
	VERSION "0.1.0"
	DESCRIPTION "Mumble plugin: Push-to-Talk and talk indicator via Linux GPIO lines"
	LANGUAGES CXX
)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
	message(FATAL_ERROR "This plugin uses the Linux GPIO character device and only builds on Linux")
endif()

# MumblePlugin.h lives in the plugins/ directory of the Mumble source tree
set(MUMBLE_PLUGIN_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../plugins"
	CACHE PATH "Directory containing MumblePlugin.h")
if(NOT EXISTS "${MUMBLE_PLUGIN_INCLUDE_DIR}/MumblePlugin.h")
	message(FATAL_ERROR "MumblePlugin.h not found in ${MUMBLE_PLUGIN_INCLUDE_DIR} - set MUMBLE_PLUGIN_INCLUDE_DIR")
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
endif()

add_library(gpio-ptt SHARED
	src/plugin.cpp
	src/Config.cpp
	src/GpioLine.cpp
)
target_include_directories(gpio-ptt PRIVATE "${MUMBLE_PLUGIN_INCLUDE_DIR}")
target_compile_features(gpio-ptt PRIVATE cxx_std_17)
set_target_properties(gpio-ptt PROPERTIES
	CXX_EXTENSIONS OFF
	CXX_VISIBILITY_PRESET hidden
	VISIBILITY_INLINES_HIDDEN ON
)
target_compile_options(gpio-ptt PRIVATE -Wall -Wextra -Wpedantic)
find_package(Threads REQUIRED)
target_link_libraries(gpio-ptt PRIVATE Threads::Threads)
# Fail at link time instead of at load time in Mumble if a symbol is missing
target_link_options(gpio-ptt PRIVATE "LINKER:--no-undefined")

# Architecture names as used by Mumble's plugin installer (MUMBLE_TARGET_ARCH)
string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _proc)
if(_proc MATCHES "^(x86_64|amd64)$")
	set(_archs "x64")
elseif(_proc MATCHES "^(i.86|x86)$")
	set(_archs "x86")
elseif(_proc MATCHES "^(aarch64|arm64)$")
	set(_archs "arm64")
elseif(_proc MATCHES "^arm")
	# Raspberry Pi OS builds Mumble for armv6, Debian armhf for armv7: the same library serves both
	set(_archs "armv6;armv7")
else()
	set(_archs "${_proc}")
endif()
set(MUMBLE_PLUGIN_BUNDLE_ARCHS "${_archs}" CACHE STRING "Architecture names written into the bundle manifest")

set(MANIFEST_PLUGIN_ENTRIES "")
foreach(_arch IN LISTS MUMBLE_PLUGIN_BUNDLE_ARCHS)
	string(APPEND MANIFEST_PLUGIN_ENTRIES "    <plugin os=\"linux\" arch=\"${_arch}\">libgpio-ptt.so</plugin>\n")
endforeach()
configure_file(manifest.xml.in "${CMAKE_CURRENT_BINARY_DIR}/bundle/manifest.xml" @ONLY)

# gpio-ptt.mumble_plugin: a zip file containing manifest.xml and the library (see docs/dev/plugins/Bundling.md)
add_custom_command(
	OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/gpio-ptt.mumble_plugin"
	COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:gpio-ptt>" "${CMAKE_CURRENT_BINARY_DIR}/bundle/libgpio-ptt.so"
	COMMAND ${CMAKE_COMMAND} -E chdir "${CMAKE_CURRENT_BINARY_DIR}/bundle"
		${CMAKE_COMMAND} -E tar cf "${CMAKE_CURRENT_BINARY_DIR}/gpio-ptt.mumble_plugin" --format=zip
		manifest.xml libgpio-ptt.so
	DEPENDS gpio-ptt "${CMAKE_CURRENT_BINARY_DIR}/bundle/manifest.xml"
	COMMENT "Creating gpio-ptt.mumble_plugin"
)
add_custom_target(bundle ALL DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/gpio-ptt.mumble_plugin")
