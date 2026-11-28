// This file is part of the FidelityFX SDK.
//
// Copyright (C) 2024 Advanced Micro Devices, Inc.
// 
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files(the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and /or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions :
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.

#ifndef FFX_FSR3UPSCALER_OPTION_REPROJECT_USE_LANCZOS_TYPE
#define FFX_FSR3UPSCALER_OPTION_REPROJECT_USE_LANCZOS_TYPE 0 // Reference
#endif

FfxFloat32x4 WrapHistory(FfxInt32x2 iPxSample)
{
    return LoadHistory(iPxSample);
}

DeclareCustomFetchBicubicSamples(FetchHistorySamples, WrapHistory)
DeclareCustomTextureSample(HistorySample, FFX_FSR3UPSCALER_GET_LANCZOS_SAMPLER1D(FFX_FSR3UPSCALER_OPTION_REPROJECT_USE_LANCZOS_TYPE), FetchHistorySamples)

#if FFX_HALF
FFX_MIN16_F4 WrapHistory16(FfxInt32x2 iPxSample)
{
    return FFX_MIN16_F4(LoadHistory(iPxSample));
}

DeclareCustomFetchBicubicSamplesMin16(FetchHistorySamples16, WrapHistory16)
DeclareCustomTextureSampleMin16(HistorySample16, FFX_FSR3UPSCALER_GET_LANCZOS_SAMPLER1D(FFX_FSR3UPSCALER_OPTION_REPROJECT_USE_LANCZOS_TYPE), FetchHistorySamples16)
#endif

// Nightcap: Catmull-Rom from five bilinear reads (the corner taps dropped)
// in place of the 16-read Lanczos.
FfxFloat32x4 HistorySampleCatmullRom(FfxFloat32x2 fUv, FfxFloat32x2 fSize)
{
    const FfxFloat32x2 fPos = fUv * fSize;
    const FfxFloat32x2 fCenter = floor(fPos - 0.5f) + 0.5f;
    const FfxFloat32x2 f = fPos - fCenter;
    const FfxFloat32x2 w0 = f * (-0.5f + f * (1.0f - 0.5f * f));
    const FfxFloat32x2 w1 = 1.0f + f * f * (-2.5f + 1.5f * f);
    const FfxFloat32x2 w2 = f * (0.5f + f * (2.0f - 1.5f * f));
    const FfxFloat32x2 w3 = f * f * (-0.5f + 0.5f * f);
    const FfxFloat32x2 w12 = w1 + w2;
    const FfxFloat32x2 fTexel = 1.0f / fSize;
    const FfxFloat32x2 uv0 = (fCenter - 1.0f) * fTexel;
    const FfxFloat32x2 uv3 = (fCenter + 2.0f) * fTexel;
    const FfxFloat32x2 uv12 = (fCenter + w2 / w12) * fTexel;

    FfxFloat32x4 fColor = SampleHistory(FfxFloat32x2(uv12.x, uv0.y)) * (w12.x * w0.y);
    fColor += SampleHistory(FfxFloat32x2(uv0.x, uv12.y)) * (w0.x * w12.y);
    fColor += SampleHistory(uv12) * (w12.x * w12.y);
    fColor += SampleHistory(FfxFloat32x2(uv3.x, uv12.y)) * (w3.x * w12.y);
    fColor += SampleHistory(FfxFloat32x2(uv12.x, uv3.y)) * (w12.x * w3.y);
    const FfxFloat32 fWeight = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return ffxMax(fColor / fWeight, FfxFloat32x4(0.0f, 0.0f, 0.0f, 0.0f));
}

FfxFloat32x2 GetMotionVector(FfxInt32x2 iPxHrPos, FfxFloat32x2 fHrUv)
{
#if FFX_FSR3UPSCALER_OPTION_LOW_RESOLUTION_MOTION_VECTORS
    const FfxFloat32x2 fDilatedMotionVector = LoadDilatedMotionVector(FFX_MIN16_I2(fHrUv * RenderSize()));
#else
    const FfxFloat32x2 fDilatedMotionVector = LoadInputMotionVector(iPxHrPos);
#endif

    return fDilatedMotionVector;
}

void ComputeReprojectedUVs(FFX_PARAMETER_INOUT AccumulationPassCommonParams params)
{
    params.fReprojectedHrUv = params.fHrUv + params.fMotionVector;

    params.bIsExistingSample = IsUvInside(params.fReprojectedHrUv);
}

void ReprojectHistoryColor(const AccumulationPassCommonParams params, FFX_PARAMETER_INOUT AccumulationPassData data)

{
#if FFX_HALF && FFX_FSR3UPSCALER_OPTION_REPROJECT_SAMPLERS_USE_DATA_HALF
    const FfxFloat32x4 fReprojectedHistory = FfxFloat32x4(HistorySample16(params.fReprojectedHrUv, UpscaleSize()));
#else
    const FfxFloat32x4 fReprojectedHistory = HistorySampleCatmullRom(params.fReprojectedHrUv, PreviousFrameUpscaleSize());
#endif

    data.fHistoryColor = fReprojectedHistory.rgb;
    data.fHistoryColor *= DeltaPreExposure();
    data.fHistoryColor *= Exposure();

    data.fHistoryColor = RGBToYCoCg(data.fHistoryColor);

    data.fLock = fReprojectedHistory.w;
}
