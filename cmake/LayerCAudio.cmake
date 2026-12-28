# Sound cue playback. layerc_audio always builds: without LAYERC_SOUND_CUES or
# a backend it reports sound as unavailable, and cues in profiles still load
# and save unchanged. No backend adds an import or a needed library, so nothing
# audio-related is loaded before a cue needs it.
add_library(layerc_audio STATIC
    src/audio/cue_mailbox.cpp
    src/audio/cue_player.cpp
    src/audio/cue_pump.cpp)
target_include_directories(layerc_audio PUBLIC src/audio/include PRIVATE src/audio)
target_link_libraries(layerc_audio PUBLIC layerc_core)

if(NOT LAYERC_SOUND_CUES)
    set(layerc_audio_unavailable "sound_cues_not_built")
elseif(WIN32)
    set(layerc_audio_unavailable "")
    target_sources(layerc_audio PRIVATE src/audio/win32/wasapi_output.cpp)
    # Only the header-only handle helper comes from the platform layer.
    target_include_directories(layerc_audio PRIVATE src/platform/win32/include)
    target_compile_definitions(layerc_audio PRIVATE
        WINVER=0x0A00
        _WIN32_WINNT=0x0A00)
    target_link_libraries(layerc_audio PRIVATE ole32 uuid)
elseif(TARGET layerc_pipewire_library)
    set(layerc_audio_unavailable "")
    add_library(layerc_audio_pipewire STATIC
        src/audio/linux/pipewire_output.cpp
        src/audio/linux/pipewire_stream.c)
    target_include_directories(layerc_audio_pipewire PRIVATE src/audio src/audio/include)
    # Headers only: the library is opened at run time.
    target_include_directories(layerc_audio_pipewire SYSTEM PRIVATE ${LAYERC_PIPEWIRE_INCLUDE_DIRS})
    target_compile_options(layerc_audio_pipewire PRIVATE ${LAYERC_PIPEWIRE_CFLAGS_OTHER})
    target_link_libraries(layerc_audio_pipewire PRIVATE layerc_core layerc_pipewire_library)
    layerc_enable_warnings(layerc_audio_pipewire)
    target_link_libraries(layerc_audio PRIVATE layerc_audio_pipewire)
else()
    set(layerc_audio_unavailable "pipewire_not_built")
endif()

if(layerc_audio_unavailable)
    target_sources(layerc_audio PRIVATE src/audio/no_audio_output.cpp)
    target_compile_definitions(layerc_audio PRIVATE
        "LAYERC_AUDIO_UNAVAILABLE=\"${layerc_audio_unavailable}\"")
endif()

if(WIN32)
    layerc_win32(layerc_audio)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(layerc_audio PUBLIC Threads::Threads)
    layerc_enable_warnings(layerc_audio)
endif()
