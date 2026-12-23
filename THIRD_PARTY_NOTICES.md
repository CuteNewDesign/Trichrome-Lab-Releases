# Third-Party Notices

## Lensfun database (Studio)
Unmodified camera and lens XML data by the Lensfun project and its contributors:
https://github.com/lensfun/lensfun/tree/master/data/db
Distributed under CC BY-SA 3.0. See third_party/lensdb/COPYING.CC_BY-SA_3.0
(or licenses/Lensfun-CC-BY-SA-3.0.txt). Source archive SHA-256:
1BCDD7353FDF23258BE643A46E5DDF304E6F9B5179E85A222E15EEFBC34379FF.
The Studio XML reader and correction implementation are independent; no Lensfun library is linked.


## Adobe DNG SDK and bundled JPEG XL dependencies (2026-11-25 addition)

The DCP export/preview mode incorporates Adobe DNG SDK 1.7.1 build 2802
inside the application. It does not execute or require Adobe DNG Converter.
Adobe does not endorse this application. The SDK is subject to its own
license, not the application's GPL notice. Full terms are in
`third_party/adobe_dng/LICENSE.txt` and installed as `licenses/Adobe-DNG-SDK.txt`.
Commercial distributors should review those terms, including distribution,
indemnification and trademark conditions.

The SDK's bundled libjxl, Highway, Brotli and skcms sources and license notices
are retained under `third_party/adobe_dng/libjxl/`; standalone license copies
are included in the Windows installation's `licenses` directory. JPEG and zlib
are linked from the same dependency installation as the existing application.
MinGW pthread selection and optional-XMP compilation guards are the only SDK
source modifications. See `docs/DCP_WORKFLOW_20261125_ZH.md`.

SoftLoaf Trichrome depends on third-party open-source software. This file is a
summary for packagers and contributors; the dependency licenses themselves are
authoritative.

## Qt

The desktop application uses Qt 6 modules including Core, Gui, Qml, Quick,
Quick Controls, Quick Dialogs, and Widgets.

Qt is available under commercial and open-source licenses. Builds of this
project are intended to use the open-source LGPL terms unless a distributor has
a separate Qt commercial license. Distributors must comply with the applicable
Qt license obligations, including dynamic-linking and replacement requirements
where required by the LGPL.

## LibRaw

RAW file decoding uses LibRaw. LibRaw is distributed under dual licensing terms
including LGPL and CDDL options. Distributors must comply with the selected
LibRaw license.

Windows and the macOS 14 build scripts use LibRaw 0.22.3:
https://www.libraw.org/data/LibRaw-0.22.3.tar.gz
(SHA-256: 789f3c33466210a1a0907f747a97c715d21bbf4af712f257fcbbd90111b227e4).
Trichrome Lab modified `src/decoders/load_mfbacks.cpp` on 2026-12-23 to
decode Hasselblad X2D four-shot FFF files. This change is not part of the
upstream release. Both platforms build the thread-safe `raw_r` target.
Windows uses OpenMP and the CMake wrapper in `third_party/libraw/` with
vcpkg dependency and install-layout patches. Both upstream license texts
and COPYRIGHT are included in source and installed under `licenses/LibRaw-*`.

The Windows package also includes MinGW GCC 13.1's `libgomp-1.dll`, together
with `licenses/GCC-GPL3.txt` and `licenses/GCC-Runtime-Exception.txt` copied
from the same compiler distribution. Upstream runtime sources are part of
GCC: https://gcc.gnu.org/releases.html .

## OpenCV

Image processing uses OpenCV. OpenCV is distributed under the Apache License
2.0.

## Little CMS

ICC profile generation uses Little CMS. Little CMS is distributed under the MIT
License.

## C++ Standard Library And Platform SDKs

Binary packages may also include or link against platform runtime components,
compiler runtimes, and operating-system SDK libraries. Those components are
governed by their respective vendor terms.

## RAW Test Data

Public RAW compatibility fixtures should not be committed to this repository.
Use manifests, checksums, and local caches instead. The suggested local cache is:

```text
~/Desktop/Film/raw.pixls.us/
```
