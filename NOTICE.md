# Third-party notices

## Minimal AgX

The Minimal AgX algorithm constants, matrices, log range, and default contrast
polynomial in `Shaders/Private/TonemapperAgX.ush` are based on the MIT-licensed
HLSL implementation identified below.

    https://github.com/adepke/VanguardEngine
    VanguardEngine/Shaders/ToneMapping.hlsli
    commit 04eb139c1fd3e93be6cd966bb03e5f5e8817dfd5

That implementation credits AgX to Troy Sobotka and the minimal implementation
to Benjamin Wrensch. The VanguardEngine MIT License follows.

```
MIT License

Copyright (c) 2019-2022 Andrew Depke

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Unreal Engine

The runtime bindings and grading shaders include portions adapted from Unreal
Engine 5.8.3 and 5.9. The desktop pass references Unreal Engine's own
`/Engine/Private/PostProcessTonemap.usf`. Epic Games copyright and Unreal
Engine license terms continue to apply to those portions. The root MIT
license does not relicense Epic code.

## GT / Uchimura

`TonemapperUchimura.ush` implements the curve described by Hajime Uchimura,
Polyphony Digital, in [HDR theory and practice](https://www.polyphony.co.jp/publications/sa2018/).

## Khronos PBR Neutral

Copyright 2024 The Khronos Group Inc.
[Khronos PBR Neutral Tone Mapper](https://github.com/KhronosGroup/ToneMapping/tree/main/PBR_Neutral)
is licensed under [Creative Commons Attribution 4.0 International](https://creativecommons.org/licenses/by/4.0/).
`TonemapperPBRNeutral.ush` adapts the equations to HLSL, combines constants
and expresses highlight desaturation as a blend of normalized RGB with white.

## OpenDRT

`Resources/OpenDRT.bin` is derived from Jed Smith's
[OpenDRT v1.0.0 OCIO mini-config v2](https://github.com/jedypod/open-display-transform/releases/tag/v1.0.0).
`Tools/PackOpenDRT.py` resamples the inverse shaper and packs the Default,
Colorful and Umbra Rec.1886 cubes as half floats. `TonemapperOpenDRT.ush`
uses the ACEScg conversion matrix from that config. The following license
is from the mini-config archive.

```
The MIT License (MIT)
Copyright © 2025 Jedediah Smith

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the “Software”), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
```

## AMD FidelityFX LPM

The curve setup in `TonemapperSwithcerLUT.cpp` and mapping in
`TonemapperLPM.ush` specialize the FP32 algorithm in
[AMD FidelityFX LPM 1.20200225](https://github.com/GPUOpen-Effects/FidelityFX-LPM/blob/master/ffx-lpm/ffx_lpm.h)
for the plugin's display targets.

```
MIT LICENSE
===========
Copyright (c) 2017-2019 Advanced Micro Devices, Inc. All rights reserved.
-----------
Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation
files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy,
modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:
-----------
The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
Software.
-----------
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
```
