#pragma once

#include "PostProcess/PostProcessTonemap.h"

struct FPostProcessMaterialInputs;

// Only inputs available to the desktop ReplacingTonemapper extension.
FScreenPassTexture AddTonemapperSwithcerPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FPostProcessMaterialInputs& Inputs,
	const FTonemapperOutputDeviceParameters& OutputDevice,
	FRDGTextureRef ColorGradingTexture);
