// Copyright Epic Games, Inc. All Rights Reserved.

// Desktop bindings for the engine's PostProcessTonemap.usf (UE 5.9).

#include "TonemapperSwithcerPass.h"
#include "TonemapperSwithcerPlatform.h"
#include "SceneRendering.h"
#include "Engine/Texture.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "Rendering/Texture2DResource.h"
#include "RenderGraphUtils.h"
#include "SceneTextureParameters.h"
#include "SceneViewState.h"
#include "SystemTextures.h"

// ScreenPass.cpp does not export its viewport-to-viewport helper.
static FScreenTransform TSChangeTextureUVCoordinateFromTo(const FScreenPassTextureViewport& Src, const FScreenPassTextureViewport& Dest)
{
	return FScreenTransform::ChangeTextureBasisFromTo(Src, FScreenTransform::ETextureBasis::TextureUV, FScreenTransform::ETextureBasis::ViewportUV)
		* FScreenTransform::ChangeTextureBasisFromTo(Dest, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
}

namespace TSDesktop
{
constexpr int32 TileSize = 8;

// Only dimensions reachable from the desktop replacement callback.
class FSharpen : SHADER_PERMUTATION_BOOL("USE_SHARPEN");
class FFilmGrain : SHADER_PERMUTATION_BOOL("USE_FILM_GRAIN");
class FAdvancedVignette : SHADER_PERMUTATION_BOOL("USE_ADVANCED_VIGNETTE");
class FVignetteTexture : SHADER_PERMUTATION_BOOL("USE_VIGNETTE_TEXTURE");
class FColorFringe : SHADER_PERMUTATION_BOOL("USE_COLOR_FRINGE");
using FDomain = TShaderPermutationDomain<FSharpen, FFilmGrain, FAdvancedVignette, FVignetteTexture, FColorFringe>;

static float GetSharpenSetting(const FPostProcessSettings& Settings)
{
	static const auto* CVarSharpen = IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.Tonemapper.Sharpen"));
	const float Override = CVarSharpen->GetValueOnRenderThread();
	return FMath::Clamp(Override >= 0.0f ? Override : Settings.Sharpen, 0.0f, 10.0f);
}

static FDomain Remap(FDomain Permutation, ERHIFeatureLevel::Type FeatureLevel)
{
	// Match the engine's combined slow path for film grain and textured vignettes.
	if (Permutation.Get<FFilmGrain>() || Permutation.Get<FVignetteTexture>())
	{
		Permutation.Set<FFilmGrain>(true);
		Permutation.Set<FVignetteTexture>(FeatureLevel > ERHIFeatureLevel::SM5);
		Permutation.Set<FAdvancedVignette>(true);
		Permutation.Set<FSharpen>(true);
		Permutation.Set<FColorFringe>(true);
	}
	return Permutation;
}

static bool ShouldCompile(const FGlobalShaderPermutationParameters& Parameters)
{
	const FDomain Permutation(Parameters.PermutationId);
	return SupportsTonemapperSwithcer(Parameters.Platform)
		&& Remap(Permutation, GetMaxSupportedFeatureLevel(Parameters.Platform)) == Permutation;
}

static FDomain SelectPermutation(const FViewInfo& View, float Sharpen)
{
	const FPostProcessSettings& Settings = View.FinalPostProcessSettings;
	FDomain Permutation;
	Permutation.Set<FSharpen>(Sharpen > 0.0f);
	Permutation.Set<FFilmGrain>(Settings.FilmGrainIntensity > 0.0f && View.FilmGrainTexture != nullptr);
	Permutation.Set<FAdvancedVignette>(Settings.VignetteType != EVignetteType::CosineFourthLaw);
	Permutation.Set<FVignetteTexture>(Settings.VignetteType == EVignetteType::Texture);
	Permutation.Set<FColorFringe>(Settings.SceneFringeIntensity > 0.01f);
	return Remap(Permutation, View.GetFeatureLevel());
}
} // namespace TSDesktop

BEGIN_SHADER_PARAMETER_STRUCT(FTSFilmGrainParameters, )
	SHADER_PARAMETER(FVector3f, GrainRandomFull)
	SHADER_PARAMETER(float, FilmGrainIntensityShadows)
	SHADER_PARAMETER(float, FilmGrainIntensityMidtones)
	SHADER_PARAMETER(float, FilmGrainIntensityHighlights)
	SHADER_PARAMETER(float, FilmGrainShadowsMax)
	SHADER_PARAMETER(float, FilmGrainHighlightsMin)
	SHADER_PARAMETER(float, FilmGrainHighlightsMax)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FilmGrainTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, FilmGrainSampler)
	SHADER_PARAMETER(FScreenTransform, ScreenPosToFilmGrainTextureUV)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, FilmGrainTextureConstants)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FTSTonemapParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
	SHADER_PARAMETER_STRUCT_INCLUDE(FTSFilmGrainParameters, FilmGrain)
	SHADER_PARAMETER_STRUCT_INCLUDE(FTonemapperOutputDeviceParameters, OutputDevice)
	SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Color)
	SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Output)
	SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, ColorTexture)

	// Bloom texture
	SHADER_PARAMETER(FScreenTransform, ColorToBloom)
	SHADER_PARAMETER(FVector2f, BloomUVViewportBilinearMin)
	SHADER_PARAMETER(FVector2f, BloomUVViewportBilinearMax)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BloomTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, BloomSampler)

	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, EyeAdaptationBuffer)
	SHADER_PARAMETER_RDG_TEXTURE(Texture3D, ColorGradingLUT)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BloomDirtMaskTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, ColorSampler)
	SHADER_PARAMETER_SAMPLER(SamplerState, ColorGradingLUTSampler)
	SHADER_PARAMETER_SAMPLER(SamplerState, BloomDirtMaskSampler)
	SHADER_PARAMETER(FVector4f, ColorScale0)
	SHADER_PARAMETER(FVector4f, BloomDirtMaskTint)
	SHADER_PARAMETER(FVector4f, ChromaticAberrationParams)
	SHADER_PARAMETER(FVector4f, LensPrincipalPointOffsetScale)
	SHADER_PARAMETER(FVector4f, LensPrincipalPointOffsetScaleInverse)
	SHADER_PARAMETER(uint32, Flags)
	SHADER_PARAMETER(float, SharpenDiv6)
	SHADER_PARAMETER(float, LUTMax)
	SHADER_PARAMETER(float, LUTScale)
	SHADER_PARAMETER(float, LUTOffset)
	SHADER_PARAMETER(float, BackbufferQuantizationDithering)

	SHADER_PARAMETER(FVector4f, VignetteParams0)
	SHADER_PARAMETER(FVector4f, VignetteParams1)
	SHADER_PARAMETER(float, VignetteParams2)
	SHADER_PARAMETER(uint32, VignetteType)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, VignetteTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, VignetteTextureSampler)
END_SHADER_PARAMETER_STRUCT()

class FTSFilmGrainReduceCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FTSFilmGrainReduceCS);
	SHADER_USE_PARAMETER_STRUCT(FTSFilmGrainReduceCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FIntPoint, FilmGrainTextureSize)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FilmGrainTexture)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, Output)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return SupportsTonemapperSwithcer(Parameters.Platform);
	}
};

class FTSFilmGrainPackConstantsCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FTSFilmGrainPackConstantsCS);
	SHADER_USE_PARAMETER_STRUCT(FTSFilmGrainPackConstantsCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FIntPoint, OriginalFilmGrainTextureSize)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ReducedFilmGrainTexture)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, FilmGrainConstantsOutput)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return SupportsTonemapperSwithcer(Parameters.Platform);
	}
};

enum class ETonemapperFlags : uint32
{
	AlphaChannel = 1 << 0
};

static void ModifyTonemapCompilationEnvironment(FShaderCompilerEnvironment& OutEnvironment)
{
	// PostProcessTonemap.usf uses the LUT for every supported output device.
	// Local exposure, FFT bloom and luminance history are not part of the extension API.
	OutEnvironment.SetDefine(TEXT("USE_GAMMA_ONLY"), 0);
	OutEnvironment.SetDefine(TEXT("LOCAL_EXPOSURE_MODE"), 0);
	OutEnvironment.SetDefine(TEXT("METAL_MSAA_HDR_DECODE"), 0);
	OutEnvironment.SetDefine(TEXT("OUTPUT_LUMINANCE"), 0);
	OutEnvironment.SetDefine(TEXT("OUTPUT_DEVICE_SRGB"), 0);
	OutEnvironment.SetDefine(TEXT("SUPPORTS_SCENE_COLOR_APPLY_PARAMETERS"), 0);
	OutEnvironment.SetDefine(TEXT("SUPPORTS_FILM_GRAIN"), 1);
	OutEnvironment.SetDefine(TEXT("FLAG_ALPHA_CHANNEL"), static_cast<uint32>(ETonemapperFlags::AlphaChannel));
}

class FTSTonemapVS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FTSTonemapVS);

	// FDrawRectangleParameters is filled by DrawScreenPass.
	SHADER_USE_PARAMETER_STRUCT_WITH_LEGACY_BASE(FTSTonemapVS, FGlobalShader);

	using FParameters = FTSTonemapParameters;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return SupportsTonemapperSwithcer(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		ModifyTonemapCompilationEnvironment(OutEnvironment);
	}
};

class FTSTonemapPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FTSTonemapPS);
	SHADER_USE_PARAMETER_STRUCT(FTSTonemapPS, FGlobalShader);

	using FPermutationDomain = TSDesktop::FDomain;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FTSTonemapParameters, Tonemap)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return TSDesktop::ShouldCompile(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		ModifyTonemapCompilationEnvironment(OutEnvironment);
	}
};

class FTSTonemapCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FTSTonemapCS);
	SHADER_USE_PARAMETER_STRUCT(FTSTonemapCS, FGlobalShader);

	using FPermutationDomain = TSDesktop::FDomain;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FTSTonemapParameters, Tonemap)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D, RWOutputTexture)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return TSDesktop::ShouldCompile(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEX"), TSDesktop::TileSize);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEY"), TSDesktop::TileSize);

		ModifyTonemapCompilationEnvironment(OutEnvironment);
	}
};

IMPLEMENT_GLOBAL_SHADER(FTSFilmGrainReduceCS,        "/Engine/Private/PostProcessing/FilmGrainReduce.usf", "MainCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTSFilmGrainPackConstantsCS, "/Engine/Private/PostProcessing/FilmGrainPackConstants.usf", "MainCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTSTonemapVS, "/Engine/Private/PostProcessTonemap.usf", "MainVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FTSTonemapPS, "/Engine/Private/PostProcessTonemap.usf", "MainPS", SF_Pixel);
IMPLEMENT_GLOBAL_SHADER(FTSTonemapCS, "/Engine/Private/PostProcessTonemap.usf", "MainCS", SF_Compute);

static FRDGBufferRef BuildFilmGrainConstants(FRDGBuilder& GraphBuilder, const FViewInfo& View, FRDGTextureRef FilmGrainTexture)
{
	RDG_EVENT_SCOPE(GraphBuilder, "FilmGrain BuildTextureConstants");

	FRDGTextureRef ReducedFilmGrainTexture = FilmGrainTexture;

	while (ReducedFilmGrainTexture->Desc.Extent.X > 1 || ReducedFilmGrainTexture->Desc.Extent.Y > 1)
	{
		FRDGTextureRef NewReducedFilmGrainTexture;
		{
			FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(
				FIntPoint::DivideAndRoundUp(ReducedFilmGrainTexture->Desc.Extent, 8),
				PF_A32B32G32R32F,
				FClearValueBinding::None,
				TexCreate_ShaderResource | TexCreate_UAV);

			NewReducedFilmGrainTexture = GraphBuilder.CreateTexture(Desc, TEXT("FilmGrain.Reduce"));
		}

		FTSFilmGrainReduceCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FTSFilmGrainReduceCS::FParameters>();
		PassParameters->FilmGrainTextureSize = ReducedFilmGrainTexture->Desc.Extent;
		PassParameters->FilmGrainTexture = ReducedFilmGrainTexture;
		PassParameters->Output = GraphBuilder.CreateUAV(NewReducedFilmGrainTexture);

		TShaderMapRef<FTSFilmGrainReduceCS> ComputeShader(View.ShaderMap);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("FilmGrain Reduce %dx%d -> %dx%d",
				ReducedFilmGrainTexture->Desc.Extent.X, ReducedFilmGrainTexture->Desc.Extent.Y,
				NewReducedFilmGrainTexture->Desc.Extent.X, NewReducedFilmGrainTexture->Desc.Extent.Y),
			ComputeShader,
			PassParameters,
			FIntVector(NewReducedFilmGrainTexture->Desc.Extent.X, NewReducedFilmGrainTexture->Desc.Extent.Y, 1));

		ReducedFilmGrainTexture = NewReducedFilmGrainTexture;
	}

	FRDGBufferRef FilmGrainConstantsBuffer;
	{
		FilmGrainConstantsBuffer = GraphBuilder.CreateBuffer(
			FRDGBufferDesc::CreateStructuredDesc(sizeof(FLinearColor), /* NumElements = */ 1),
			TEXT("FilmGrain.TextureConstants"));

		FTSFilmGrainPackConstantsCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FTSFilmGrainPackConstantsCS::FParameters>();
		PassParameters->OriginalFilmGrainTextureSize = FilmGrainTexture->Desc.Extent;
		PassParameters->ReducedFilmGrainTexture = ReducedFilmGrainTexture;
		PassParameters->FilmGrainConstantsOutput = GraphBuilder.CreateUAV(FilmGrainConstantsBuffer);

		TShaderMapRef<FTSFilmGrainPackConstantsCS> ComputeShader(View.ShaderMap);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("FilmGrain PackConstants"),
			ComputeShader,
			PassParameters,
			FIntVector(1, 1, 1));
	}

	return FilmGrainConstantsBuffer;
}

static bool ShouldWriteAlphaChannel(const FViewInfo& View, bool bPropagateAlpha, EPixelFormat Format)
{
	return bPropagateAlpha || View.AntiAliasingMethod == AAM_FXAA || View.AntiAliasingMethod == AAM_SMAA
		|| IStereoRendering::IsStereoEyeView(View) || Format == PF_R9G9B9EXP5 || Format == PF_A2B10G10R10;
}

static FScreenPassRenderTarget GetTonemapOutput(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	const FScreenPassTextureSlice& SceneColor, bool bPropagateAlpha, uint32 OutputDevice)
{
	const FScreenPassTextureViewport Viewport(SceneColor);
	const FRenderTarget* RenderTarget = View.Family->RenderTarget;
	EPixelFormat Format = PF_A2B10G10R10;
	const bool bScRGB = OutputDevice == static_cast<uint32>(EDisplayOutputFormat::HDR_ACES_1000nit_ScRGB)
		|| OutputDevice == static_cast<uint32>(EDisplayOutputFormat::HDR_ACES_2000nit_ScRGB);
	if (bScRGB || (bPropagateAlpha && IsHDR(SceneColor.TextureSRV->Desc.Texture->Desc.Format)))
	{
		Format = PF_FloatRGBA;
	}
	else if (RenderTarget->GetRenderTargetTexture())
	{
		Format = RenderTarget->GetRenderTargetTexture()->GetFormat();
	}
	else if (bPropagateAlpha)
	{
		Format = PF_FloatRGBA;
	}

	const ETextureCreateFlags Flags = TexCreate_ShaderResource | TexCreate_RenderTargetable | (View.bUseComputePasses ? TexCreate_UAV : TexCreate_None);
	const auto Desc = FRDGTextureDesc::Create2D(Viewport.Extent, Format, FClearValueBinding::Transparent, Flags);
	return FScreenPassRenderTarget(GraphBuilder.CreateTexture(Desc, TEXT("TonemapperSwithcer.Output")),
		SceneColor.ViewRect, View.GetOverwriteLoadAction());
}

static FRDGBufferRef GetExposureBuffer(FRDGBuilder& GraphBuilder, const FSceneView& View)
{
	if (View.Family->EngineShowFlags.EyeAdaptation)
	{
		// Includes UE's neutral buffer for views without eye adaptation history.
		return GetEyeAdaptationBuffer(GraphBuilder, View);
	}

	// The desktop pass bypasses eye adaptation when the show flag is off.
	// A fixed EV100 still takes precedence in the editor.
	const auto& Settings = View.Family->ExposureSettings;
	if (!Settings.bFixed)
	{
		return GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(FVector4f), FVector4f::One());
	}

	static const auto* Extended = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange"));
	static const auto* Lens = IConsoleManager::Get().FindConsoleVariable(TEXT("r.EyeAdaptation.LensAttenuation"));
	const float LuminanceMax = Extended->GetBool() ? 0.78f / FMath::Max(Lens->GetFloat(), 0.01f) : 1.0f;
	const float Exposure = 1.0f / FMath::Max(0.0001f / 0.18f, LuminanceMax * FMath::Exp2(Settings.FixedEV100));
	const FVector4f Data(Exposure, 0, 0, Exposure);
	return CreateStructuredBuffer(GraphBuilder, TEXT("TonemapperSwithcer.FixedExposure"), sizeof(Data), 1, &Data, sizeof(Data));
}

static void SetFilmGrainParameters(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	const FScreenPassTextureViewport& OutputViewport, FTSFilmGrainParameters& FilmGrain)
{
	static const auto* CVarFilmGrainSequenceLength = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.FilmGrain.SequenceLength"));
	static const auto* CVarFilmGrainCacheTextureConstants = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.FilmGrain.CacheTextureConstants"));

	const uint8 FrameIndex = View.ViewState ? View.ViewState->GetOutputFrameIndex(8) : 0;
	GrainRandomFromFrame(&FilmGrain.GrainRandomFull, FrameIndex);

	if (View.FilmGrainTexture)
	{
		FRHITexture* FilmGrainTextureRHI = View.FilmGrainTexture->GetTexture2DRHI();
		FRDGTextureRef FilmGrainTexture = RegisterExternalTexture(GraphBuilder, FilmGrainTextureRHI, TEXT("FilmGrain.OriginalTexture"));

		FRDGBufferRef FilmGrainConstantsBuffer;
		if (View.ViewState && View.ViewState->FilmGrainCache.TextureRHI == FilmGrainTextureRHI
			&& View.ViewState->FilmGrainCache.ConstantsBuffer && CVarFilmGrainCacheTextureConstants->GetValueOnRenderThread() != 0)
		{
			FilmGrainConstantsBuffer = GraphBuilder.RegisterExternalBuffer(View.ViewState->FilmGrainCache.ConstantsBuffer, TEXT("FilmGrain.TextureConstants"));
		}
		else
		{
			FilmGrainConstantsBuffer = BuildFilmGrainConstants(GraphBuilder, View, FilmGrainTexture);

			if (View.ViewState)
			{
				View.ViewState->FilmGrainCache.TextureRHI = FilmGrainTextureRHI;
				GraphBuilder.QueueBufferExtraction(FilmGrainConstantsBuffer, &View.ViewState->FilmGrainCache.ConstantsBuffer);
			}
		}

		FilmGrain.FilmGrainIntensityShadows    = View.FinalPostProcessSettings.FilmGrainIntensity * View.FinalPostProcessSettings.FilmGrainIntensityShadows;
		FilmGrain.FilmGrainIntensityMidtones   = View.FinalPostProcessSettings.FilmGrainIntensity * View.FinalPostProcessSettings.FilmGrainIntensityMidtones;
		FilmGrain.FilmGrainIntensityHighlights = View.FinalPostProcessSettings.FilmGrainIntensity * View.FinalPostProcessSettings.FilmGrainIntensityHighlights;
		FilmGrain.FilmGrainShadowsMax = View.FinalPostProcessSettings.FilmGrainShadowsMax;
		FilmGrain.FilmGrainHighlightsMin = View.FinalPostProcessSettings.FilmGrainHighlightsMin;
		FilmGrain.FilmGrainHighlightsMax = View.FinalPostProcessSettings.FilmGrainHighlightsMax;

		FilmGrain.FilmGrainTexture = FilmGrainTexture;
		FilmGrain.FilmGrainSampler = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Wrap>::GetRHI();

		// Grain should be temporally stable when accumulating multiple samples per output frame, so we use OutputFrameIndex instead of FrameIndex.
		const int32 RandomSequenceLength = FMath::Max(1, CVarFilmGrainSequenceLength->GetValueOnRenderThread());
		const int32 RandomSequenceIndex = (View.ViewState ? View.ViewState->GetOutputFrameIndex() : 0) % RandomSequenceLength;

		FVector2f RandomGrainTextureUVOffset;
		RandomGrainTextureUVOffset.X = Halton(RandomSequenceIndex + 1, 2);
		RandomGrainTextureUVOffset.Y = Halton(RandomSequenceIndex + 1, 3);

		FVector2f TextureSize(View.FilmGrainTexture->GetSizeX(), View.FilmGrainTexture->GetSizeY());
		FVector2f OutputSizeF(1920.0f, 1920.0f * float(OutputViewport.Rect.Height()) / float(OutputViewport.Rect.Width()));

		FVector2f FilmGrainScale
		{
			FMath::Max(View.FinalPostProcessSettings.FilmGrainScale.X, 0.001f),
			FMath::Max(View.FinalPostProcessSettings.FilmGrainScale.Y, 0.001f)
		};
		FilmGrain.ScreenPosToFilmGrainTextureUV =
			FScreenTransform::ScreenPosToViewportUV *
			((OutputSizeF / TextureSize) * (FVector2f(1.0f, 1.0f) / FilmGrainScale)) + RandomGrainTextureUVOffset;

		FilmGrain.FilmGrainTextureConstants = GraphBuilder.CreateSRV(FilmGrainConstantsBuffer);
	}
	else
	{
		// Release the film grain cache
		if (View.ViewState)
		{
			View.ViewState->FilmGrainCache.SafeRelease();
		}

		FilmGrain.FilmGrainIntensityShadows = 0.0f;
		FilmGrain.FilmGrainIntensityMidtones = 0.0f;
		FilmGrain.FilmGrainIntensityHighlights = 0.0f;
		FilmGrain.FilmGrainShadowsMax = 0.09f;
		FilmGrain.FilmGrainHighlightsMin = 0.5f;
		FilmGrain.FilmGrainHighlightsMax = 1.0f;
		FilmGrain.FilmGrainTexture = GSystemTextures.GetWhiteDummy(GraphBuilder);
		FilmGrain.FilmGrainSampler = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Wrap>::GetRHI();
		FilmGrain.ScreenPosToFilmGrainTextureUV = FScreenTransform::ScreenPosToViewportUV;

		FilmGrain.FilmGrainTextureConstants = GraphBuilder.CreateSRV(
			GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(FVector4f), FVector4f(FLinearColor::White)));
	}
}

static float GetBackbufferDither(const FSceneViewFamily& Family, uint32 OutputDevice)
{
	if (OutputDevice == static_cast<uint32>(EDisplayOutputFormat::HDR_ACES_1000nit_ScRGB)
		|| OutputDevice == static_cast<uint32>(EDisplayOutputFormat::HDR_ACES_2000nit_ScRGB))
	{
		return 0.0f; // Floating point scRGB does not need fixed-point quantization noise.
	}
	static const auto* CVarDepth = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.BackbufferQuantizationDitheringOverride"));
	const int32 Bits = CVarDepth->GetValueOnRenderThread();
	if (Bits > 0)
	{
		return 1.0f / (FMath::Exp2(static_cast<float>(Bits)) - 1.0f);
	}
	if (Family.RenderTarget->GetRenderTargetTexture())
	{
		const EPixelFormat Format = Family.RenderTarget->GetRenderTargetTexture()->GetFormat();
		if (Format == PF_B8G8R8A8 || Format == PF_R8G8B8A8)
		{
			return 1.0f / 255.0f;
		}
	}
	return 1.0f / 1023.0f;
}

FScreenPassTexture AddTonemapperSwithcerPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FPostProcessMaterialInputs& Inputs,
	const FTonemapperOutputDeviceParameters& OutputDevice,
	FRDGTextureRef ColorGradingTexture)
{
	const FScreenPassTextureSlice SceneColor = Inputs.GetInput(EPostProcessMaterialInput::SceneColor);
	const FScreenPassTextureSlice BloomSlice = Inputs.GetInput(EPostProcessMaterialInput::CombinedBloom);
	const FScreenPassTexture Bloom = BloomSlice.IsValid() ? FScreenPassTexture::CopyFromSlice(GraphBuilder, BloomSlice) : FScreenPassTexture();
	const FPostProcessSettings& PostProcessSettings = View.FinalPostProcessSettings;
	static const IConsoleVariable* CVarPropagateAlpha = IConsoleManager::Get().FindConsoleVariable(TEXT("r.PostProcessing.PropagateAlpha"));
	const bool bPropagateAlpha = CVarPropagateAlpha->GetBool();
	FScreenPassRenderTarget Output = Inputs.OverrideOutput;
	if (!Output.IsValid())
	{
		Output = GetTonemapOutput(GraphBuilder, View, SceneColor, bPropagateAlpha, OutputDevice.OutputDevice);
	}
	const bool bShouldWriteAlphaChannel = ShouldWriteAlphaChannel(View, bPropagateAlpha, Output.Texture->Desc.Format);
	if (!bShouldWriteAlphaChannel && Output.LoadAction == ERenderTargetLoadAction::ENoAction
		&& EnumHasAnyFlags(GetPixelFormatValidChannels(Output.Texture->Desc.Format), EPixelFormatChannelFlags::A))
	{
		Output.LoadAction = ERenderTargetLoadAction::EClear;
	}

	const FScreenPassTextureViewport SceneColorViewport(SceneColor);
	const FScreenPassTextureViewport OutputViewport(Output);
	FRHISamplerState* BilinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	const float Sharpen = TSDesktop::GetSharpenSetting(PostProcessSettings);
	const TSDesktop::FDomain DesktopPermutationVector = TSDesktop::SelectPermutation(View, Sharpen);

	FVector4f ChromaticAberrationParams;

	{
		// for scene color fringe
		// from percent to fraction
		float Offset = 0.0f;
		float StartOffset = 0.0f;
		float Multiplier = 1.0f;

		if (PostProcessSettings.ChromaticAberrationStartOffset < 1.0f - KINDA_SMALL_NUMBER)
		{
			Offset = PostProcessSettings.SceneFringeIntensity * 0.01f;
			StartOffset = PostProcessSettings.ChromaticAberrationStartOffset;
			Multiplier = 1.0f / (1.0f - StartOffset);
		}

		// Wavelength of primaries in nm
		const float PrimaryR = 611.3f;
		const float PrimaryG = 549.1f;
		const float PrimaryB = 464.3f;

		// Simple lens chromatic aberration is roughly linear in wavelength
		float ScaleR = 0.007f * (PrimaryR - PrimaryB);
		float ScaleG = 0.007f * (PrimaryG - PrimaryB);
		ChromaticAberrationParams = FVector4f(Offset * ScaleR * Multiplier, Offset * ScaleG * Multiplier, StartOffset, 0.f);
	}

	FTSTonemapParameters CommonParameters{};
	CommonParameters.View.View = View.ViewUniformBuffer;
	CommonParameters.View.InstancedView = View.GetInstancedViewUniformBuffer();
	SetFilmGrainParameters(GraphBuilder, View, OutputViewport, CommonParameters.FilmGrain);
	CommonParameters.OutputDevice = OutputDevice;
	CommonParameters.Color = GetScreenPassTextureViewportParameters(SceneColorViewport);
	CommonParameters.Output = GetScreenPassTextureViewportParameters(OutputViewport);
	CommonParameters.ColorTexture = SceneColor.TextureSRV;
	CommonParameters.EyeAdaptationBuffer = GraphBuilder.CreateSRV(GetExposureBuffer(GraphBuilder, View));
	CommonParameters.ColorGradingLUT = ColorGradingTexture;
	CommonParameters.ColorSampler = BilinearClampSampler;
	CommonParameters.ColorGradingLUTSampler = BilinearClampSampler;
	CommonParameters.ColorScale0 = PostProcessSettings.SceneColorTint;
	CommonParameters.ChromaticAberrationParams = ChromaticAberrationParams;
	CommonParameters.Flags = bPropagateAlpha ? static_cast<uint32>(ETonemapperFlags::AlphaChannel) : 0;
	CommonParameters.SharpenDiv6 = Sharpen / 6.0f;

	CommonParameters.VignetteType = (uint32)PostProcessSettings.VignetteType;
	CommonParameters.VignetteParams0 = FVector4f(PostProcessSettings.VignetteIntensity, PostProcessSettings.VignetteColor.R, PostProcessSettings.VignetteColor.G, PostProcessSettings.VignetteColor.B);
	CommonParameters.VignetteParams1 = FVector4f(
		PostProcessSettings.VignetteCenter.X,
		PostProcessSettings.VignetteCenter.Y,
		1.0f / FMath::Max(0.001, PostProcessSettings.VignetteSize.X),
		1.0f / FMath::Max(0.001, PostProcessSettings.VignetteSize.Y));
	CommonParameters.VignetteParams2 = PostProcessSettings.VignetteSoftness;
	CommonParameters.VignetteTexture = GSystemTextures.GetWhiteDummy(GraphBuilder);
	CommonParameters.VignetteTextureSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
	if (PostProcessSettings.VignetteType == EVignetteType::Texture && PostProcessSettings.VignetteTexture)
	{
		FTextureResource* VignetteTextureResource = PostProcessSettings.VignetteTexture->GetResource();

		if (VignetteTextureResource && VignetteTextureResource->TextureRHI)
		{
			FRDGTextureRef VignetteTextureRDG = RegisterExternalTexture(GraphBuilder, VignetteTextureResource->TextureRHI, TEXT("VignetteTexture"));
			CommonParameters.VignetteTexture = VignetteTextureRDG;
		}
	}

	CommonParameters.BackbufferQuantizationDithering = GetBackbufferDither(*View.Family, OutputDevice.OutputDevice);
	const float LUTSize = static_cast<float>(ColorGradingTexture->Desc.Extent.Y);
	CommonParameters.LUTMax = 1.0f;
	CommonParameters.LUTScale = (LUTSize - 1.0f) / LUTSize;
	CommonParameters.LUTOffset = 0.5f / LUTSize;
	CommonParameters.LensPrincipalPointOffsetScale = View.LensPrincipalPointOffsetScale;

	// Bloom parameters
	{
		const bool bUseBloom = Bloom.Texture != nullptr;

		if (bUseBloom)
		{
			const FScreenPassTextureViewport BloomViewport(Bloom);
			CommonParameters.ColorToBloom = TSChangeTextureUVCoordinateFromTo(SceneColorViewport, BloomViewport);
			CommonParameters.BloomUVViewportBilinearMin = GetScreenPassTextureViewportParameters(BloomViewport).UVViewportBilinearMin;
			CommonParameters.BloomUVViewportBilinearMax = GetScreenPassTextureViewportParameters(BloomViewport).UVViewportBilinearMax;
			CommonParameters.BloomTexture = Bloom.Texture;
			CommonParameters.BloomSampler = BilinearClampSampler;
		}
		else
		{
			CommonParameters.ColorToBloom = FScreenTransform::Identity;
			CommonParameters.BloomUVViewportBilinearMin = FVector2f::ZeroVector;
			CommonParameters.BloomUVViewportBilinearMax = FVector2f::UnitVector;
			CommonParameters.BloomTexture = GSystemTextures.GetBlackDummy(GraphBuilder);
			CommonParameters.BloomSampler = BilinearClampSampler;
		}

		FTextureResource* Dirt = bUseBloom && PostProcessSettings.BloomDirtMask
			? PostProcessSettings.BloomDirtMask->GetResource() : nullptr;
		if (Dirt && Dirt->TextureRHI && PostProcessSettings.BloomDirtMaskIntensity > 0.0f && PostProcessSettings.BloomIntensity > 0.0f)
		{
			CommonParameters.BloomDirtMaskTint = PostProcessSettings.BloomDirtMaskTint * PostProcessSettings.BloomDirtMaskIntensity / PostProcessSettings.BloomIntensity;
			CommonParameters.BloomDirtMaskTexture = RegisterExternalTexture(GraphBuilder, Dirt->TextureRHI, TEXT("BloomDirtMask"));
		}
		else
		{
			CommonParameters.BloomDirtMaskTint = FLinearColor::Black;
			CommonParameters.BloomDirtMaskTexture = GSystemTextures.GetBlackDummy(GraphBuilder);
		}
		CommonParameters.BloomDirtMaskSampler = BilinearClampSampler;
	}

	CommonParameters.LensPrincipalPointOffsetScaleInverse.X = -View.LensPrincipalPointOffsetScale.X / View.LensPrincipalPointOffsetScale.Z;
	CommonParameters.LensPrincipalPointOffsetScaleInverse.Y = -View.LensPrincipalPointOffsetScale.Y / View.LensPrincipalPointOffsetScale.W;
	CommonParameters.LensPrincipalPointOffsetScaleInverse.Z = 1.0f / View.LensPrincipalPointOffsetScale.Z;
	CommonParameters.LensPrincipalPointOffsetScaleInverse.W = 1.0f / View.LensPrincipalPointOffsetScale.W;

	// The final target can be supplied by a later pass and may not support UAVs.
	if (View.bUseComputePasses && EnumHasAnyFlags(Output.Texture->Desc.Flags, TexCreate_UAV))
	{
		FTSTonemapCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FTSTonemapCS::FParameters>();
		PassParameters->Tonemap = CommonParameters;
		PassParameters->RWOutputTexture = GraphBuilder.CreateUAV(Output.Texture);
		TShaderMapRef<FTSTonemapCS> ComputeShader(View.ShaderMap, DesktopPermutationVector);
		FComputeShaderUtils::AddPass(GraphBuilder,
			RDG_EVENT_NAME("TonemapperSwithcer.CS %dx%d", OutputViewport.Rect.Width(), OutputViewport.Rect.Height()),
			ComputeShader, PassParameters,
			FComputeShaderUtils::GetGroupCount(OutputViewport.Rect.Size(), FIntPoint(TSDesktop::TileSize, TSDesktop::TileSize)));
	}
	else
	{
		FTSTonemapPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FTSTonemapPS::FParameters>();
		PassParameters->Tonemap = CommonParameters;
		PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();
		PassParameters->RenderTargets.MultiViewCount = View.GetMultiViewCount();

		TShaderMapRef<FTSTonemapVS> VertexShader(View.ShaderMap);
		TShaderMapRef<FTSTonemapPS> PixelShader(View.ShaderMap, DesktopPermutationVector);

		FRHIBlendState* BlendState = bShouldWriteAlphaChannel ? FScreenPassPipelineState::FDefaultBlendState::GetRHI() : TStaticBlendStateWriteMask<CW_RGB>::GetRHI();

		FRHIDepthStencilState* DepthStencilState = FScreenPassPipelineState::FDefaultDepthStencilState::GetRHI();

		EScreenPassDrawFlags DrawFlags = EScreenPassDrawFlags::AllowHMDHiddenAreaMask;

		AddDrawScreenPass(
			GraphBuilder,
			RDG_EVENT_NAME("TonemapperSwithcer.PS %dx%d", OutputViewport.Rect.Width(), OutputViewport.Rect.Height()),
			View,
			OutputViewport,
			SceneColorViewport,
			FScreenPassPipelineState(VertexShader, PixelShader, BlendState, DepthStencilState),
			PassParameters,
			DrawFlags,
			[VertexShader, PixelShader, PassParameters](FRHICommandList& RHICmdList)
		{
			SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->Tonemap);
			SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *PassParameters);
		});
	}

	return Output;
}
