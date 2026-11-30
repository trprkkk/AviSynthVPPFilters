# Third-party notices

AviSynthVPPFilters (MIT, see LICENSE) bundles the following third-party headers so
that the project builds without external dependencies. They are unmodified copies.

## include/avisynth/ - AviSynth+ plugin interface

Source: https://github.com/AviSynth/AviSynthPlus (avisynth.h and the avs/ headers,
AviSynth+ 3.7.x, plugin interface v11).

License: GNU General Public License version 2 or later, with the AviSynth linking
exception. The header states:

> As a special exception, the copyright holders of Avisynth give you permission to
> link Avisynth with independent modules that communicate with Avisynth solely
> through the interfaces defined in avisynth.h, regardless of the license terms of
> these independent modules, and to copy and distribute the resulting combined work
> under terms of your choice, provided that every copy of the combined work is
> accompanied by a complete copy of the source code of Avisynth (the version of
> Avisynth used to produce the combined work), being distributed under the terms of
> the GNU General Public License plus this exception.

These headers are only used to compile the plugin; the plugin is not derived from
AviSynth itself. If you redistribute binaries, keep a copy of the AviSynth+ source
available (for example by linking to the upstream repository).

## include/CL/ - Khronos OpenCL API headers

Source: https://github.com/KhronosGroup/OpenCL-Headers

License: Apache License 2.0. See https://www.apache.org/licenses/LICENSE-2.0 for the
full text. The headers carry their own copyright notices, which were kept intact.

`OpenCL.dll` is loaded at runtime; nothing is linked at build time.

## Option semantics

The `--vpp-*` option names, ranges and default values follow rigaya's NVEnc and
QSVEnc (MIT licensed, https://github.com/rigaya/NVEnc,
https://github.com/rigaya/QSVEnc). No upstream source code was copied: the filters
are an independent reimplementation of the documented option semantics, and the
kernels are written from scratch.

## Test dependencies

`scripts/test-avisynth.ps1` requires an installed AviSynth+ and uses its `Compare()`
function. AviSynth+ is not redistributed with this repository.
