cmake_minimum_required(VERSION 3.21)

if(POLICY CMP0219)
	cmake_policy(SET CMP0219 NEW)
	set(CMAKE_POLICY_DEFAULT_CMP0219 NEW)
endif()

set(GAME_COPYRIGHT			"© 1998 Pangea Software, Inc., © 2026 Iliyas Jorio.")

# Keep product metadata in a format that CMake, Gradle, release scripts, and packaging
# tools can all consume without configuring (or modifying) the source tree first.
set(GAME_VERSION_PROPERTIES "${CMAKE_CURRENT_SOURCE_DIR}/version.properties")
if(NOT EXISTS "${GAME_VERSION_PROPERTIES}")
	message(FATAL_ERROR "Missing canonical version file: ${GAME_VERSION_PROPERTIES}")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${GAME_VERSION_PROPERTIES}")

function(nanosaur_read_property property_name output_variable)
	file(STRINGS "${GAME_VERSION_PROPERTIES}" _property_lines REGEX "^${property_name}=")
	list(LENGTH _property_lines _property_line_count)
	if(NOT _property_line_count EQUAL 1)
		message(FATAL_ERROR "version.properties must contain exactly one ${property_name} entry")
	endif()
	list(GET _property_lines 0 _property_line)
	string(REGEX REPLACE "^[^=]+=" "" _property_value "${_property_line}")
	if(_property_value STREQUAL "")
		message(FATAL_ERROR "${property_name} must not be empty in version.properties")
	endif()
	set(${output_variable} "${_property_value}" PARENT_SCOPE)
endfunction()

nanosaur_read_property(GAME_NAME GAME_TARGET)
nanosaur_read_property(GAME_FULL_NAME GAME_FULL_NAME)
nanosaur_read_property(GAME_IDENTIFIER GAME_IDENTIFIER)
nanosaur_read_property(GAME_VERSION GAME_VERSION)
nanosaur_read_property(APPLE_BUILD_NUMBER APPLE_BUILD_NUMBER)
if(NOT GAME_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
	message(FATAL_ERROR "GAME_VERSION must be a three-part numeric version, got '${GAME_VERSION}'")
endif()
if(NOT APPLE_BUILD_NUMBER MATCHES "^[1-9][0-9]*$")
	message(FATAL_ERROR "APPLE_BUILD_NUMBER must be a positive integer, got '${APPLE_BUILD_NUMBER}'")
endif()

set(GAME_DATADIR			"${CMAKE_SOURCE_DIR}/Data")
set(GAME_SRCDIR				"${CMAKE_SOURCE_DIR}/src")

set(CMAKE_CXX_STANDARD		20)
set(CMAKE_C_STANDARD		17)

# Platform-specific deployment targets
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
	set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum iOS deployment version")
	set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Target iOS architectures")
elseif(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum tvOS deployment version")
	set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Target tvOS architectures")
else()
	set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS deployment version")
	set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Target macOS architectures")
endif()

project(${GAME_TARGET}
	VERSION ${GAME_VERSION}
	LANGUAGES C CXX)

set(NANOSAUR_MOBILE OFF)
if(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "iOS" OR CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	set(NANOSAUR_MOBILE ON)
endif()

option(BUILD_SDL_FROM_SOURCE "Build SDL from the extern/SDL3 submodule" ON)
set(NANOSAUR_SDL_SOURCE_DIR "${CMAKE_SOURCE_DIR}/extern/SDL3" CACHE PATH
	"Path to the SDL source tree used when BUILD_SDL_FROM_SOURCE is enabled")

set(_sdl_static_default OFF)
if(APPLE AND BUILD_SDL_FROM_SOURCE)
	# Source-built SDL is easiest to package as part of an Apple app bundle when linked
	# statically. Mobile builds require this, and it also removes the desktop build's
	# dependency on a separately downloaded SDL3.framework.
	set(_sdl_static_default ON)
endif()
option(SDL_STATIC "Static link SDL" ${_sdl_static_default})
unset(_sdl_static_default)

option(SANITIZE "Build with asan/ubsan" OFF)
option(NANOSAUR_USE_GLES3 "Use OpenGL ES 3.0 instead of desktop OpenGL (Linux)" OFF)
option(NANOSAUR_USE_IOS_ANGLE "Use ANGLE (Metal backend) instead of Apple OpenGLES on iOS" ON)
set(NANOSAUR_ANGLE_IOS_DIR "" CACHE PATH "Path to extracted angle-ios directory (libEGL.xcframework, libGLESv2.xcframework, include/)")
set(NANOSAUR_MACOS_CODE_SIGN_IDENTITY "" CACHE STRING
	"Code-signing identity for macOS release builds; leave empty for unsigned local builds")

include(CTest)

if(WIN32 OR APPLE)
	# Don't warn
elseif(SANITIZE)
	message("Sanitizers enabled")
else()
	message("Sanitizers disabled (pass -DSANITIZE=1 to enable)")
endif()

#------------------------------------------------------------------------------
# GLOBAL OPTIONS (BEFORE ADDING SUBDIRECTORIES)
#------------------------------------------------------------------------------

# FindSDL3.cmake lets Pomme reuse the SDL3 target built from the submodule.
list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

if(MSVC)
	# This lets us detect that MSVC supports C++20 features via the __cplusplus macro
	# (See: https://docs.microsoft.com/en-us/cpp/build/reference/zc-cplusplus)
	add_compile_options(/Zc:__cplusplus)
	add_compile_definitions(UNICODE _UNICODE)

	set_property(DIRECTORY ${CMAKE_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT ${GAME_TARGET})
elseif(APPLE AND NOT BUILD_SDL_FROM_SOURCE)
	# Let the game (and Pomme) find headers in an explicitly requested prebuilt framework.
	set(CMAKE_XCODE_ATTRIBUTE_FRAMEWORK_SEARCH_PATHS extern)
	add_compile_options("-F${CMAKE_SOURCE_DIR}/extern")  # for non-xcode IDEs
endif()

set(POMME_NO_GRAPHICS	false)		# Nanosaur needs this
set(POMME_NO_INPUT		true)
set(POMME_NO_MP3		true)
set(POMME_NO_QD3D		false)		# Nanosaur needs this
set(POMME_NO_VIDEO		false)		# Nanosaur needs this
add_compile_definitions(POMME_CASE_SENSITIVE_FSSPEC=1)

# Android 16 KB page-size support. Google Play requires API-35+ apps to support 16 KB
# memory pages, and devices already running in 16 KB page mode crash when loading a
# 4 KB-aligned shared object. Keep 16 KB ELF segment alignment explicit for every
# shared object we ship -- the game's libmain.so and the from-source libSDL3.so.
# Directory-scoped, so it propagates to the SDL subdirectory added below.
if(ANDROID)
	add_compile_options(-ffunction-sections -fdata-sections)
	add_link_options("-Wl,--gc-sections" "-Wl,-z,max-page-size=16384" "-Wl,-z,common-page-size=16384")
endif()

#------------------------------------------------------------------------------
# FIND SDL
#------------------------------------------------------------------------------

if(NOT BUILD_SDL_FROM_SOURCE)
	if(NOT DEFINED SDL3_DIR)
		# Discover a prebuilt SDL3 package that the user put in the 'extern' directory
		if(APPLE)
			set(_sdl3_maybe "${CMAKE_SOURCE_DIR}/extern/SDL3.framework/Resources/CMake")
		elseif(WIN32)
			file(GLOB _sdl3_maybe "${CMAKE_SOURCE_DIR}/extern/SDL3-*/cmake")
		endif()
		if(_sdl3_maybe AND EXISTS "${_sdl3_maybe}")
			set(SDL3_DIR "${_sdl3_maybe}")
			message("Looking for SDL3 in: ${_sdl3_maybe}")
		endif()
		unset(_sdl3_maybe)
	endif()
	find_package(SDL3 CONFIG REQUIRED)
	message("Found external SDL3 package")
else()
	# Build the same submodule checkout on every supported platform. Keep the binary
	# directory stable so packaging scripts never depend on an SDL release number.
	if(NOT EXISTS "${NANOSAUR_SDL_SOURCE_DIR}/CMakeLists.txt")
		message(FATAL_ERROR
			"SDL3 source is missing at ${NANOSAUR_SDL_SOURCE_DIR}. "
			"Run: git submodule update --init --recursive")
	endif()

	set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
	set(SDL_TESTS OFF CACHE BOOL "" FORCE)
	set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
	set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
	if(SDL_STATIC)
		set(SDL_SHARED OFF CACHE BOOL "" FORCE)
	else()
		set(SDL_SHARED ON CACHE BOOL "" FORCE)
	endif()

	if(NANOSAUR_MOBILE)
		# Trim unused SDL3 subsystems on mobile to reduce compile time and binary size.
		# Desktop keeps offscreen/dummy drivers for headless CI smoke tests.
		set(SDL_GPU OFF CACHE BOOL "" FORCE)
		set(SDL_RENDER OFF CACHE BOOL "" FORCE)
		set(SDL_VULKAN OFF CACHE BOOL "" FORCE)
		set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
		set(SDL_SENSOR OFF CACHE BOOL "" FORCE)
		set(SDL_DIALOG OFF CACHE BOOL "" FORCE)
		set(SDL_TRAY OFF CACHE BOOL "" FORCE)
		set(SDL_POWER OFF CACHE BOOL "" FORCE)
		set(SDL_HAPTIC OFF CACHE BOOL "" FORCE)
		set(SDL_VIRTUAL_JOYSTICK OFF CACHE BOOL "" FORCE)
		set(SDL_DISKAUDIO OFF CACHE BOOL "" FORCE)
		set(SDL_DUMMYAUDIO OFF CACHE BOOL "" FORCE)
		set(SDL_DUMMYVIDEO OFF CACHE BOOL "" FORCE)
		set(SDL_OFFSCREEN OFF CACHE BOOL "" FORCE)
	endif()

	if(ANDROID)
		# AndroidBuild/ compiles the app-local SDL Java glue via Gradle; skip CMake's SDL3.jar.
		set(SDL_ANDROID_JAR OFF CACHE BOOL "" FORCE)
	endif()

	if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
		if(NANOSAUR_USE_IOS_ANGLE)
			# Prevent SDL3 from transitively linking Apple's OpenGLES.framework, which
			# would shadow ANGLE's libGLESv2.framework gl* symbols at link time.
			set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
		else()
			set(SDL_OPENGLES ON CACHE BOOL "" FORCE)
		endif()
	endif()

	if(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
		# tvOS renders with Apple OpenGLES 3.0 directly, not Metal.
		set(SDL_METAL OFF CACHE BOOL "" FORCE)
	endif()

	message("Building SDL3 from source: " ${NANOSAUR_SDL_SOURCE_DIR})
	add_subdirectory("${NANOSAUR_SDL_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/extern/SDL3" EXCLUDE_FROM_ALL)

	if(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
		# SDL3's dep_option(SDL_OPENGLES ... "NOT TVOS") forces SDL_OPENGLES=OFF on
		# tvOS even when requested, leaving UIKit's EAGL OpenGL ES 2/3 backend unbuilt.
		# Re-enable SDL_VIDEO_OPENGL_ES2 via compile definition so UIKit_GL_CreateContext
		# works on Apple TV. Note: generated SDL_build_config.h still reads
		# "/* #undef SDL_VIDEO_OPENGL_ES2 */", which is a CMake #cmakedefine comment
		# rather than a real #undef, so this PRIVATE compile definition takes effect.
		foreach(_sdl_target SDL3-static SDL3-shared)
			if(TARGET ${_sdl_target})
				target_compile_definitions(${_sdl_target} PRIVATE SDL_VIDEO_OPENGL_ES2=1)
			endif()
		endforeach()
	endif()

	# SDL compiles every platform's backends; on Apple most of them preprocess to
	# empty objects, and libtool warns about each one.
	if(CMAKE_GENERATOR STREQUAL "Xcode" AND TARGET SDL3-static)
		set_property(TARGET SDL3-static PROPERTY XCODE_ATTRIBUTE_OTHER_LIBTOOLFLAGS "-no_warning_for_no_symbols")
	endif()
endif()

#------------------------------------------------------------------------------
# DEPENDENCIES
#------------------------------------------------------------------------------

if(NOT DEFINED POMME_BUILD_TESTING)
	set(POMME_BUILD_TESTING OFF)
endif()
add_subdirectory(extern/Pomme)

if(CMAKE_SYSTEM_NAME STREQUAL "iOS" OR CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	# Emit DWARF debug info for statically linked SDL3 and Pomme in Apple Release
	# builds so the sibling Nanosaur.app.dSYM resolves file/line frames inside
	# them too; the shipped binary remains stripped by DEPLOYMENT_POSTPROCESSING.
	foreach(_apple_dep SDL3-static Pomme)
		if(TARGET ${_apple_dep})
			target_compile_options(${_apple_dep} PRIVATE $<$<CONFIG:Release>:-g>)
			set_property(TARGET ${_apple_dep} PROPERTY
				XCODE_ATTRIBUTE_GCC_GENERATE_DEBUGGING_SYMBOLS[variant=Release] "YES")
		endif()
	endforeach()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
	add_compile_definitions(__IOS__)
elseif(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	add_compile_definitions(__TVOS__)
endif()

if(NOT NANOSAUR_MOBILE)
	if(NANOSAUR_USE_GLES3)
		find_library(NANOSAUR_GLESV2_LIBRARY NAMES GLESv2 REQUIRED)
	else()
		find_package(OpenGL REQUIRED)
	endif()
endif()

#------------------------------------------------------------------------------
# EXECUTABLE TARGET
#------------------------------------------------------------------------------

# Write version info into the build tree. Configuring must never dirty the source tree
# or leave build.py reading a header generated by an older configuration.
set(GAME_GENERATED_INCLUDE_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${GAME_GENERATED_INCLUDE_DIR}")
configure_file(
	${GAME_SRCDIR}/Headers/version.h.in
	${GAME_GENERATED_INCLUDE_DIR}/version.h
	@ONLY)

# Glob all source files
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS ${GAME_SRCDIR}/*.c ${GAME_SRCDIR}/*.cpp ${GAME_SRCDIR}/*.h)

# Make source groups match file tree
source_group(TREE ${GAME_SRCDIR} PREFIX "" FILES ${GAME_SOURCES})

if(WIN32)
	# Windows resource file
	set(GAME_WINDOWS_RESOURCE "${CMAKE_CURRENT_BINARY_DIR}/${GAME_TARGET}.exe.rc")
	configure_file(
		${CMAKE_SOURCE_DIR}/packaging/${GAME_TARGET}.ico
		${CMAKE_CURRENT_BINARY_DIR}/${GAME_TARGET}.ico
		COPYONLY)
	configure_file(${CMAKE_SOURCE_DIR}/packaging/win32.rc.in ${GAME_WINDOWS_RESOURCE} @ONLY)
	list(APPEND GAME_SOURCES ${GAME_WINDOWS_RESOURCE})
elseif(APPLE)
	if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT CMAKE_SYSTEM_NAME STREQUAL "tvOS")
		list(APPEND GAME_SOURCES ${CMAKE_SOURCE_DIR}/packaging/${GAME_TARGET}.icns)
		set_source_files_properties(${CMAKE_SOURCE_DIR}/packaging/${GAME_TARGET}.icns PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
	endif()
	if(CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NANOSAUR_USE_IOS_ANGLE)
		if(NOT NANOSAUR_ANGLE_IOS_DIR)
			message(FATAL_ERROR "NANOSAUR_USE_IOS_ANGLE=ON requires NANOSAUR_ANGLE_IOS_DIR pointing to an extracted angle-ios release (run ./build_ios.sh or pass -DNANOSAUR_ANGLE_IOS_DIR=...).")
		endif()
		get_filename_component(NANOSAUR_ANGLE_IOS_DIR "${NANOSAUR_ANGLE_IOS_DIR}" ABSOLUTE)
		if(NOT EXISTS "${NANOSAUR_ANGLE_IOS_DIR}/include/EGL/egl.h"
		   OR NOT EXISTS "${NANOSAUR_ANGLE_IOS_DIR}/libEGL.xcframework"
		   OR NOT EXISTS "${NANOSAUR_ANGLE_IOS_DIR}/libGLESv2.xcframework")
			message(FATAL_ERROR "Invalid NANOSAUR_ANGLE_IOS_DIR (${NANOSAUR_ANGLE_IOS_DIR}): expected include/EGL/egl.h, libEGL.xcframework, and libGLESv2.xcframework.")
		endif()
		enable_language(OBJC)
		list(APPEND GAME_SOURCES ${GAME_SRCDIR}/QD3D/OGL_Context_ANGLE.m)
		set_source_files_properties(${GAME_SRCDIR}/QD3D/OGL_Context_ANGLE.m PROPERTIES COMPILE_FLAGS "-fobjc-arc")
	elseif(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
		# tvOS-only NSUserDefaults storage bridge (the Caches dir SDL_GetPrefPath returns is
		# purgeable). Objective-C, so it isn't matched by the .c/.cpp/.h glob above.
		enable_language(OBJC)
		list(APPEND GAME_SOURCES ${GAME_SRCDIR}/System/TVOSStorage.m)
		set_source_files_properties(${GAME_SRCDIR}/System/TVOSStorage.m PROPERTIES COMPILE_FLAGS "-fobjc-arc")
	endif()
endif()

if(ANDROID)
	# build_android.sh stages libNanosaur.so as libmain.so, which SDLActivity loads.
	add_library(${GAME_TARGET} SHARED ${GAME_SOURCES})
else()
	add_executable(${GAME_TARGET} ${GAME_SOURCES})
endif()

target_include_directories(${GAME_TARGET} PRIVATE
	${GAME_GENERATED_INCLUDE_DIR}
	${GAME_SRCDIR}/Headers)

if(NANOSAUR_USE_GLES3)
	target_compile_definitions(${GAME_TARGET} PRIVATE NANOSAUR_USE_GLES3=1)
endif()

#------------------------------------------------------------------------------
# COMPILER/LINKER OPTIONS
#------------------------------------------------------------------------------

add_compile_definitions(
	"$<$<CONFIG:DEBUG>:_DEBUG>"
)

target_compile_definitions(${GAME_TARGET} PRIVATE
	GL_SILENCE_DEPRECATION
	GLES_SILENCE_DEPRECATION)

if(NOT MSVC)
	target_compile_options(${GAME_TARGET} PRIVATE
		-fexceptions
		-Wall
		-Wextra
		-Wshadow
		-Werror=return-type
		$<$<COMPILE_LANGUAGE:C>:-Werror=incompatible-pointer-types>
		-Wno-multichar
		-Wno-unknown-pragmas
		-Wstrict-aliasing=2
	)

	# Sanitizers in debug mode (Linux only)
	# When using a debugger, you should export LSAN_OPTIONS=detect_leaks=0
	if(SANITIZE)
		target_compile_options(${GAME_TARGET} PRIVATE
			-fsanitize=alignment
			-fsanitize=address
			-fsanitize=leak
			-fsanitize=undefined
			-fno-omit-frame-pointer
		)
	endif()
else()
	target_compile_definitions(${GAME_TARGET} PRIVATE
		WIN32_LEAN_AND_MEAN
		NOGDI				# don't clash with Mac function names
		NOUSER				# don't clash with Mac function names
	)

	target_compile_options(${GAME_TARGET} PRIVATE
		/EHs	# synchronous exceptions; also, extern "C" functions may throw exceptions
		/W4
		/wd4068 # ignore unrecognized pragmas
		/wd4100 # unreferenced formal parameters
		/wd4200 # nonstandard extension (zero-sized array in struct/union)
		/wd4201 # nonstandard extension (nameless struct)
		/wd4244 # conversion from double to float
		/wd4305 # truncation from double to float
		/wd5105 # see https://developercommunity.visualstudio.com/t/1249671
		/MP		# multiprocessor build
		/Zi		# output info to PDB
	)

	# Let executable be debugged with PDB, even in Release builds
	target_link_options(${GAME_TARGET} PRIVATE /DEBUG)

	# Enable console for debug builds
	set_target_properties(${GAME_TARGET} PROPERTIES LINK_FLAGS_DEBUG "/SUBSYSTEM:CONSOLE")
	set_target_properties(${GAME_TARGET} PROPERTIES COMPILE_DEFINITIONS_DEBUG "_CONSOLE")
endif()

#------------------------------------------------------------------------------
# LINK LIBRARIES
#------------------------------------------------------------------------------

# Link sanitizers first. Pass -fsanitize to the linker (not raw "asan"/"ubsan" library names,
# which only exist for GCC) so the compiler links its own runtime -- works on both GCC and Clang.
if(SANITIZE)
	target_link_options(${GAME_TARGET} PRIVATE
		-fsanitize=alignment
		-fsanitize=address
		-fsanitize=leak
		-fsanitize=undefined
	)
endif()

# Explicitly link math lib on Linux
if(NOT APPLE AND NOT WIN32)
	target_link_libraries(${GAME_TARGET} PRIVATE m)
endif()

# Link SDL
if(NOT SDL_STATIC)
	target_link_libraries(${GAME_TARGET} PRIVATE SDL3::SDL3)
else()
	target_link_libraries(${GAME_TARGET} PRIVATE SDL3::SDL3-static)
endif()

# Link core dependencies
target_link_libraries(${GAME_TARGET} PRIVATE Pomme)
if(NOT NANOSAUR_MOBILE)
	if(NANOSAUR_USE_GLES3)
		target_link_libraries(${GAME_TARGET} PRIVATE ${NANOSAUR_GLESV2_LIBRARY})
	else()
		target_link_libraries(${GAME_TARGET} PRIVATE OpenGL::GL)
	endif()
endif()

# Add required frameworks for KillMacMouseAcceleration
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	target_link_libraries(${GAME_TARGET} PRIVATE "-framework Foundation" "-framework IOKit")
endif()

# iOS-specific frameworks and libraries (SDL3-static links its own Apple frameworks)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
	target_link_libraries(${GAME_TARGET} PRIVATE
		"-framework Foundation"
		"-framework UIKit"
		"-framework QuartzCore"
		"-framework GameController"
		"-framework AudioToolbox"
		"-framework AVFoundation"
		"-framework CoreAudio"
		"-framework CoreGraphics"
		"-framework Metal"
	)
	if(NANOSAUR_USE_IOS_ANGLE)
		target_compile_definitions(${GAME_TARGET} PRIVATE NANOSAUR_IOS_ANGLE=1)
		target_include_directories(${GAME_TARGET} PRIVATE "${NANOSAUR_ANGLE_IOS_DIR}/include")
		if(CMAKE_GENERATOR STREQUAL "Xcode")
			if(CMAKE_VERSION VERSION_LESS "3.28")
				message(FATAL_ERROR
					"iOS ANGLE Xcode builds require CMake 3.28+ for XCFramework linking "
					"(found ${CMAKE_VERSION}). Upgrade CMake, use a non-Xcode generator, "
					"or pass -DNANOSAUR_USE_IOS_ANGLE=OFF.")
			endif()
			target_link_libraries(${GAME_TARGET} PRIVATE
				"${NANOSAUR_ANGLE_IOS_DIR}/libEGL.xcframework"
				"${NANOSAUR_ANGLE_IOS_DIR}/libGLESv2.xcframework"
			)
		else()
			if(CMAKE_OSX_SYSROOT MATCHES "iphonesimulator|Simulator")
				set(_angle_slice "ios-arm64_x86_64-simulator")
			else()
				set(_angle_slice "ios-arm64")
			endif()
			set(_angle_egl_fw "${NANOSAUR_ANGLE_IOS_DIR}/libEGL.xcframework/${_angle_slice}/libEGL.framework")
			set(_angle_gles_fw "${NANOSAUR_ANGLE_IOS_DIR}/libGLESv2.xcframework/${_angle_slice}/libGLESv2.framework")
			target_link_libraries(${GAME_TARGET} PRIVATE
				"${_angle_egl_fw}"
				"${_angle_gles_fw}"
			)
			add_custom_command(TARGET ${GAME_TARGET} POST_BUILD
				COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_DIR:${GAME_TARGET}>/Frameworks"
				COMMAND ${CMAKE_COMMAND} -E copy_directory "${_angle_egl_fw}" "$<TARGET_BUNDLE_DIR:${GAME_TARGET}>/Frameworks/libEGL.framework"
				COMMAND ${CMAKE_COMMAND} -E copy_directory "${_angle_gles_fw}" "$<TARGET_BUNDLE_DIR:${GAME_TARGET}>/Frameworks/libGLESv2.framework"
			)
		endif()
	else()
		target_link_libraries(${GAME_TARGET} PRIVATE "-framework OpenGLES")
	endif()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	target_compile_definitions(${GAME_TARGET} PRIVATE NANOSAUR_USE_TVOS_STORAGE=1)
	target_link_libraries(${GAME_TARGET} PRIVATE
		"-framework Foundation"
		"-framework UIKit"
		"-framework OpenGLES"
		"-framework QuartzCore"
		"-framework GameController"
		"-framework AudioToolbox"
		"-framework AVFoundation"
		"-framework CoreAudio"
		"-framework CoreGraphics"
	)
endif()

if(ANDROID)
	# libSDL3.so links OpenSLES and dl directly; libmain.so only needs log, android, and GLESv3.
	target_link_libraries(${GAME_TARGET} PRIVATE log android GLESv3)
endif()

#------------------------------------------------------------------------------
# PLATFORM-SPECIFIC PROPERTIES
#------------------------------------------------------------------------------

set_target_properties(${GAME_TARGET} PROPERTIES
	#--------------------------------------------------------------------------
	# MSVC/WIN32
	#--------------------------------------------------------------------------

	WIN32_EXECUTABLE					TRUE					# GUI application instead of console application
	VS_DEBUGGER_WORKING_DIRECTORY		"${CMAKE_SOURCE_DIR}"
	VS_DPI_AWARE						"PerMonitor"

	#--------------------------------------------------------------------------
	# APPLE
	#--------------------------------------------------------------------------

	# Build it as an .app bundle
	MACOSX_BUNDLE						TRUE

	# Set framework search path to (App bundle)/Contents/Frameworks for legacy prebuilt-framework builds.
	XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "@executable_path/../Frameworks"

	# Default Apple targets to no identity. Desktop release signing is configured below.
	XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY ""

	# Set up Info.plist values
	MACOSX_BUNDLE_ICON_FILE				"${GAME_TARGET}.icns"	# CFBundleIconFile
	MACOSX_BUNDLE_EXECUTABLE_NAME		${GAME_TARGET}			# CFBundleExecutable - executable name inside the bundle
	MACOSX_BUNDLE_SHORT_VERSION_STRING	${GAME_VERSION}			# CFBundleShortVersionString
	MACOSX_BUNDLE_BUNDLE_VERSION		${APPLE_BUILD_NUMBER}	# CFBundleVersion
	MACOSX_BUNDLE_COPYRIGHT				${GAME_COPYRIGHT}		# NSHumanReadableCopyright (supersedes CFBundleGetInfoString (MACOSX_BUNDLE_INFO_STRING))
	MACOSX_BUNDLE_BUNDLE_NAME			${GAME_FULL_NAME}		# CFBundleName - user-visible short name for the bundle, up to 15 characters
	MACOSX_BUNDLE_GUI_IDENTIFIER		${GAME_IDENTIFIER}		# CFBundleIdentifier - unique bundle ID in reverse-DNS format

	# Bundle ID required for code signing - must match CFBundleIdentifier otherwise xcode will complain
	XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER ${GAME_IDENTIFIER}

	# Don't bother with universal builds when we're working on the debug version
	XCODE_ATTRIBUTE_ONLY_ACTIVE_ARCH[variant=Debug] "YES"

	XCODE_ATTRIBUTE_COPY_PHASE_STRIP[variant=Debug]	"NO"		# avoid "skipping copy phase strip" warning while working on Debug config
)

# Desktop macOS release signing is opt-in. Signed builds use the hardened runtime
# (required for notarization); unsigned local builds avoid Xcode's implicit signing.
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	if(NANOSAUR_MACOS_CODE_SIGN_IDENTITY)
		set_target_properties(${GAME_TARGET} PROPERTIES
			XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "${NANOSAUR_MACOS_CODE_SIGN_IDENTITY}"
			XCODE_ATTRIBUTE_CODE_SIGN_STYLE "Manual"
			XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "YES"
			XCODE_ATTRIBUTE_ENABLE_HARDENED_RUNTIME "YES"
			XCODE_ATTRIBUTE_CODE_SIGN_INJECT_BASE_ENTITLEMENTS "NO"
			XCODE_ATTRIBUTE_OTHER_CODE_SIGN_FLAGS "--options=runtime --timestamp"
			XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY[variant=Debug] ""
			XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED[variant=Debug] "NO"
			XCODE_ATTRIBUTE_ENABLE_HARDENED_RUNTIME[variant=Debug] "NO"
		)
	else()
		set_target_properties(${GAME_TARGET} PROPERTIES
			XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY ""
			XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO"
			XCODE_ATTRIBUTE_ENABLE_HARDENED_RUNTIME "NO"
		)
	endif()
endif()

# A prebuilt Apple framework must be embedded. Source builds are static on Apple.
if(APPLE AND NOT BUILD_SDL_FROM_SOURCE AND NOT SDL_STATIC)
	set_target_properties(${GAME_TARGET} PROPERTIES
		XCODE_EMBED_FRAMEWORKS "extern/SDL3.framework"
		XCODE_EMBED_FRAMEWORKS_CODE_SIGN_ON_COPY "YES"
		XCODE_EMBED_FRAMEWORKS_REMOVE_HEADERS_ON_COPY "YES"
	)
endif()

# iOS-specific bundle properties
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
	set(_ios_deployment_target "${CMAKE_OSX_DEPLOYMENT_TARGET}")
	if(NOT _ios_deployment_target)
		set(_ios_deployment_target "13.0")
	endif()
	set_target_properties(${GAME_TARGET} PROPERTIES
		MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/iOSBuild/${GAME_TARGET}/Info.plist"
		XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "@executable_path/Frameworks"
		BUILD_RPATH "@executable_path/Frameworks"
		XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"	# iPhone and iPad
		XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "${_ios_deployment_target}"
		XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
		XCODE_ATTRIBUTE_INFOPLIST_KEY_UILaunchStoryboardName "LaunchScreen"
		XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER ${GAME_IDENTIFIER}
		XCODE_ATTRIBUTE_MARKETING_VERSION ${GAME_VERSION}
		XCODE_ATTRIBUTE_CURRENT_PROJECT_VERSION ${APPLE_BUILD_NUMBER}
		XCODE_ATTRIBUTE_DEAD_CODE_STRIPPING "YES"
		XCODE_ATTRIBUTE_DEPLOYMENT_POSTPROCESSING[variant=Release] "YES"
		XCODE_ATTRIBUTE_STRIP_INSTALLED_PRODUCT[variant=Release] "YES"
		XCODE_ATTRIBUTE_STRIP_STYLE[variant=Release] "all"
		XCODE_ATTRIBUTE_GCC_GENERATE_DEBUGGING_SYMBOLS[variant=Release] "YES"
		XCODE_ATTRIBUTE_DEBUG_INFORMATION_FORMAT[variant=Release] "dwarf-with-dsym"
	)
	target_compile_options(${GAME_TARGET} PRIVATE $<$<CONFIG:Release>:-g>)
	if(NANOSAUR_USE_IOS_ANGLE AND CMAKE_GENERATOR STREQUAL "Xcode")
		set_target_properties(${GAME_TARGET} PROPERTIES
			XCODE_EMBED_FRAMEWORKS "${NANOSAUR_ANGLE_IOS_DIR}/libEGL.xcframework;${NANOSAUR_ANGLE_IOS_DIR}/libGLESv2.xcframework"
			XCODE_EMBED_FRAMEWORKS_CODE_SIGN_ON_COPY "YES"
			XCODE_EMBED_FRAMEWORKS_REMOVE_HEADERS_ON_COPY "YES"
		)
	endif()

	# Add iOS resources to bundle
	target_sources(${GAME_TARGET} PRIVATE
		"${CMAKE_SOURCE_DIR}/iOSBuild/${GAME_TARGET}/LaunchScreen.storyboard"
		"${CMAKE_SOURCE_DIR}/iOSBuild/${GAME_TARGET}/Assets.xcassets"
		"${CMAKE_SOURCE_DIR}/LICENSE.md"
		"${CMAKE_SOURCE_DIR}/THIRD-PARTY-LICENSES.md"
		"${GAME_DATADIR}"
	)
	set_source_files_properties(
		"${CMAKE_SOURCE_DIR}/iOSBuild/${GAME_TARGET}/LaunchScreen.storyboard"
		"${CMAKE_SOURCE_DIR}/iOSBuild/${GAME_TARGET}/Assets.xcassets"
		"${CMAKE_SOURCE_DIR}/LICENSE.md"
		"${CMAKE_SOURCE_DIR}/THIRD-PARTY-LICENSES.md"
		"${GAME_DATADIR}"
		PROPERTIES MACOSX_PACKAGE_LOCATION "Resources"
	)
endif()

# tvOS-specific bundle properties
if(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	set_target_properties(${GAME_TARGET} PROPERTIES
		MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/tvOSBuild/${GAME_TARGET}/Info.plist"
		XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "3"	# Apple TV
		XCODE_ATTRIBUTE_TVOS_DEPLOYMENT_TARGET "${CMAKE_OSX_DEPLOYMENT_TARGET}"
		XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "App Icon & Top Shelf Image"
		XCODE_ATTRIBUTE_INFOPLIST_KEY_UILaunchStoryboardName "LaunchScreen"
		XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER ${GAME_IDENTIFIER}
		XCODE_ATTRIBUTE_MARKETING_VERSION ${GAME_VERSION}
		XCODE_ATTRIBUTE_CURRENT_PROJECT_VERSION ${APPLE_BUILD_NUMBER}
		XCODE_ATTRIBUTE_DEAD_CODE_STRIPPING "YES"
		XCODE_ATTRIBUTE_DEPLOYMENT_POSTPROCESSING[variant=Release] "YES"
		XCODE_ATTRIBUTE_STRIP_INSTALLED_PRODUCT[variant=Release] "YES"
		XCODE_ATTRIBUTE_STRIP_STYLE[variant=Release] "all"
		XCODE_ATTRIBUTE_GCC_GENERATE_DEBUGGING_SYMBOLS[variant=Release] "YES"
		XCODE_ATTRIBUTE_DEBUG_INFORMATION_FORMAT[variant=Release] "dwarf-with-dsym"
	)
	target_compile_options(${GAME_TARGET} PRIVATE $<$<CONFIG:Release>:-g>)

	# Add tvOS resources to bundle
	target_sources(${GAME_TARGET} PRIVATE
		"${CMAKE_SOURCE_DIR}/tvOSBuild/${GAME_TARGET}/LaunchScreen.storyboard"
		"${CMAKE_SOURCE_DIR}/tvOSBuild/${GAME_TARGET}/Assets.xcassets"
		"${CMAKE_SOURCE_DIR}/LICENSE.md"
		"${CMAKE_SOURCE_DIR}/THIRD-PARTY-LICENSES.md"
		"${GAME_DATADIR}"
	)
	set_source_files_properties(
		"${CMAKE_SOURCE_DIR}/tvOSBuild/${GAME_TARGET}/LaunchScreen.storyboard"
		"${CMAKE_SOURCE_DIR}/tvOSBuild/${GAME_TARGET}/Assets.xcassets"
		"${CMAKE_SOURCE_DIR}/LICENSE.md"
		"${CMAKE_SOURCE_DIR}/THIRD-PARTY-LICENSES.md"
		"${GAME_DATADIR}"
		PROPERTIES MACOSX_PACKAGE_LOCATION "Resources"
	)
endif()

#------------------------------------------------------------------------------
# POST-BUILD (COPY ASSETS, ETC.)
#------------------------------------------------------------------------------

if(APPLE)
	if(CMAKE_SYSTEM_NAME STREQUAL "iOS" OR CMAKE_SYSTEM_NAME STREQUAL "tvOS")
		set(GAME_DATA_TARGET_LOCATION "$<TARGET_FILE_DIR:${GAME_TARGET}>")
	else()
		set(GAME_DATA_TARGET_LOCATION "$<TARGET_FILE_DIR:${GAME_TARGET}>/../Resources")
	endif()
else()
	set(GAME_DATA_TARGET_LOCATION "$<TARGET_FILE_DIR:${GAME_TARGET}>/Data")
endif()

# Android packages Data/ through Gradle assets (see build_android.sh); iOS/tvOS bundle it as a resource.
if(NOT NANOSAUR_MOBILE)
	add_custom_command(TARGET ${GAME_TARGET} POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_directory "${GAME_DATADIR}" "${GAME_DATA_TARGET_LOCATION}")
endif()

if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	set(INFO_PLIST "${GAME_DATA_TARGET_LOCATION}/../Info.plist")

	add_custom_command(TARGET ${GAME_TARGET} POST_BUILD
		# Copy extra resources to app bundle
		COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/packaging/mainmenu.nib ${GAME_DATA_TARGET_LOCATION}/mainmenu.nib

		# Info.plist: high-DPI support, Game Mode, honor mainmenu.nib
		COMMAND plutil -replace NSHighResolutionCapable -bool true ${INFO_PLIST}
		COMMAND plutil -replace LSApplicationCategoryType -string "public.app-category.games" ${INFO_PLIST}
		COMMAND plutil -replace NSMainNibFile -string "mainmenu" ${INFO_PLIST}
	)
endif()

# Windows-specific libraries
if(WIN32)
	# Copy SDL3 DLLs to output folder on Windows for convenience
	add_custom_command(TARGET ${GAME_TARGET} POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_RUNTIME_DLLS:${GAME_TARGET}> $<TARGET_FILE_DIR:${GAME_TARGET}>
		COMMAND_EXPAND_LISTS)

	# When installing (cmake --install), copy Visual Studio redistributable DLLs to install location
	include(InstallRequiredSystemLibraries)
endif()

# Copy documentation to output folder
configure_file(${CMAKE_SOURCE_DIR}/packaging/ReadMe.txt.in ${CMAKE_CURRENT_BINARY_DIR}/ReadMe.txt)

#------------------------------------------------------------------------------
# TESTS
#------------------------------------------------------------------------------

if(BUILD_TESTING AND NOT NANOSAUR_MOBILE)
	# Pure-logic tests that need no window or GL context.
	add_executable(NanosaurTouchControlsTests
		Tests/TouchControlsTests.c
		${GAME_SRCDIR}/System/TouchControls.c
		${GAME_SRCDIR}/System/TouchArt.c)
	target_include_directories(NanosaurTouchControlsTests PRIVATE ${GAME_GENERATED_INCLUDE_DIR} ${GAME_SRCDIR}/Headers)
	if(SDL_STATIC)
		target_link_libraries(NanosaurTouchControlsTests PRIVATE SDL3::SDL3-static)
	else()
		target_link_libraries(NanosaurTouchControlsTests PRIVATE SDL3::SDL3)
	endif()
	if(UNIX)
		target_link_libraries(NanosaurTouchControlsTests PRIVATE m)
	endif()
	if(WIN32 AND NOT SDL_STATIC)
		add_custom_command(TARGET NanosaurTouchControlsTests POST_BUILD
			COMMAND ${CMAKE_COMMAND} -E copy_if_different
				$<TARGET_RUNTIME_DLLS:NanosaurTouchControlsTests> $<TARGET_FILE_DIR:NanosaurTouchControlsTests>
			COMMAND_EXPAND_LISTS)
	endif()
	add_test(NAME touch_controls COMMAND NanosaurTouchControlsTests)
	set(_nanosaur_test_targets NanosaurTouchControlsTests)

	find_package(Python3 COMPONENTS Interpreter QUIET)
	if(Python3_Interpreter_FOUND)
		# Android APK asset extraction logic, exercised against plain files on the host.
		add_executable(NanosaurAssetExtractionTests
			Tests/AssetExtractionTests.cpp
			${GAME_SRCDIR}/System/AssetExtract.cpp)
		target_include_directories(NanosaurAssetExtractionTests PRIVATE ${GAME_GENERATED_INCLUDE_DIR} ${GAME_SRCDIR}/Headers)
		target_link_libraries(NanosaurAssetExtractionTests PRIVATE Pomme)
		if(SDL_STATIC)
			target_link_libraries(NanosaurAssetExtractionTests PRIVATE SDL3::SDL3-static)
		else()
			target_link_libraries(NanosaurAssetExtractionTests PRIVATE SDL3::SDL3)
		endif()
		if(MSVC)
			target_compile_definitions(NanosaurAssetExtractionTests PRIVATE WIN32_LEAN_AND_MEAN NOGDI NOUSER)
		endif()
		if(WIN32 AND NOT SDL_STATIC)
			add_custom_command(TARGET NanosaurAssetExtractionTests POST_BUILD
				COMMAND ${CMAKE_COMMAND} -E copy_if_different
					$<TARGET_RUNTIME_DLLS:NanosaurAssetExtractionTests> $<TARGET_FILE_DIR:NanosaurAssetExtractionTests>
				COMMAND_EXPAND_LISTS)
		endif()
		# Extraction recovery, deterministic asset manifests, and the Android build
		# wrappers' NDK cache handling (compilation itself is stubbed).
		add_test(NAME android_assets_and_wrappers COMMAND ${Python3_EXECUTABLE}
			"${CMAKE_SOURCE_DIR}/Tests/AndroidBuildTests.py" "${CMAKE_SOURCE_DIR}"
			$<TARGET_FILE:NanosaurAssetExtractionTests> ${CMAKE_COMMAND})

		list(APPEND _nanosaur_test_targets NanosaurAssetExtractionTests)

		add_test(NAME version_metadata COMMAND ${Python3_EXECUTABLE}
			"${CMAKE_SOURCE_DIR}/Tests/VersionMetadataTests.py" "${CMAKE_SOURCE_DIR}")
		add_test(NAME release_workflow COMMAND ${Python3_EXECUTABLE}
			"${CMAKE_SOURCE_DIR}/Tests/ReleaseWorkflowTests.py" "${CMAKE_SOURCE_DIR}")
	endif()

	if(SANITIZE AND NOT (WIN32 OR APPLE))
		foreach(_test_target IN LISTS _nanosaur_test_targets)
			target_compile_options(${_test_target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
			target_link_options(${_test_target} PRIVATE -fsanitize=address,undefined)
		endforeach()
	endif()
endif()
