cmake_minimum_required(VERSION 3.22)
project(Cream87 VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4)
FetchContent_MakeAvailable(JUCE)
juce_add_plugin(Cream87
    PRODUCT_NAME "Cream 87 Preamp"
    PLUGIN_MANUFACTURER_CODE Crm8
    PLUGIN_CODE C87p
    FORMATS VST3 Standalone
    VST3_CATEGORIES Fx
    MICROPHONE_PERMISSION_ENABLED TRUE)
target_sources(Cream87 PRIVATE Source/Plugin.cpp)
target_compile_definitions(Cream87 PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(Cream87 PRIVATE juce::juce_audio_utils juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
