#pragma once

#include "DataDrivenShaderPlatformInfo.h"
#include "RenderUtils.h"

// Keep shader compilation and ReplacingTonemapper registration in sync.
inline bool SupportsTonemapperSwithcer(EShaderPlatform Platform)
{
	return IsFeatureLevelSupported(Platform, ERHIFeatureLevel::SM5)
		&& !IsMobilePlatform(Platform)
		&& RHIVolumeTextureRenderingSupportGuaranteed(Platform)
		&& !IsWebReducedGlobalShaderPlatform(Platform);
}
