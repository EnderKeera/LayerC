# The pinned FLTK 1.4.5 build. Windows always uses it. Native Linux links its
# distribution's FLTK with the 1.4 floor and uses this build only as the
# source-build fallback of cmake/LinuxEditorGUI.cmake when that is missing;
# Flatpak pins the same upstream archive. No download occurs while
# configuring, building or running LayerC.
if(NOT WIN32 AND NOT LAYERC_FLTK_BUNDLED)
    message(FATAL_ERROR "The vendored FLTK build is the Linux fallback only when the system lacks FLTK 1.4")
endif()

# A function confines upstream helper variables and directory-wide flags.
function(layerc_add_fltk_vendor)
    set(disabled
            FLTK_BUILD_SHARED_LIBS FLTK_BUILD_GL FLTK_BUILD_FORMS
            FLTK_BUILD_FLUID FLTK_BUILD_FLTK_OPTIONS FLTK_BUILD_TEST
            FLTK_BUILD_EXAMPLES FLTK_BUILD_HTML_DOCS FLTK_BUILD_PDF_DOCS
            FLTK_BUILD_FLUID_DOCS)
    if(NOT WIN32)
        # Only the base library is linked. Hybrid FLTK uses Cairo/Pango on
        # both backends; LayerE still explicitly starts on X11.
        list(APPEND disabled FLTK_USE_SYSTEM_LIBJPEG FLTK_USE_SYSTEM_LIBPNG FLTK_USE_SYSTEM_ZLIB)
        set(FLTK_BACKEND_X11 ON CACHE BOOL "Build the FLTK X11 backend" FORCE)
        if(LAYERC_EDITOR_X11_ONLY)
            list(APPEND disabled FLTK_BACKEND_WAYLAND FLTK_USE_PANGO FLTK_GRAPHICS_CAIRO)
            set(FLTK_USE_XFT ON CACHE BOOL "Use Xft for the X11-only editor" FORCE)
        else()
            foreach(option FLTK_BACKEND_WAYLAND FLTK_USE_SYSTEM_LIBDECOR FLTK_USE_DBUS)
                set(${option} ON CACHE BOOL "Required for LayerC's hybrid FLTK" FORCE)
            endforeach()
        endif()
    endif()
    foreach(option IN LISTS disabled)
        set(${option} OFF CACHE BOOL "Disabled in LayerC's pinned FLTK build" FORCE)
    endforeach()
    # Upstream sources are not written for unity builds (the CI preset turns
    # them on); this function-scoped value keeps them as separate units.
    set(CMAKE_UNITY_BUILD OFF)
    # SYSTEM makes upstream includes external to MSVC/MinGW diagnostics.
    # EXCLUDE_FROM_ALL keeps upstream tools and install rules out of LayerC.
    add_subdirectory("${PROJECT_SOURCE_DIR}/third_party/fltk"
        "${PROJECT_BINARY_DIR}/third_party/fltk" EXCLUDE_FROM_ALL SYSTEM)
    get_directory_property(layerc_fltk_version
        DIRECTORY "${PROJECT_SOURCE_DIR}/third_party/fltk" DEFINITION FLTK_VERSION)
    if(NOT WIN32)
        foreach(feature X11 WAYLAND CAIRO SYSTEM_LIBDECOR)
            set(var FLTK_USE_${feature})
            if(feature STREQUAL "SYSTEM_LIBDECOR")
                set(var USE_SYSTEM_LIBDECOR) # effective, not the requested cache option
            endif()
            get_directory_property(enabled DIRECTORY "${PROJECT_SOURCE_DIR}/third_party/fltk"
                DEFINITION ${var})
            string(TOLOWER "${feature}" name)
            if(enabled)
                set(layerc_fltk_${name} 1 PARENT_SCOPE)
            elseif(LAYERC_EDITOR_X11_ONLY)
                set(layerc_fltk_${name} 0 PARENT_SCOPE)
            else()
                message(FATAL_ERROR "LayerC requires hybrid FLTK with system libdecor; ${var} is disabled")
            endif()
        endforeach()
    endif()
    if(NOT layerc_fltk_version VERSION_EQUAL "1.4.5")
        message(FATAL_ERROR "LayerC's pinned FLTK build must be version 1.4.5")
    endif()
endfunction()
layerc_add_fltk_vendor()

add_library(layerc_fltk_vendor INTERFACE)
target_link_libraries(layerc_fltk_vendor INTERFACE fltk::fltk)
