#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformMisc.h"
#include "UObject/Object.h"
#include "TonemapperSwitcherSettings.generated.h"

UENUM()
enum class ETSTonemapMode : uint8
{
	Native       UMETA(DisplayName = "UE 原生"),
	AgX          UMETA(DisplayName = "Minimal AgX"),
	Uchimura     UMETA(DisplayName = "GT / Uchimura"),
	PBRNeutral   UMETA(DisplayName = "Khronos PBR Neutral"),
	OpenDRT      UMETA(DisplayName = "OpenDRT"),
	StandardACES UMETA(DisplayName = "ACES 2.0"),
	LPM          UMETA(DisplayName = "AMD FidelityFX LPM"),
	MAX          UMETA(Hidden)
};

// Shared by shader selection, the render thread and editor preview messages.
namespace TonemapperSwitcher
{
	constexpr bool UsesCustomLUT(ETSTonemapMode Mode)
	{
		return Mode < ETSTonemapMode::MAX && Mode != ETSTonemapMode::Native && Mode != ETSTonemapMode::StandardACES;
	}

	constexpr bool SupportsOutput(ETSTonemapMode Mode, EDisplayOutputFormat Format, EDisplayColorGamut Gamut)
	{
		if (Mode == ETSTonemapMode::LPM)
		{
			return Format <= EDisplayOutputFormat::HDR_ACES_2000nit_ScRGB && Gamut <= EDisplayColorGamut::Rec2020_D65;
		}
		return !UsesCustomLUT(Mode) || Format <= EDisplayOutputFormat::SDR_ExplicitGammaMapping;
	}
}

#if WITH_EDITOR
class FRenderTarget;
DECLARE_DELEGATE_RetVal_OneParam(TOptional<ETSTonemapMode>, FResolveTonemapperPreview, const FRenderTarget*);
#endif

/** The editor saves the default, while per-viewport previews live only in the editor module. */
UCLASS(Config=Engine, DefaultConfig)
class TONEMAPPERSWITHCER_API UTonemapperSwitcherSettings : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(Config)
	ETSTonemapMode DefaultMode = ETSTonemapMode::AgX;

#if WITH_EDITOR
	static FResolveTonemapperPreview ResolvePreview;
#endif
};
