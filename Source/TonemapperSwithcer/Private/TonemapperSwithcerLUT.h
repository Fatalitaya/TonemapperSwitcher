#pragma once

#include "PostProcess/PostProcessTonemap.h"
#include "TonemapperSwitcherSettings.h"

namespace TSOpenDRT
{
	// GPU layout produced by Tools/PackOpenDRT.py.
	inline constexpr uint32 ShaperIntervals = 4096;
	inline constexpr uint32 Edge = 48;
	inline constexpr int32 PresetCount = 3;
	inline constexpr uint32 WordCount = ShaperIntervals + 1 + 2 * PresetCount * Edge * Edge * Edge;
}

FRDGTextureRef BuildTonemapperSwithcerLUT(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	ETSTonemapMode Mode,
	const FTonemapperOutputDeviceParameters& OutputDevice,
	FRDGBufferRef OpenDRTData);
