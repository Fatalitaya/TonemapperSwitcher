#include "Modules/ModuleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "SceneRendering.h"
#include "SceneViewExtension.h"
#include "ShaderCore.h"
#include "TonemapperSwithcerLUT.h"
#include "TonemapperSwithcerPass.h"
#include "TonemapperSwithcerPlatform.h"

DEFINE_LOG_CATEGORY_STATIC(LogTonemapperSwithcer, Log, All);

#if WITH_EDITOR
FResolveTonemapperPreview UTonemapperSwitcherSettings::ResolvePreview;
#endif

// UE copies this data with the view family. Slate and project settings are only
// accessed on the game thread, and the render thread sees one mode for the frame.
struct FTSViewFamilyData final : public ISceneViewFamilyExtentionData
{
	inline static const TCHAR* const GSubclassIdentifier = TEXT("FTSViewFamilyData");
	virtual const TCHAR* GetSubclassIdentifier() const override { return GSubclassIdentifier; }
	ETSTonemapMode Mode = ETSTonemapMode::Native;
};

static ETSTonemapMode GetViewMode(const FSceneView& View)
{
	const auto* Data = View.Family ? View.Family->GetExtentionData<FTSViewFamilyData>() : nullptr;
	return Data ? Data->Mode : ETSTonemapMode::Native;
}

static bool IsSupportedView(const FSceneView& View)
{
	if (!View.Family || !View.Family->RenderTarget || View.GetFeatureLevel() < ERHIFeatureLevel::SM5 ||
		!SupportsTonemapperSwithcer(View.GetShaderPlatform()))
	{
		return false;
	}
	const auto& Flags = View.Family->EngineShowFlags;
	return Flags.Tonemapper && Flags.PostProcessing && Flags.Lighting && !View.Family->UseDebugViewPS()
		&& !Flags.VisualizeBuffer && !Flags.RayTracingDebug && !Flags.VisualizeHDR;
}

class FTonemapperSwithcerViewExtension final : public FSceneViewExtensionBase
{
public:
	FTonemapperSwithcerViewExtension(const FAutoRegister& AutoRegister, const FString& PluginDir)
		: FSceneViewExtensionBase(AutoRegister)
		, OpenDRTPath(FPaths::Combine(PluginDir, TEXT("Resources/OpenDRT.bin")))
	{}

	virtual void BeginRenderViewFamily(FSceneViewFamily& Family) override
	{
		ETSTonemapMode Mode = GetDefault<UTonemapperSwitcherSettings>()->DefaultMode;
#if WITH_EDITOR
		auto& Resolve = UTonemapperSwitcherSettings::ResolvePreview;
		if (Resolve.IsBound())
		{
			Mode = Resolve.Execute(Family.RenderTarget).Get(Mode);
		}
#endif
		Family.GetOrCreateExtentionData<FTSViewFamilyData>()->Mode = Mode;

		// Read once on the game thread. Other modes incur no disk or GPU allocation.
		if (bLoadAttempted || Mode != ETSTonemapMode::OpenDRT)
		{
			return;
		}
		bLoadAttempted = true;
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *OpenDRTPath) || Bytes.Num() != static_cast<int32>(TSOpenDRT::WordCount * sizeof(uint32)))
		{
			UE_LOG(LogTonemapperSwithcer, Warning, TEXT("Missing or invalid OpenDRT data at %s. Using native tonemapping."), *OpenDRTPath);
			return;
		}

		ENQUEUE_RENDER_COMMAND(TSLoadOpenDRT)(
			[Self = StaticCastSharedRef<FTonemapperSwithcerViewExtension>(AsShared()), Data = MoveTemp(Bytes)](FRHICommandListImmediate&) mutable
			{
				Self->OpenDRTBytes = MoveTemp(Data);
			});
	}

	virtual void PreRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& View) override
	{
		// Let the engine construct its own ACES inner LUT and retain local exposure,
		// HDR display metadata, FFT bloom and VRS. Never mutate global engine CVars.
		if (GetViewMode(View) == ETSTonemapMode::StandardACES && IsSupportedView(View))
		{
			View.FinalPostProcessSettings.TonemappingMethod = ETonemappingMethod::StandardACES;
		}
	}

	virtual void SubscribeToPostProcessingPass(EPostProcessingPass Pass, const FSceneView& View,
		FPostProcessingPassDelegateArray& Callbacks, bool bIsPassEnabled) override
	{
		if (Pass != EPostProcessingPass::ReplacingTonemapper || !bIsPassEnabled)
		{
			return;
		}

		const ETSTonemapMode Mode = GetViewMode(View);
		if (!TonemapperSwitcher::UsesCustomLUT(Mode) || !IsSupportedView(View) || View.FinalPostProcessSettings.BloomMethod == BM_FFT)
		{
			return;
		}

		if (Mode == ETSTonemapMode::OpenDRT && OpenDRTBytes.IsEmpty() && !OpenDRTBuffer)
		{
			return;
		}

		const auto Device = GetTonemapperOutputDeviceParameters(*View.Family);
		if (!TonemapperSwitcher::SupportsOutput(Mode, static_cast<EDisplayOutputFormat>(Device.OutputDevice),
			static_cast<EDisplayColorGamut>(Device.OutputGamut)))
		{
			return;
		}

		Callbacks.Add(FPostProcessingPassDelegate::CreateRaw(this, &FTonemapperSwithcerViewExtension::Render, Mode, Device));
	}

private:
	FScreenPassTexture Render(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessMaterialInputs& Inputs,
		ETSTonemapMode Mode, FTonemapperOutputDeviceParameters Device)
	{
		FRDGBufferRef Table = nullptr;
		if (Mode == ETSTonemapMode::OpenDRT)
		{
			if (!OpenDRTBuffer)
			{
				Table = CreateStructuredBuffer(GraphBuilder, TEXT("TonemapperSwithcer.OpenDRT"), sizeof(uint32),
					TSOpenDRT::WordCount, OpenDRTBytes.GetData(), OpenDRTBytes.Num());
				OpenDRTBuffer = GraphBuilder.ConvertToExternalBuffer(Table);
				OpenDRTBytes.Empty();
			}
			else
			{
				Table = GraphBuilder.RegisterExternalBuffer(OpenDRTBuffer);
			}
		}

		FRDGTextureRef LUT = BuildTonemapperSwithcerLUT(GraphBuilder, View, Mode, Device, Table);
		return AddTonemapperSwithcerPass(GraphBuilder, static_cast<const FViewInfo&>(View), Inputs, Device, LUT);
	}

	const FString OpenDRTPath;
	bool bLoadAttempted = false;
	// Accessed only on the render thread after the upload command is enqueued.
	TArray<uint8> OpenDRTBytes;
	TRefCountPtr<FRDGPooledBuffer> OpenDRTBuffer;
};

class FTonemapperSwithcerModule final : public IModuleInterface
{
	TSharedPtr<FTonemapperSwithcerViewExtension, ESPMode::ThreadSafe> Extension;
	FDelegateHandle PostEngineInitHandle;

public:
	virtual void StartupModule() override
	{
		const FString PluginDir = IPluginManager::Get().FindPlugin(TEXT("TonemapperSwithcer"))->GetBaseDir();
		AddShaderSourceDirectoryMapping(TEXT("/Plugin/TonemapperSwithcer"), FPaths::Combine(PluginDir, TEXT("Shaders")));
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddLambda([this, PluginDir]()
		{
			Extension = FSceneViewExtensions::NewExtension<FTonemapperSwithcerViewExtension>(PluginDir);
		});
	}

	virtual void ShutdownModule() override
	{
		FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
		Extension.Reset();
		FlushRenderingCommands();
	}

	virtual bool SupportsDynamicReloading() override { return false; }
};

IMPLEMENT_MODULE(FTonemapperSwithcerModule, TonemapperSwithcer)
