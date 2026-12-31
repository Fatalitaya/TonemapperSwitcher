#include "TonemapperSwitcherSettings.h"
#include "Editor.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "Slate/SceneViewport.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TonemapperSwitcherEditor"

namespace
{
const FName TonemapperTabId(TEXT("TonemapperSwitcher"));

FText ModeName(ETSTonemapMode Mode)
{
	return StaticEnum<ETSTonemapMode>()->GetDisplayNameTextByValue(static_cast<int64>(Mode));
}

FText ModeHelp(ETSTonemapMode Mode)
{
	switch (Mode)
	{
	case ETSTonemapMode::Native:
		return LOCTEXT("Native", "由 UE 项目与后期处理体积决定，保留原生曝光和输出设置。");
	case ETSTonemapMode::AgX:
		return LOCTEXT("AgX", "桌面 SDR · 柔和的高光过渡，使用 Minimal AgX 的基础风格。");
	case ETSTonemapMode::Uchimura:
		return LOCTEXT("GT", "桌面 SDR · 保留线性中间调，暗部和高光分别过渡。");
	case ETSTonemapMode::PBRNeutral:
		return LOCTEXT("Neutral", "桌面 SDR · 优先保留材质颜色，压缩高光并逐渐降低饱和度。");
	case ETSTonemapMode::OpenDRT:
		return LOCTEXT("OpenDRT", "桌面 SDR · 使用 OpenDRT 1.0 的摄影风格查找表。");
	case ETSTonemapMode::StandardACES:
		return LOCTEXT("ACES", "SDR / HDR · 使用 UE 的 Standard ACES，保留原生局部曝光。");
	case ETSTonemapMode::LPM:
		return LOCTEXT("LPM", "SDR / HDR · 以亮度为基准压缩高光，支持 PQ 和 scRGB。");
	default:
		return FText::GetEmpty();
	}
}

struct FPreviewTarget
{
	TSharedPtr<FSceneViewport> Viewport;
	bool bPIE = false;
};

FPreviewTarget GetPreviewTarget()
{
	if (!GEditor || !FModuleManager::Get().IsModuleLoaded(TEXT("LevelEditor")))
	{
		return {};
	}

	// PIE can run in a separate window. SIE still uses the editor viewport.
	FViewport* Viewport = GEditor->PlayWorld && !GEditor->IsSimulatingInEditor() ? GEditor->GetPIEViewport() : nullptr;
	const bool bPIE = Viewport != nullptr;
	if (!Viewport)
	{
		Viewport = GEditor->GetActiveViewport();
	}

	FSceneViewport* Scene = Viewport ? Viewport->AsSceneViewport() : nullptr;
	const TSharedPtr<SViewport> Widget = Scene ? Scene->GetViewportWidget().Pin() : nullptr;
	const TSharedPtr<ISlateViewport> Interface = Widget ? Widget->GetViewportInterface().Pin() : nullptr;
	if (!Scene || Interface.Get() != static_cast<ISlateViewport*>(Scene))
	{
		return {};
	}
	return { StaticCastSharedPtr<FSceneViewport>(Interface), bPIE };
}

class STonemapperSwitcher final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STonemapperSwitcher) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&)
	{
		UTonemapperSwitcherSettings::ResolvePreview.BindSP(this, &STonemapperSwitcher::FindPreview);
		ResolveHandle = UTonemapperSwitcherSettings::ResolvePreview.GetHandle();
		EndPIEHandle = FEditorDelegates::EndPIE.AddSP(this, &STonemapperSwitcher::EndPIE);

		ChildSlot
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot().Padding(12, 12, 12, 4)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
				.Padding(12)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock).Text(LOCTEXT("Project", "项目默认"))
						.Font(FAppStyle::GetFontStyle("BoldFont"))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)
					[
						MakeSelector(true)
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock).AutoWrapText(true)
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Text(LOCTEXT("Persist", "选择后写入 DefaultEngine.ini，适用于编辑器和发布的游戏。"))
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock).AutoWrapText(true)
						.ColorAndOpacity(FLinearColor(1.0f, 0.35f, 0.2f))
						.Visibility_Lambda([this]() { return bSaveFailed ? EVisibility::Visible : EVisibility::Collapsed; })
						.Text(LOCTEXT("SaveError", "无法写入 Config/DefaultEngine.ini，已保留原设置。"))
					]
				]
			]
			+ SScrollBox::Slot().Padding(12, 4, 12, 12)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
				.Padding(12)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock).Text(this, &STonemapperSwitcher::TargetLabel)
						.Font(FAppStyle::GetFontStyle("BoldFont"))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)
					[
						MakeSelector(false)
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock).AutoWrapText(true)
						.Text(this, &STonemapperSwitcher::PreviewHelp)
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
					[
						SNew(STextBlock).AutoWrapText(true)
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Text(LOCTEXT("Temporary", "预览仅影响此视口。选择“跟随项目默认”或关闭面板即可还原。"))
					]
				]
			]
		];
	}

	~STonemapperSwitcher() override
	{
		ReleasePreviews();
	}

	void OnTabClosed(TSharedRef<SDockTab>)
	{
		// Slate can retain the widget after closing the tab.
		ReleasePreviews();
	}

private:
	void ReleasePreviews()
	{
		if (!ResolveHandle.IsValid())
		{
			return;
		}
		// A newer tab may already have rebound the resolver.
		auto& Resolver = UTonemapperSwitcherSettings::ResolvePreview;
		if (Resolver.GetHandle() == ResolveHandle)
		{
			Resolver.Unbind();
		}
		ResolveHandle.Reset();
		FEditorDelegates::EndPIE.Remove(EndPIEHandle);
		for (const FPreview& Preview : Previews)
		{
			if (TSharedPtr<FSceneViewport> Viewport = Preview.Viewport.Pin())
			{
				Viewport->InvalidateDisplay();
			}
		}
		Previews.Reset();
	}

	FDelegateHandle ResolveHandle;
	FDelegateHandle EndPIEHandle;
	struct FPreview
	{
		TWeakPtr<FSceneViewport> Viewport;
		ETSTonemapMode Mode;
		bool bPIE;
	};
	TArray<FPreview> Previews;
	bool bSaveFailed = false;

	void EndPIE(bool)
	{
		Previews.RemoveAll([](const FPreview& Entry) { return Entry.bPIE || !Entry.Viewport.IsValid(); });
	}

	TOptional<ETSTonemapMode> FindPreview(const FRenderTarget* Target) const
	{
		for (const FPreview& Entry : Previews)
		{
			if (Target && Entry.Viewport.Pin().Get() == Target)
			{
				return Entry.Mode;
			}
		}
		return {};
	}

	FText TargetLabel() const
	{
		const FPreviewTarget Target = GetPreviewTarget();
		if (!Target.Viewport)
		{
			return LOCTEXT("NoViewport", "当前视图 · 无活动视口");
		}
		return Target.bPIE ? LOCTEXT("PlayViewport", "当前视图 · PIE 游戏视口") : LOCTEXT("LevelViewport", "当前视图 · 关卡视口");
	}

	FText PreviewHelp() const
	{
		const FPreviewTarget Target = GetPreviewTarget();
		if (!Target.Viewport)
		{
			return LOCTEXT("ChooseViewport", "请激活关卡视口或在编辑器内开始游戏。");
		}

		const ETSTonemapMode Mode = FindPreview(Target.Viewport.Get()).Get(GetDefault<UTonemapperSwitcherSettings>()->DefaultMode);
		if (Mode == ETSTonemapMode::StandardACES)
		{
			const auto* Version = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.Aces.Version"));
			const auto* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("r.LUT.TonemappingMethod"));
			if ((Version && Version->GetInt() < 2) || (Forced && Forced->GetInt() >= 0 && Forced->GetInt() != 1))
			{
				return LOCTEXT("ACESOverride", "UE 的全局设置覆盖了 ACES 2.0。请检查 r.HDR.Aces.Version 和 r.LUT.TonemappingMethod。");
			}
		}
		if (!TonemapperSwitcher::UsesCustomLUT(Mode))
		{
			return ModeHelp(Mode);
		}

		if (!TonemapperSwitcher::SupportsOutput(Mode, Target.Viewport->GetDisplayOutputFormat(), Target.Viewport->GetDisplayColorGamut()))
		{
			return Mode == ETSTonemapMode::LPM
				? LOCTEXT("LPMFallback", "LPM 不支持当前的输出格式或色域，已回退到 UE 原生路径。")
				: LOCTEXT("HDRFallback", "当前为 HDR 输出，已回退到 UE 原生路径。可选择 ACES 2.0 或 LPM。");
		}
		return FText::Format(LOCTEXT("CustomMode", "{0}\n此模式不使用局部曝光。启用卷积 Bloom 时会回退到 UE 原生路径。"), ModeHelp(Mode));
	}

	TSharedRef<SWidget> MakeSelector(bool bProject)
	{
		return SNew(SComboButton)
			.IsEnabled_Lambda([bProject]() { return bProject || GetPreviewTarget().Viewport.IsValid(); })
			.OnGetMenuContent(this, &STonemapperSwitcher::BuildMenu, bProject)
			.ContentPadding(FMargin(8, 5))
			.ButtonContent()
			[
				SNew(STextBlock).Text_Lambda([this, bProject]()
				{
					const ETSTonemapMode Default = GetDefault<UTonemapperSwitcherSettings>()->DefaultMode;
					if (bProject)
					{
						return ModeName(Default);
					}
					const auto Override = FindPreview(GetPreviewTarget().Viewport.Get());
					return Override.IsSet() ? ModeName(Override.GetValue())
						: FText::Format(LOCTEXT("Following", "跟随项目默认 · {0}"), ModeName(Default));
				})
			];
	}

	TSharedRef<SWidget> BuildMenu(bool bProject)
	{
		const FPreviewTarget Target = GetPreviewTarget();
		const TWeakPtr<FSceneViewport> Viewport = Target.Viewport;
		const TOptional<ETSTonemapMode> Selected = bProject
			? TOptional<ETSTonemapMode>(GetDefault<UTonemapperSwitcherSettings>()->DefaultMode)
			: FindPreview(Target.Viewport.Get());

		FMenuBuilder Menu(true, nullptr);
		auto AddChoice = [&](TOptional<ETSTonemapMode> Choice, const FText& Label, const FText& Help)
		{
			Menu.AddMenuEntry(Label, Help, FSlateIcon(),
				FUIAction(FExecuteAction::CreateSP(this, &STonemapperSwitcher::Select, bProject, Viewport, Target.bPIE, Choice),
					FCanExecuteAction(), FIsActionChecked::CreateLambda([Selected, Choice]() { return Selected == Choice; })),
				NAME_None, EUserInterfaceActionType::RadioButton);
		};
		if (!bProject)
		{
			AddChoice({}, LOCTEXT("Inherit", "跟随项目默认"), LOCTEXT("Reset", "清除此视口的临时选择。"));
			Menu.AddMenuSeparator();
		}
		for (uint8 Index = 0; Index < static_cast<uint8>(ETSTonemapMode::MAX); ++Index)
		{
			const auto Mode = static_cast<ETSTonemapMode>(Index);
			AddChoice(Mode, ModeName(Mode), ModeHelp(Mode));
		}
		return Menu.MakeWidget();
	}

	void Select(bool bProject, TWeakPtr<FSceneViewport> Target, bool bPIE, TOptional<ETSTonemapMode> Choice)
	{
		if (bProject)
		{
			auto* Settings = GetMutableDefault<UTonemapperSwitcherSettings>();
			const ETSTonemapMode Previous = Settings->DefaultMode;
			Settings->DefaultMode = Choice.GetValue();
			bSaveFailed = !Settings->TryUpdateDefaultConfigFile();
			if (bSaveFailed)
			{
				Settings->DefaultMode = Previous;
				return;
			}
			if (GEditor)
			{
				GEditor->RedrawLevelEditingViewports(false);
			}
		}
		else if (TSharedPtr<FSceneViewport> Viewport = Target.Pin())
		{
			Previews.RemoveAll([&](const FPreview& Entry) { return !Entry.Viewport.IsValid() || Entry.Viewport.Pin() == Viewport; });
			if (Choice.IsSet())
			{
				Previews.Add(FPreview{ Target, Choice.GetValue(), bPIE });
			}
			Viewport->InvalidateDisplay();
		}
	}
};
} // namespace

class FTonemapperSwitcherEditorModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		if (IsRunningCommandlet())
		{
			return;
		}
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TonemapperTabId, FOnSpawnTab::CreateRaw(this, &FTonemapperSwitcherEditorModule::SpawnTab))
			.SetDisplayName(LOCTEXT("TabName", "色调映射"))
			.SetMenuType(ETabSpawnerMenuType::Hidden);
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FTonemapperSwitcherEditorModule::RegisterMenus));
	}

	virtual void ShutdownModule() override
	{
		if (IsRunningCommandlet())
		{
			return;
		}
		UToolMenus::UnRegisterStartupCallback(this);
		UToolMenus::UnregisterOwner(this);
		if (TSharedPtr<SDockTab> Tab = OpenTab.Pin())
		{
			Tab->RequestCloseTab();
		}
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TonemapperTabId);
	}

private:
	TWeakPtr<SDockTab> OpenTab;

	void RegisterMenus()
	{
		FToolMenuOwnerScoped Owner(this);
		UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Window");
		Menu->FindOrAddSection("WindowLayout").AddMenuEntry(TonemapperTabId, LOCTEXT("TabName", "色调映射"),
			LOCTEXT("OpenPanel", "切换项目默认和当前视口的 Tonemapper。"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Adjust"),
			FUIAction(FExecuteAction::CreateLambda([]() { FGlobalTabmanager::Get()->TryInvokeTab(TonemapperTabId); })));
	}

	TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs&)
	{
		TSharedRef<STonemapperSwitcher> Panel = SNew(STonemapperSwitcher);
		TSharedRef<SDockTab> Tab = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		.OnTabClosed(SDockTab::FOnTabClosedCallback::CreateSP(Panel, &STonemapperSwitcher::OnTabClosed))
		[
			SNew(SBox).MinDesiredWidth(320).MinDesiredHeight(340)
			[
				Panel
			]
		];
		OpenTab = Tab;
		return Tab;
	}
};

IMPLEMENT_MODULE(FTonemapperSwitcherEditorModule, TonemapperSwitcherEditor)
#undef LOCTEXT_NAMESPACE
