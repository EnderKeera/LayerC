# Compile and link with the editor's actual toolkit flags, never run the result.
# NO_CACHE also checks an in-place replacement of the same fltk-config/sysroot.
function(layerc_probe_fltk result condition body)
    set(source "#include <FL/fl_config.h>\n#if !(${condition})\n#error Missing FLTK capability\n#endif\n#include <FL/platform.H>\nint main() { ${body} }\n")
    set(include_flags)
    if(LAYERC_EDITOR_SYSROOT)
        list(APPEND include_flags -isystem "${LAYERC_EDITOR_SYSROOT}/usr/include")
    endif()
    # layerc_x11 links the discovered X11 library before fltk-config's
    # flags. An extracted development root may contain only a static libX11.
    set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
    try_compile(pass SOURCE_FROM_CONTENT fltk_probe.cpp "${source}"
        COMPILE_DEFINITIONS ${include_flags} ${LAYERC_FLTK_CXXFLAGS}
        LINK_LIBRARIES "${X11_X11_LIB}" ${LAYERC_FLTK_LDFLAGS} NO_CACHE)
    if(pass)
        set(${result} 1 PARENT_SCOPE)
    else()
        set(${result} 0 PARENT_SCOPE)
    endif()
endfunction()

function(layerc_system_fltk_capabilities)
    # Required capability set: linked X11 in every mode (the frontend calls
    # fl_x11_display()) and linked Wayland unless the source-build opt-out
    # is requested. These probes are the single result behind both
    # selection (layerc_fltk_problem, consumed by LinuxEditorGUI.cmake)
    # and evidence (layerc_fltk_x11/wayland/cairo), so a header/link
    # mismatch can neither pass selection nor be recorded as capable.
    layerc_probe_fltk(x11_probe "FLTK_USE_X11" "return XFlush(fl_x11_display());")
    # Probe hybrid use, not a Wayland-only executable. With --as-needed the
    # link otherwise drops the selected shared X11 library and fltk-config's
    # later -lX11 can pull in an incomplete sysroot's static archive instead.
    layerc_probe_fltk(wayland_probe "FLTK_USE_WAYLAND"
        "XFlush(fl_x11_display()); return fl_wl_display() != nullptr;")
    layerc_probe_fltk(cairo_probe "FLTK_USE_CAIRO" "return 0;")
    set(layerc_fltk_x11 ${x11_probe} PARENT_SCOPE)
    set(layerc_fltk_wayland ${wayland_probe} PARENT_SCOPE)
    set(layerc_fltk_cairo ${cairo_probe} PARENT_SCOPE)
    if(NOT x11_probe)
        set(layerc_fltk_problem "system FLTK ${LAYERC_FLTK_VERSION} lacks the X11 backend (X11 compile/link probe failed); the Linux editor requires linked X11 in all modes" PARENT_SCOPE)
        return()
    endif()
    if(NOT LAYERC_EDITOR_X11_ONLY AND NOT wayland_probe)
        set(layerc_fltk_problem "system FLTK ${LAYERC_FLTK_VERSION} lacks the Wayland backend (Wayland compile/link probe failed); source builds can request LAYERC_EDITOR_X11_ONLY=ON" PARENT_SCOPE)
        return()
    endif()
endfunction()

# Preflight upstream's hard requirements before entering add_subdirectory:
# missing optional editor dependencies must not break a daemon/source build.
function(layerc_fltk_missing_dependencies result)
    find_package(X11 QUIET)
    set(extensions Xft)
    set(missing)
    if(NOT LAYERC_EDITOR_X11_ONLY)
        list(APPEND extensions Xfixes Xrender Xcursor Xinerama)
        foreach(module "wayland-client >= 1.18" wayland-cursor "wayland-protocols >= 1.15"
                wayland-scanner xkbcommon pangocairo pangoxft cairo "libdecor-0 >= 0.2.0" dbus-1)
            execute_process(COMMAND "${PKG_CONFIG_EXECUTABLE}" ${PKG_CONFIG_ARGN} --exists "${module}"
                RESULT_VARIABLE status)
            if(NOT status STREQUAL "0")
                list(APPEND missing "${module}")
            endif()
        endforeach()
        find_program(scanner wayland-scanner NO_CACHE)
        if(NOT scanner)
            list(APPEND missing "wayland-scanner executable")
        endif()
        pkg_get_variable(libdir libdecor-0 libdir)
        if(NOT IS_DIRECTORY "${libdir}/libdecor/plugins-1")
            list(APPEND missing "libdecor/plugins-1 directory")
        endif()
        pkg_get_variable(protocols wayland-protocols pkgdatadir)
        foreach(xml stable/xdg-shell/xdg-shell.xml unstable/text-input/text-input-unstable-v3.xml)
            if(NOT EXISTS "${protocols}/${xml}")
                list(APPEND missing "wayland-protocols/${xml}")
            endif()
        endforeach()
    endif()
    foreach(ext IN LISTS extensions)
        if(NOT X11_${ext}_FOUND)
            list(APPEND missing "${ext} development files")
        endif()
    endforeach()
    list(JOIN missing ", " reason)
    set(${result} "${reason}" PARENT_SCOPE)
endfunction()
