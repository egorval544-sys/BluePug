cmake_minimum_required(VERSION 3.16)

# macOS: std::filesystem needs 10.15 or newer (must be set before project()).
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Oldest macOS version BluePug runs on")

project(BluePug VERSION 1.0.0 LANGUAGES C CXX)

# Downloaded files get the time of extraction (rebuilds work when URLs change).
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()

# Windows: link the C/C++ runtime statically, so bluepug.exe runs on a clean
# Windows without the Visual C++ Redistributable.
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  set(USE_MSVC_RUNTIME_LIBRARY_DLL OFF CACHE BOOL "" FORCE)   # GLFW
endif()

if(NOT CMAKE_CXX_STANDARD)
  if(MSVC)
    # C++/WinRT (the Windows Bluetooth backend) needs C++20 coroutines.
    set(CMAKE_CXX_STANDARD 20)
  else()
    set(CMAKE_CXX_STANDARD 17)
  endif()
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(BLUEPUG_BLUEZ       "Build the BlueZ (Linux, D-Bus) Bluetooth backend"  ON)
option(BLUEPUG_WINRT       "Build the WinRT (Windows 10/11) Bluetooth backend" ON)
option(BLUEPUG_FETCH_GLFW  "Always download GLFW instead of using a system copy" OFF)

# ---------------------------------------------------------------------------
# GLFW: use a system copy if there is one, otherwise download the 3.4 release
# ---------------------------------------------------------------------------
set(BLUEPUG_GLFW_TARGET "")
if(NOT BLUEPUG_FETCH_GLFW)
  find_package(glfw3 3.3 CONFIG QUIET)
  if(glfw3_FOUND AND TARGET glfw)
    set(BLUEPUG_GLFW_TARGET glfw)
    message(STATUS "BluePug: using system GLFW ${glfw3_VERSION}")
  else()
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
      pkg_check_modules(GLFW3 QUIET IMPORTED_TARGET glfw3>=3.3)
      if(GLFW3_FOUND)
        set(BLUEPUG_GLFW_TARGET PkgConfig::GLFW3)
        message(STATUS "BluePug: using system GLFW ${GLFW3_VERSION} (pkg-config)")
      endif()
    endif()
  endif()
endif()

if(NOT BLUEPUG_GLFW_TARGET)
  message(STATUS "BluePug: downloading GLFW 3.4")
  include(FetchContent)
  set(GLFW_BUILD_DOCS     OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_INSTALL        OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(glfw
    URL      https://github.com/glfw/glfw/releases/download/3.4/glfw-3.4.zip
    URL_HASH SHA256=b5ec004b2712fd08e8861dc271428f048775200a2df719ccf575143ba749a3e9
  )
  FetchContent_MakeAvailable(glfw)
  set(BLUEPUG_GLFW_TARGET glfw)
endif()

find_package(OpenGL QUIET)
find_package(Threads REQUIRED)

# ---------------------------------------------------------------------------
# Third party: Dear ImGui, glad (OpenGL 3.3 core loader)
# ---------------------------------------------------------------------------
set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)
add_library(imgui STATIC
  ${IMGUI_DIR}/imgui.cpp
  ${IMGUI_DIR}/imgui_draw.cpp
  ${IMGUI_DIR}/imgui_tables.cpp
  ${IMGUI_DIR}/imgui_widgets.cpp
  ${IMGUI_DIR}/backends/imgui_impl_glfw.cpp
  ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp
)
target_include_directories(imgui PUBLIC ${IMGUI_DIR} ${IMGUI_DIR}/backends)
target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_link_libraries(imgui PUBLIC ${BLUEPUG_GLFW_TARGET})
if(MSVC)
  target_compile_options(imgui PRIVATE /utf-8)
endif()

add_library(glad STATIC third_party/glad/src/gl.c)
target_include_directories(glad PUBLIC third_party/glad/include)

# ---------------------------------------------------------------------------
# Embedded assets (fonts + language files are compiled into the executable)
# ---------------------------------------------------------------------------
file(GLOB BLUEPUG_LANG_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/lang/*.lang)
file(GLOB BLUEPUG_SOUND_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/sounds/*.wav)
set(BLUEPUG_EMBED_FILES
  ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Nunito-Regular.ttf
  ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Nunito-Bold.ttf
  ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Nunito-Black.ttf
  ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/lucide-subset.ttf
  ${BLUEPUG_LANG_FILES}
  ${BLUEPUG_SOUND_FILES}
)
set(BLUEPUG_EMBED_REL "")
foreach(f IN LISTS BLUEPUG_EMBED_FILES)
  file(RELATIVE_PATH rel ${CMAKE_CURRENT_SOURCE_DIR}/assets ${f})
  list(APPEND BLUEPUG_EMBED_REL ${rel})
endforeach()
string(REPLACE ";" "|" BLUEPUG_EMBED_ARG "${BLUEPUG_EMBED_REL}")
set(BLUEPUG_EMBED_CPP ${CMAKE_CURRENT_BINARY_DIR}/generated/embedded_assets.cpp)
add_custom_command(
  OUTPUT  ${BLUEPUG_EMBED_CPP}
  COMMAND ${CMAKE_COMMAND} -DOUT=${BLUEPUG_EMBED_CPP} -DROOT=${CMAKE_CURRENT_SOURCE_DIR}/assets
          "-DFILES=${BLUEPUG_EMBED_ARG}" -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed.cmake
  DEPENDS ${BLUEPUG_EMBED_FILES} ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed.cmake
  COMMENT "Embedding BluePug fonts, sounds and language files"
  VERBATIM
)

# ---------------------------------------------------------------------------
# BluePug
# ---------------------------------------------------------------------------
set(BLUEPUG_SOURCES
  src/main.cpp
  src/App.cpp
  src/AppWelcome.cpp
  src/AppMain.cpp
  src/AppDialogs.cpp
  src/I18n.cpp
  src/Settings.cpp
  src/Platform.cpp
  src/Speech.cpp
  src/Sound.cpp
  src/audio_impl.c
  src/gfx/Glass.cpp
  src/ui/Theme.cpp
  src/ui/Fonts.cpp
  src/ui/Anim.cpp
  src/ui/Pug.cpp
  src/ui/Widgets.cpp
  src/bt/DeviceInfo.cpp
  src/bt/Backends.cpp
  src/bt/DemoBackend.cpp
  ${BLUEPUG_EMBED_CPP}
)

if(WIN32)
  # Icon (window, taskbar, Explorer), version information and the manifest.
  set(BLUEPUG_WIN_ASSETS ${CMAKE_CURRENT_SOURCE_DIR}/assets/windows)
  set(BLUEPUG_VERSION_COMMAS "${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0")
  if(MSVC)
    # The MSVC linker merges .manifest sources into its own manifest.
    set(BLUEPUG_RC_MANIFEST "")
    list(APPEND BLUEPUG_SOURCES assets/windows/bluepug.manifest)
  else()
    set(BLUEPUG_RC_MANIFEST "1 24 \"${BLUEPUG_WIN_ASSETS}/bluepug.manifest\"")
  endif()
  configure_file(assets/windows/bluepug.rc.in ${CMAKE_CURRENT_BINARY_DIR}/generated/bluepug.rc @ONLY)
  list(APPEND BLUEPUG_SOURCES ${CMAKE_CURRENT_BINARY_DIR}/generated/bluepug.rc)
endif()

if(APPLE)
  set(BLUEPUG_ICNS ${CMAKE_CURRENT_SOURCE_DIR}/assets/macos/bluepug.icns)
  set_source_files_properties(${BLUEPUG_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  list(APPEND BLUEPUG_SOURCES ${BLUEPUG_ICNS})
endif()

add_executable(bluepug WIN32 MACOSX_BUNDLE ${BLUEPUG_SOURCES})
target_include_directories(bluepug PRIVATE src third_party/stb third_party/miniaudio)
target_link_libraries(bluepug PRIVATE imgui glad ${BLUEPUG_GLFW_TARGET} Threads::Threads)
# miniaudio is third party code: build it quietly.
if(MSVC)
  set_source_files_properties(src/audio_impl.c PROPERTIES COMPILE_OPTIONS "/W0")
else()
  set_source_files_properties(src/audio_impl.c PROPERTIES COMPILE_OPTIONS "-w")
endif()
if(UNIX AND NOT APPLE)
  # miniaudio loads PipeWire/PulseAudio/ALSA at run time: no build dependency.
  target_link_libraries(bluepug PRIVATE ${CMAKE_DL_LIBS} m)
endif()
if(TARGET OpenGL::GL)
  target_link_libraries(bluepug PRIVATE OpenGL::GL)
endif()
target_compile_definitions(bluepug PRIVATE BLUEPUG_VERSION="${PROJECT_VERSION}")

if(MSVC)
  target_compile_options(bluepug PRIVATE /utf-8 /W3 /permissive- /bigobj /EHsc)
  target_compile_definitions(bluepug PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
  # Keep a normal main() while still being a GUI (no console window) program.
  target_link_options(bluepug PRIVATE /ENTRY:mainCRTStartup)
else()
  target_compile_options(bluepug PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
  if(WIN32)
    target_compile_definitions(bluepug PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  endif()
endif()

# --- Linux: BlueZ over D-Bus (sd-bus from libsystemd or libelogind) --------
if(UNIX AND NOT APPLE AND BLUEPUG_BLUEZ)
  find_package(PkgConfig QUIET)
  if(PKG_CONFIG_FOUND)
    pkg_check_modules(SDBUS QUIET IMPORTED_TARGET libsystemd)
    if(NOT SDBUS_FOUND)
      pkg_check_modules(SDBUS QUIET IMPORTED_TARGET libelogind)
    endif()
  endif()
  if(SDBUS_FOUND)
    message(STATUS "BluePug: BlueZ backend enabled (sd-bus ${SDBUS_VERSION})")
    target_sources(bluepug PRIVATE src/bt/BlueZBackend.cpp)
    target_compile_definitions(bluepug PRIVATE BLUEPUG_HAS_BLUEZ=1)
    target_link_libraries(bluepug PRIVATE PkgConfig::SDBUS)
  else()
    message(WARNING "BluePug: libsystemd (sd-bus) not found - only the demo Bluetooth backend will be built.\n"
                    "Install it, e.g. 'sudo apt install libsystemd-dev' or 'sudo dnf install systemd-devel'.")
  endif()
endif()

# --- Windows: WinRT (C++/WinRT from the Windows SDK) ------------------------
if(WIN32 AND BLUEPUG_WINRT)
  include(CheckIncludeFileCXX)
  set(CMAKE_REQUIRED_FLAGS "")
  if(MSVC)
    set(CMAKE_REQUIRED_FLAGS "/std:c++20 /EHsc")
  endif()
  check_include_file_cxx("winrt/Windows.Devices.Enumeration.h" BLUEPUG_HAVE_CPPWINRT)
  if(BLUEPUG_HAVE_CPPWINRT)
    message(STATUS "BluePug: WinRT Bluetooth backend enabled")
    target_sources(bluepug PRIVATE src/bt/WinRTBackend.cpp)
    target_compile_definitions(bluepug PRIVATE BLUEPUG_HAS_WINRT=1)
    # runtimeobject (not the windowsapp umbrella) keeps the usual Win32
    # functions imported from kernel32.dll and friends.
    target_link_libraries(bluepug PRIVATE runtimeobject ole32 oleaut32 bthprops)
  else()
    message(WARNING "BluePug: C++/WinRT headers not found - only the demo Bluetooth backend will be built.\n"
                    "Build with Visual Studio 2022 (Desktop development with C++, Windows 10/11 SDK) for real Bluetooth.")
  endif()
endif()

if(APPLE)
  set_target_properties(bluepug PROPERTIES
    OUTPUT_NAME "BluePug"
    MACOSX_BUNDLE_BUNDLE_NAME "BluePug"
    MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.bluepug"
    MACOSX_BUNDLE_ICON_FILE "bluepug.icns"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/assets/macos/Info.plist.in)
  target_link_libraries(bluepug PRIVATE "-framework CoreFoundation" "-framework CoreAudio" "-framework AudioToolbox")
endif()

# Copy the language folder next to the executable so people can drop in new
# translations without rebuilding (embedded languages are always available).
if(APPLE)
  set(BLUEPUG_LANG_OUT $<TARGET_BUNDLE_CONTENT_DIR:bluepug>/Resources/lang)
else()
  set(BLUEPUG_LANG_OUT $<TARGET_FILE_DIR:bluepug>/lang)
endif()
add_custom_command(TARGET bluepug POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory ${BLUEPUG_LANG_OUT}
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/assets/lang ${BLUEPUG_LANG_OUT}
  VERBATIM)
