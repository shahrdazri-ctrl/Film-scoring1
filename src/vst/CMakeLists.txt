# The SDK was configured in its own directory. Its packaging helpers also
# need these paths in the caller's scope, in particular for the platform entry.
set(public_sdk_SOURCE_DIR "${STRATA_VST3_SDK}/public.sdk")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
smtg_add_vst3plugin(Strata plugin.cpp)
if(MINGW AND SMTG_CREATE_BUNDLE_FOR_WINDOWS AND NOT CMAKE_CONFIGURATION_TYPES)
  # SDK 3.8.1 configures the bundle's binary path for multi-config generators.
  get_target_property(bundle Strata SMTG_PLUGIN_PACKAGE_PATH)
  get_target_property(arch Strata SMTG_WIN_ARCHITECTURE_NAME)
  set_target_properties(Strata PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${bundle}/Contents/${arch}")
endif()
target_link_libraries(Strata PRIVATE strata sdk)
target_compile_features(Strata PRIVATE cxx_std_20)
target_compile_definitions(Strata PRIVATE STRATA_VERSION="${PROJECT_VERSION}")
set_target_properties(Strata PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
smtg_target_add_plugin_resource(Strata "${STRATA_VST3_SDK}/LICENSE.txt" "licenses/sdk")
if(SMTG_ENABLE_VSTGUI_SUPPORT)
  smtg_target_add_plugin_resource(Strata "${STRATA_VST3_SDK}/vstgui4/LICENSE" "licenses/vstgui")
  target_sources(Strata PRIVATE editor.cpp)
  target_compile_definitions(Strata PRIVATE STRATA_EDITOR=1)
  target_link_libraries(Strata PRIVATE vstgui_support)
  if(MINGW)
    # The platform implementation names these via MSVC-specific linker pragmas.
    target_link_libraries(vstgui PUBLIC dwmapi windowscodecs d2d1 dwrite shlwapi imm32 d3d11 opengl32 glu32)
  endif()
endif()
if(APPLE)
  smtg_target_set_bundle(Strata BUNDLE_IDENTIFIER "org.filmscoring.strata" COMPANY_NAME "Film Scoring")
endif()

# Exercise the package via the SDK loader, including its exported factory,
# independently of the validator's generic conformance checks.
option(STRATA_VST3_HOST_TEST "Build a host roundtrip test for the Strata bundle" ON)
if(STRATA_VST3_HOST_TEST)
  set(hosting "${public_sdk_SOURCE_DIR}/source/vst/hosting")
  add_executable(strata_vst_tests
    host_test.cpp
    "${hosting}/plugprovider.cpp"
    "${public_sdk_SOURCE_DIR}/source/common/memorystream.cpp")
  if(APPLE)
    enable_language(OBJCXX)
    target_sources(strata_vst_tests PRIVATE "${hosting}/module_mac.mm")
    set_source_files_properties("${hosting}/module_mac.mm" PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(strata_vst_tests PRIVATE "-framework Cocoa")
  elseif(WIN32)
    target_sources(strata_vst_tests PRIVATE "${hosting}/module_win32.cpp")
  else()
    target_sources(strata_vst_tests PRIVATE "${hosting}/module_linux.cpp")
  endif()
  target_include_directories(strata_vst_tests PRIVATE "${PROJECT_SOURCE_DIR}/tools")
  target_link_libraries(strata_vst_tests PRIVATE sdk_hosting strata ${CMAKE_DL_LIBS})
  add_dependencies(strata_vst_tests Strata)
  get_target_property(package_path Strata SMTG_PLUGIN_PACKAGE_PATH)
  add_test(NAME strata_vst_tests COMMAND strata_vst_tests "${package_path}"
           "${PROJECT_SOURCE_DIR}/artifacts/strata/Scoring")
endif()

# Optional Apple development wrapper. The SDK installs a linked component
# into the developer's user plug-in directory, so keep this opt-in.
option(STRATA_AUV2 "Build the Strata Audio Unit with Xcode and AudioUnitSDK" OFF)
if(STRATA_AUV2)
  if(NOT APPLE OR NOT XCODE OR NOT SMTG_ENABLE_AUV2_BUILDS OR NOT SMTG_AUDIOUNIT_SDK_PATH)
    message(FATAL_ERROR "Strata AUv2 requires Xcode and SMTG_AUDIOUNIT_SDK_PATH")
  endif()
  enable_language(OBJCXX)
  list(APPEND CMAKE_MODULE_PATH "${STRATA_VST3_SDK}/cmake/modules")
  include(SMTG_AddVST3AuV2)
  smtg_target_add_auv2(StrataAU
    BUNDLE_NAME Strata
    BUNDLE_IDENTIFIER org.filmscoring.strata.auv2
    INFO_PLIST_TEMPLATE "${CMAKE_CURRENT_SOURCE_DIR}/au-info.plist"
    VST3_PLUGIN_TARGET Strata)
endif()
