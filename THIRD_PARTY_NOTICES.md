# Third-party notices

This file records vendored code and the runtime files packages redistribute.

## miniz 3.1.2

See `third_party/miniz/UPSTREAM.md` for its pinned tag, commit and SHA-256
values and `third_party/miniz/LICENSE` for the MIT text. Installs ship both
files under `licenses/miniz/` in the Windows ZIP and under
`share/licenses/LayerC/miniz/` on Linux and in the Flatpak.

## FLTK 1.4.5

See `third_party/fltk/UPSTREAM.md` for the pinned release archive, commit and
per-file SHA-256 values. `third_party/fltk/COPYING` contains the GNU Library
General Public License, version 2, with the FLTK exception permitting static
linking. The snapshot is unmodified except for the changes that `UPSTREAM.md`
records. It also retains upstream bundled image libraries and their notices in
`jpeg/`, `png/` and `zlib/`.

The Windows `layere.exe` statically links only the base FLTK library, without
OpenGL or the image libraries. Native Linux uses the distribution's
FLTK (1.4 or later); a Linux source build on a distribution without it
statically links the same base library from this snapshot, and the Flatpak
builds the checksum-pinned 1.4.5 archive.
FLTK licensing and provenance ship under `licenses/fltk/` on Windows and
`share/licenses/LayerC/fltk/` on Linux and in the Flatpak.

### Linux hybrid FLTK: libdecor helpers and Wayland protocols

Even with system libdecor, static hybrid FLTK incorporates `desktop-settings.c`,
`os-compatibility.c` and FLTK's plugin interface with definitions derived from
libdecor's headers and Cairo/GTK decorations. Neither decoration plugin nor
libdecor itself is built into FLTK. The libdecor license also ships under
`share/licenses/LayerC/fltk/libdecor/LICENSE`.

    Copyright © 2012 Collabora, Ltd.
    Copyright © 2017-2018 Red Hat Inc.
    Copyright © 2018 Jonas Ådahl
    Copyright © 2019, 2021 Christian Rauch
    Copyright © 2024 Colin Kinloch

FLTK generates protocol bindings from the bundled `gtk-shell.xml` and the
system wayland-protocols XML files. For `xdg-shell.xml`:

    Copyright © 2008-2013 Kristian Høgsberg
    Copyright © 2013 Rafael Antognolli
    Copyright © 2013 Jasper St. Pierre
    Copyright © 2010-2013 Intel Corporation
    Copyright © 2015-2017 Samsung Electronics Co., Ltd
    Copyright © 2015-2017 Red Hat Inc.

For the libdecor code and xdg-shell protocol above:

    Permission is hereby granted, free of charge, to any person obtaining a
    copy of this software and associated documentation files (the "Software"),
    to deal in the Software without restriction, including without limitation
    the rights to use, copy, modify, merge, publish, distribute, sublicense,
    and/or sell copies of the Software, and to permit persons to whom the
    Software is furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice (including the next
    paragraph) shall be included in all copies or substantial portions of the
    Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
    THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
    FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
    DEALINGS IN THE SOFTWARE.

For `text-input-unstable-v3.xml`:

    Copyright © 2012, 2013 Intel Corporation
    Copyright © 2015, 2016 Jan Arne Petersen
    Copyright © 2017, 2018 Red Hat, Inc.
    Copyright © 2018 Purism SPC

    Permission to use, copy, modify, distribute, and sell this
    software and its documentation for any purpose is hereby granted
    without fee, provided that the above copyright notice appear in
    all copies and that both that copyright notice and this permission
    notice appear in supporting documentation, and that the name of
    the copyright holders not be used in advertising or publicity
    pertaining to distribution of the software without specific,
    written prior permission. The copyright holders make no
    representations about the suitability of this software for any
    purpose. It is provided "as is" without express or implied
    warranty.

    THE COPYRIGHT HOLDERS DISCLAIM ALL WARRANTIES WITH REGARD TO THIS
    SOFTWARE, INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND
    FITNESS, IN NO EVENT SHALL THE COPYRIGHT HOLDERS BE LIABLE FOR ANY
    SPECIAL, INDIRECT OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
    WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN
    AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION,
    ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF
    THIS SOFTWARE.

## Wayland protocols in `layerd`

Linux builds with Wayland support compile client code that `wayland-scanner`
generates from these protocol files.

From the vendored `third_party/wayland-protocols/`, for
`wlr-layer-shell-unstable-v1.xml`:

    Copyright © 2017 Drew DeVault

and for `wlr-foreign-toplevel-management-unstable-v1.xml`:

    Copyright © 2018 Ilia Bozhinov

both under the same permission notice as `text-input-unstable-v3.xml` above.

From the system wayland-protocols, `xdg-shell.xml`, whose notice is above, and
`xdg-output-unstable-v1.xml`:

    Copyright © 2017 Red Hat Inc.

under the same permission notice as `xdg-shell.xml`.

## Microsoft Xbox Game Bar SDK

Only the optional Game Bar MSIX contains files from the
`Microsoft.Gaming.XboxGameBar` NuGet package. Microsoft owns them and licenses
them under the terms included in that package; LayerC's license does not apply
to them. `LICENSE-EXCEPTION.txt` permits combining LayerC with them. The
portable ZIP and the Linux packages contain none of them.

## Microsoft Visual C++ runtime

Windows packages built with MSVC carry unmodified copies of `msvcp140.dll`,
`vcruntime140.dll` and `vcruntime140_1.dll` from the redistributable folder of
the Visual Studio that built them. Microsoft owns them and licenses them for
redistribution with programs built by Visual Studio; LayerC's license does not
apply to them. `LICENSE-EXCEPTION.txt` permits combining LayerC with them.
