// Adapted from UE 5.9 PostProcessCombineLUTs.cpp and UE5-AgxTonemapper (see NOTICE.md).
#include "TonemapperSwithcerLUT.h"
#include "TonemapperSwithcerPlatform.h"
#include "Engine/Texture.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "RenderGraphUtils.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "TextureResource.h"
#include "UnrealClient.h"

namespace
{
constexpr uint32 TSMaxBlendCount = 5; // Neutral + up to four user LUTs.

TAutoConsoleVariable<float> CVarGTPeak(TEXT("r.TonemapperSwitcher.GT.P"), 1.0f, TEXT("Peak SDR output."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarGTSlope(TEXT("r.TonemapperSwitcher.GT.a"), 1.0f, TEXT("Linear contrast."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarGTStart(TEXT("r.TonemapperSwitcher.GT.m"), 0.22f, TEXT("Linear start."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarGTLength(TEXT("r.TonemapperSwitcher.GT.l"), 0.4f, TEXT("Fraction of headroom used by the linear segment."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarGTCurvature(TEXT("r.TonemapperSwitcher.GT.c"), 1.33f, TEXT("Toe curvature."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarGTBlack(TEXT("r.TonemapperSwitcher.GT.b"), 0.0f, TEXT("Black offset."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<int32> CVarOpenDRTPreset(TEXT("r.TonemapperSwitcher.OpenDRT.Preset"), 0, TEXT("0: Default. 1: Colorful. 2: Umbra."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarLPMMax(TEXT("r.TonemapperSwitcher.LPM.HDRMax"), 64.0f, TEXT("Maximum scene-linear input."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarLPMExposure(TEXT("r.TonemapperSwitcher.LPM.Exposure"), 6.0f, TEXT("Input exposure in stops."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarLPMContrast(TEXT("r.TonemapperSwitcher.LPM.Contrast"), 0.25f, TEXT("Additional contrast, 0 to 1."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarLPMSaturation(TEXT("r.TonemapperSwitcher.LPM.Saturation"), 0.0f, TEXT("Saturation offset, -1 to 1."), ECVF_RenderThreadSafe);

// Specialize LpmSetup for unit shoulder contrast. The curve passes through
// (midIn, midOut) and (hdrMax, 1). HDR anchors gray to the display paper white.
FVector4f GetLPMCurve(float PaperWhiteRatio)
{
	const float MaxIn = FMath::Clamp(CVarLPMMax.GetValueOnRenderThread(), 1.0f, 65504.0f);
	const float Exposure = FMath::Clamp(CVarLPMExposure.GetValueOnRenderThread(), 0.0f, 16.0f);
	const float Contrast = 1.0f + FMath::Clamp(CVarLPMContrast.GetValueOnRenderThread(), 0.0f, 1.0f);
	const float Saturation = FMath::Max(0.01f, Contrast + FMath::Clamp(CVarLPMSaturation.GetValueOnRenderThread(), -1.0f, 1.0f));
	const float MidIn = 0.18f * MaxIn * FMath::Exp2(-Exposure);
	const float MidOut = 0.18f * PaperWhiteRatio;
	const float Peak = FMath::Pow(MaxIn, Contrast);
	const float Mid = FMath::Pow(MidIn, Contrast);
	const float Scale = (Peak - Mid / MidOut) / (Peak - Mid);
	const float Bias = Mid * (1.0f / MidOut - Scale);
	return FVector4f(Scale, Bias, Contrast, Saturation);
}
} // namespace

BEGIN_SHADER_PARAMETER_STRUCT(FTSBuildLUTParameters, )
	SHADER_PARAMETER_STRUCT_REF(FWorkingColorSpaceShaderParameters, WorkingColorSpace)
	SHADER_PARAMETER_TEXTURE_ARRAY(Texture2D, Textures, [TSMaxBlendCount])
	SHADER_PARAMETER_SAMPLER_ARRAY(SamplerState, Samplers, [TSMaxBlendCount])
	SHADER_PARAMETER_SCALAR_ARRAY(float, LUTWeights, [TSMaxBlendCount])
	SHADER_PARAMETER(FVector4f, OverlayColor)
	SHADER_PARAMETER(FVector3f, ColorScale)
	SHADER_PARAMETER(FVector4f, ColorSaturation)
	SHADER_PARAMETER(FVector4f, ColorContrast)
	SHADER_PARAMETER(FVector4f, ColorGamma)
	SHADER_PARAMETER(FVector4f, ColorGain)
	SHADER_PARAMETER(FVector4f, ColorOffset)
	SHADER_PARAMETER(FVector4f, ColorSaturationShadows)
	SHADER_PARAMETER(FVector4f, ColorContrastShadows)
	SHADER_PARAMETER(FVector4f, ColorGammaShadows)
	SHADER_PARAMETER(FVector4f, ColorGainShadows)
	SHADER_PARAMETER(FVector4f, ColorOffsetShadows)
	SHADER_PARAMETER(FVector4f, ColorSaturationMidtones)
	SHADER_PARAMETER(FVector4f, ColorContrastMidtones)
	SHADER_PARAMETER(FVector4f, ColorGammaMidtones)
	SHADER_PARAMETER(FVector4f, ColorGainMidtones)
	SHADER_PARAMETER(FVector4f, ColorOffsetMidtones)
	SHADER_PARAMETER(FVector4f, ColorSaturationHighlights)
	SHADER_PARAMETER(FVector4f, ColorContrastHighlights)
	SHADER_PARAMETER(FVector4f, ColorGammaHighlights)
	SHADER_PARAMETER(FVector4f, ColorGainHighlights)
	SHADER_PARAMETER(FVector4f, ColorOffsetHighlights)
	SHADER_PARAMETER(float, InvLUTSizeMinusOne)
	SHADER_PARAMETER(float, WhiteTemp)
	SHADER_PARAMETER(float, WhiteTint)
	SHADER_PARAMETER(float, ColorCorrectionShadowsMax)
	SHADER_PARAMETER(float, ColorCorrectionHighlightsMin)
	SHADER_PARAMETER(float, ColorCorrectionHighlightsMax)
	SHADER_PARAMETER(float, ExpandGamut)
	SHADER_PARAMETER(uint32, TonemappingSDRInvEOTF)
	SHADER_PARAMETER(uint32, bIsTemperatureWhiteBalance)
	SHADER_PARAMETER(FVector3f, MappingPolynomial)
	SHADER_PARAMETER_STRUCT_INCLUDE(FTonemapperOutputDeviceParameters, Device)
	SHADER_PARAMETER(FVector4f, GTLinear)
	SHADER_PARAMETER(FVector2f, GTToe)
	SHADER_PARAMETER(FVector4f, LPMCurve)
	SHADER_PARAMETER(uint32, OpenDRTPreset)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, OpenDRTData)
	SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float4>, RWOutputTexture)
END_SHADER_PARAMETER_STRUCT()

class FTSBuildLUTCS : public FGlobalShader
{
public:
	static constexpr int32 GroupSize = 4;
	class FBlendCount : SHADER_PERMUTATION_RANGE_INT("TONEMAPPER_LUT_BLEND_COUNT", 1, TSMaxBlendCount);
	class FTransformMode : SHADER_PERMUTATION_ENUM_CLASS("TS_MODE", ETSTonemapMode);
	using FPermutationDomain = TShaderPermutationDomain<FBlendCount, FTransformMode>;

	DECLARE_GLOBAL_SHADER(FTSBuildLUTCS);
	SHADER_USE_PARAMETER_STRUCT(FTSBuildLUTCS, FGlobalShader);
	using FParameters = FTSBuildLUTParameters;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		const ETSTonemapMode Mode = FPermutationDomain(Parameters.PermutationId).Get<FTransformMode>();
		return SupportsTonemapperSwithcer(Parameters.Platform) && TonemapperSwitcher::UsesCustomLUT(Mode);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GroupSize);
		OutEnvironment.SetDefine(TEXT("TS_AGX"), static_cast<int32>(ETSTonemapMode::AgX));
		OutEnvironment.SetDefine(TEXT("TS_GT"), static_cast<int32>(ETSTonemapMode::Uchimura));
		OutEnvironment.SetDefine(TEXT("TS_NEUTRAL"), static_cast<int32>(ETSTonemapMode::PBRNeutral));
		OutEnvironment.SetDefine(TEXT("TS_OPENDRT"), static_cast<int32>(ETSTonemapMode::OpenDRT));
		OutEnvironment.SetDefine(TEXT("TS_LPM"), static_cast<int32>(ETSTonemapMode::LPM));
		OutEnvironment.SetDefine(TEXT("TS_SHAPER_INTERVALS"), TSOpenDRT::ShaperIntervals);
		OutEnvironment.SetDefine(TEXT("TS_CUBE_SIZE"), TSOpenDRT::Edge);
	}
};

IMPLEMENT_GLOBAL_SHADER(FTSBuildLUTCS, "/Plugin/TonemapperSwithcer/Private/TonemapperBuildLUT.usf", "MainCS", SF_Compute);

// Select the strongest distinct, resident contributors. Slot zero represents identity.
static uint32 BindGradingLUTs(FTSBuildLUTParameters& Parameters, const FFinalPostProcessSettings& Settings, bool bEnabled)
{
	const FTexture* Textures[TSMaxBlendCount] = {};
	float Weights[TSMaxBlendCount] = {};
	uint32 Count = 1;
	if (bEnabled)
	{
		for (const auto& Entry : Settings.ContributingLUTs)
		{
			if (!Entry.LUTTexture)
			{
				Weights[0] = Entry.Weight;
				continue;
			}

			const FTexture* Texture = Entry.LUTTexture->GetResource();
			if (!Texture || !Texture->TextureRHI || Entry.Weight < 1.0f / 512.0f)
			{
				continue;
			}
			uint32 Slot = 1;
			while (Slot < Count && Textures[Slot] != Texture)
			{
				++Slot;
			}
			if (Slot < Count && Entry.Weight <= Weights[Slot])
			{
				continue;
			}
			const bool bNewTexture = Slot == Count;
			// Insert in descending order, dropping only the weakest entry when full.
			while (Slot > 1 && Weights[Slot - 1] <= Entry.Weight)
			{
				if (Slot < TSMaxBlendCount)
				{
					Textures[Slot] = Textures[Slot - 1];
					Weights[Slot] = Weights[Slot - 1];
				}
				--Slot;
			}
			if (Slot < TSMaxBlendCount)
			{
				Textures[Slot] = Texture;
				Weights[Slot] = Entry.Weight;
				if (bNewTexture && Count < TSMaxBlendCount)
				{
					++Count;
				}
			}
		}
	}

	if (Count == 1)
	{
		Weights[0] = 1.0f;
	}
	float Sum = 0.0f;
	for (float Weight : Weights)
	{
		Sum += Weight;
	}
	for (uint32 Index = 0; Index < TSMaxBlendCount; ++Index)
	{
		Parameters.Textures[Index] = Textures[Index] ? Textures[Index]->TextureRHI.GetReference() : nullptr;
		Parameters.Samplers[Index] = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		GET_SCALAR_ARRAY_ELEMENT(Parameters.LUTWeights, Index) = Weights[Index] / Sum;
	}
	return Count;
}

FRDGTextureRef BuildTonemapperSwithcerLUT(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	ETSTonemapMode Mode,
	const FTonemapperOutputDeviceParameters& OutputDevice,
	FRDGBufferRef OpenDRTData)
{
	static const auto* CVarSize = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.LUT.Size"));
	static const auto* CVarGrading = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.Color.Grading"));
	static const auto* CVarSDREOTF = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.LUT.TonemappingSDRInvEOTF"));
	static const auto* CVarMin = IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.Color.Min"));
	static const auto* CVarMid = IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.Color.Mid"));
	static const auto* CVarMax = IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.Color.Max"));
	const int32 LUTSize = FMath::Clamp(CVarSize->GetValueOnRenderThread(), 4, 128);
	const auto Desc = FRDGTextureDesc::Create3D(FIntVector(LUTSize), PF_FloatRGBA, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV);
	FRDGTextureRef OutputTexture = GraphBuilder.CreateTexture(Desc, TEXT("TonemapperSwithcer.LUT"));

	FTSBuildLUTParameters* PassParameters = GraphBuilder.AllocParameters<FTSBuildLUTParameters>();
	PassParameters->WorkingColorSpace = GDefaultWorkingColorSpaceUniformBuffer.GetUniformBufferRef();
	const bool bColorGradingEnabled = View.Family->EngineShowFlags.ColorGrading && CVarGrading->GetValueOnRenderThread() != 0;
	const uint32 BlendCount = BindGradingLUTs(*PassParameters, View.FinalPostProcessSettings, bColorGradingEnabled);

	const FPostProcessSettings& Settings = bColorGradingEnabled
		? View.FinalPostProcessSettings
		: FPostProcessSettings::GetDefault();

	PassParameters->OverlayColor = FVector4f(View.OverlayColor);
	PassParameters->ColorScale = FVector3f(View.ColorScale);

	PassParameters->ColorSaturation = FVector4f(Settings.ColorSaturation);
	PassParameters->ColorContrast = FVector4f(Settings.ColorContrast);
	PassParameters->ColorGamma = FVector4f(Settings.ColorGamma);
	PassParameters->ColorGain = FVector4f(Settings.ColorGain);
	PassParameters->ColorOffset = FVector4f(Settings.ColorOffset);

	PassParameters->ColorSaturationShadows = FVector4f(Settings.ColorSaturationShadows);
	PassParameters->ColorContrastShadows = FVector4f(Settings.ColorContrastShadows);
	PassParameters->ColorGammaShadows = FVector4f(Settings.ColorGammaShadows);
	PassParameters->ColorGainShadows = FVector4f(Settings.ColorGainShadows);
	PassParameters->ColorOffsetShadows = FVector4f(Settings.ColorOffsetShadows);

	PassParameters->ColorSaturationMidtones = FVector4f(Settings.ColorSaturationMidtones);
	PassParameters->ColorContrastMidtones = FVector4f(Settings.ColorContrastMidtones);
	PassParameters->ColorGammaMidtones = FVector4f(Settings.ColorGammaMidtones);
	PassParameters->ColorGainMidtones = FVector4f(Settings.ColorGainMidtones);
	PassParameters->ColorOffsetMidtones = FVector4f(Settings.ColorOffsetMidtones);

	PassParameters->ColorSaturationHighlights = FVector4f(Settings.ColorSaturationHighlights);
	PassParameters->ColorContrastHighlights = FVector4f(Settings.ColorContrastHighlights);
	PassParameters->ColorGammaHighlights = FVector4f(Settings.ColorGammaHighlights);
	PassParameters->ColorGainHighlights = FVector4f(Settings.ColorGainHighlights);
	PassParameters->ColorOffsetHighlights = FVector4f(Settings.ColorOffsetHighlights);

	PassParameters->ColorCorrectionShadowsMax = Settings.ColorCorrectionShadowsMax;
	PassParameters->ColorCorrectionHighlightsMin = Settings.ColorCorrectionHighlightsMin;
	PassParameters->ColorCorrectionHighlightsMax = Settings.ColorCorrectionHighlightsMax;

	PassParameters->WhiteTemp = Settings.WhiteTemp;
	PassParameters->WhiteTint = Settings.WhiteTint;
	PassParameters->bIsTemperatureWhiteBalance = static_cast<uint32>(Settings.TemperatureType == ETemperatureMethod::TEMP_WhiteBalance);

	PassParameters->ExpandGamut = Settings.ExpandGamut;
	PassParameters->InvLUTSizeMinusOne = 1.0f / (LUTSize - 1);
	PassParameters->TonemappingSDRInvEOTF = CVarSDREOTF->GetValueOnRenderThread() == 1 ? 1u : 0u;
	const float Min = FMath::Clamp(CVarMin->GetValueOnRenderThread(), -10.0f, 10.0f);
	const float Mid = FMath::Clamp(CVarMid->GetValueOnRenderThread(), -10.0f, 10.0f);
	const float Max = FMath::Clamp(CVarMax->GetValueOnRenderThread(), -10.0f, 10.0f);
	PassParameters->MappingPolynomial = FVector3f(2 * Min - 4 * Mid + 2 * Max, -3 * Min + 4 * Mid - Max, Min);
	PassParameters->Device = OutputDevice;
	PassParameters->OpenDRTData = nullptr;

	if (Mode == ETSTonemapMode::Uchimura)
	{
		const float Peak = FMath::Clamp(CVarGTPeak.GetValueOnRenderThread(), 0.01f, 1.0f);
		PassParameters->GTLinear = FVector4f(Peak,
			FMath::Clamp(CVarGTSlope.GetValueOnRenderThread(), 0.01f, 4.0f),
			FMath::Clamp(CVarGTStart.GetValueOnRenderThread(), 0.0001f, Peak - 0.0001f),
			FMath::Clamp(CVarGTLength.GetValueOnRenderThread(), 0.0f, 0.999f));
		PassParameters->GTToe = FVector2f(
			FMath::Clamp(CVarGTCurvature.GetValueOnRenderThread(), 0.1f, 4.0f),
			FMath::Clamp(CVarGTBlack.GetValueOnRenderThread(), -1.0f, 1.0f));
	}
	else if (Mode == ETSTonemapMode::OpenDRT)
	{
		PassParameters->OpenDRTPreset = FMath::Clamp(CVarOpenDRTPreset.GetValueOnRenderThread(), 0, TSOpenDRT::PresetCount - 1);
		PassParameters->OpenDRTData = GraphBuilder.CreateSRV(OpenDRTData);
	}
	else if (Mode == ETSTonemapMode::LPM)
	{
		float PaperWhiteRatio = 1.0f;
		if (OutputDevice.OutputDevice > static_cast<uint32>(EDisplayOutputFormat::SDR_ExplicitGammaMapping))
		{
			const float PeakNits = FMath::Clamp(OutputDevice.OutputMaxLuminance, 100.0f, 10000.0f);
			const float PaperWhite = View.Family->RenderTarget->GetHDRPaperWhiteInNits();
			PassParameters->Device.OutputMaxLuminance = PeakNits;
			PaperWhiteRatio = FMath::Clamp(PaperWhite / PeakNits, 0.01f, 1.0f);
		}
		PassParameters->LPMCurve = GetLPMCurve(PaperWhiteRatio);
	}

	PassParameters->RWOutputTexture = GraphBuilder.CreateUAV(OutputTexture);
	FTSBuildLUTCS::FPermutationDomain Permutation;
	Permutation.Set<FTSBuildLUTCS::FBlendCount>(BlendCount);
	Permutation.Set<FTSBuildLUTCS::FTransformMode>(Mode);
	TShaderMapRef<FTSBuildLUTCS> ComputeShader(GetGlobalShaderMap(View.GetFeatureLevel()), Permutation);

	const int32 Groups = FMath::DivideAndRoundUp(LUTSize, FTSBuildLUTCS::GroupSize);
	FComputeShaderUtils::AddPass(GraphBuilder,
		RDG_EVENT_NAME("TonemapperSwithcer.LUT Mode=%d Size=%d", static_cast<int32>(Mode), LUTSize),
		ComputeShader, PassParameters, FIntVector(Groups));
	return OutputTexture;
}
