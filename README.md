# Tonemapper Switcher

在 Unreal Engine 5.9 的关卡视口或 PIE 中比较七种色调映射模式，选定后将效果保存为游戏默认值。插件面向桌面渲染，无需修改引擎源码。默认使用 Minimal AgX。

## 安装到 C++ 项目

关闭编辑器，在包含 `.uproject` 的目录执行以下命令。使用 Git 管理的项目可以把插件固定为子模块。

```sh
git submodule add -b 5.9.0 https://github.com/Fatalitaya/TonemapperSwitcher.git Plugins/TonemapperSwithcer
```

已有子模块的项目（如 [SenkaBanren](https://github.com/Fatalitaya/SenkaBanren)）只需运行 `git submodule update --init --recursive`。手动安装时，将本分支解压到同一目录，确保描述文件位于 [Plugins/TonemapperSwithcer/TonemapperSwithcer.uplugin](TonemapperSwithcer.uplugin)。

在 `.uproject` 的 `Plugins` 数组中启用插件，重新生成项目文件，构建项目的 **Development Editor** 目标并启动编辑器。

```json
{ "Name": "TonemapperSwithcer", "Enabled": true }
```

> 目录、描述文件、运行时模块和配置节沿用旧拼写 `Swithcer`。仓库、编辑器模块和控制台参数使用 `Switcher`。从引擎版迁移时，可在启动日志中搜索 `Mounting Project plugin TonemapperSwithcer`，确认 UE 选中了项目副本。

## 对比效果并保存

1. 在 **窗口 → 色调映射** 打开面板。选中关卡视口，将 **当前视图** 设为 **UE 原生**，检查当前后处理体积下的画面。
2. 保持机位和曝光一致，切换 **当前视图** 比较其他模式。临时预览只影响这个视口。PIE 优先使用本进程的主游戏视口，模拟模式使用编辑器视口。分屏和双眼共享同一选择。
3. 将选定的模式设为 **项目默认**。跟随默认的视口立即更新，打包游戏也会读取这个值。写入失败时面板会提示并恢复原值。
4. 选择 **跟随项目默认** 清除当前视口的预览。结束 PIE 会清除游戏视口的预览，关闭面板会清除所有预览。

### 配置与迁移

提交项目的 `Config/DefaultEngine.ini` 即可共享默认模式。旧版数字开关 `r.TonemapperSwithcer.Mode` 已移除。请删除旧设置，改用下表中的枚举名。

```ini
[/Script/TonemapperSwithcer.TonemapperSwitcherSettings]
DefaultMode=AgX
```

| 面板选项 | 配置值 | 桌面输出 | 实现 |
| --- | --- | --- | --- |
| UE 原生 | `Native` | 由引擎决定 | 不接管 Tonemap，尊重后期处理体积及其他扩展 |
| Minimal AgX | `AgX` | SDR | Minimal AgX 解析近似，Base look |
| [GT / Uchimura](https://www.polyphony.co.jp/publications/sa2018/) | `Uchimura` | SDR | 逐通道暗部、线性中间调和指数高光 |
| [Khronos PBR Neutral](https://github.com/KhronosGroup/ToneMapping/tree/main/PBR_Neutral) | `PBRNeutral` | SDR | 在线性 Rec.709 中处理黑位和高光，跳过 UE Expand Gamut |
| [OpenDRT 1.0](https://github.com/jedypod/open-display-transform/releases/tag/v1.0.0) | `OpenDRT` | SDR | 官方 OCIO 的三个 Rec.1886 预设，使用四面体插值。只提供预设，不包含 DCTL 的逐项控制 |
| [ACES 2.0](https://docs.acescentral.com/system-components/output-transforms/technical-details/rendering-overview/) | `StandardACES` | SDR / HDR | 逐视图指定 UE 的 Standard ACES，沿用引擎 JMh、色域处理及输出路径 |
| [AMD FidelityFX LPM](https://gpuopen.com/fidelityfx-lpm/) | `LPM` | SDR / HDR | FP32 实现，Rec.2020 工作色域，支持 D65 的 sRGB、P3 和 Rec.2020 目标以及 PQ、scRGB 输出 |

ACES 2.0 依赖 UE 5.9 的 `r.HDR.Aces.Version=2`。全局 `r.LUT.TonemappingMethod` 应保持 `-1` 或选择 Standard ACES 的 `1`。面板提示冲突，不会覆盖全局设置。切换算法不会替用户启用系统或显示器的 HDR。

## 算法参数

以下控制台变量作用于使用对应模式的全部视口。持久设置可写入项目 `[SystemSettings]`。

| 变量 | 默认 | 含义 |
| --- | --- | --- |
| `r.TonemapperSwitcher.GT.P` | 1.0 | 峰值输出 |
| `r.TonemapperSwitcher.GT.a` | 1.0 | 线性段斜率 |
| `r.TonemapperSwitcher.GT.m` | 0.22 | 线性起点 |
| `r.TonemapperSwitcher.GT.l` | 0.4 | 线性段占剩余亮度范围的比例 |
| `r.TonemapperSwitcher.GT.c` | 1.33 | 暗部曲率 |
| `r.TonemapperSwitcher.GT.b` | 0.0 | 黑位偏移 |
| `r.TonemapperSwitcher.OpenDRT.Preset` | 0 | 0 为 Default，1 为 Colorful，2 为 Umbra |
| `r.TonemapperSwitcher.LPM.HDRMax` | 64 | 场景线性输入峰值 |
| `r.TonemapperSwitcher.LPM.Exposure` | 6 | 从输入峰值到参考白的曝光档数 |
| `r.TonemapperSwitcher.LPM.Contrast` | 0.25 | 附加对比度，范围 0 到 1 |
| `r.TonemapperSwitcher.LPM.Saturation` | 0 | 饱和度偏移，范围 -1 到 1 |

LPM 将肩部对比度固定为 1，软边界参数为 0.01，HDR 中灰按纸白与显示峰值的比例调整。OpenDRT 使用 FilmLight E-Gamut2 和 T-LogE 输入，48³ LUT 存储为半精度，输出线性化后进入公共调色流程。离散 LUT、UE 调色以及输出编码均可能引入与离线参考图的差异。

## 画面没有变化时

先确认当前视口是否仍有临时预览，再检查输出格式和 Bloom 设置。AgX、GT、PBR Neutral 和 OpenDRT 适用于 SDR。开启 HDR 时可选 LPM、ACES 2.0 或 UE 原生。五种自定义模式遇到卷积 Bloom 都会回退到 UE，可切换到普通 Bloom 再比较。

需要局部曝光或 VRS 亮度历史时，选择 UE 原生或 ACES 2.0。多个插件同时替换 Tonemap 时，UE 只运行优先级最高的替换回调。

## 渲染路径

- 游戏线程在 `BeginRenderViewFamily` 决定本帧模式，随视图族一起交给渲染线程。预览状态只在 `TonemapperSwitcherEditor` 模块中存在。运行时模块无需依赖 Slate 或 UnrealEd。
- `Renderer/Private/PostProcess/PostProcessCombineLUTs.cpp` 从各视图的最终后处理设置选择 Filmic 或 Standard ACES。插件在 `PreRenderView_RenderThread` 请求 Standard ACES，保留引擎的局部曝光、卷积 Bloom 和亮度历史。
- 自定义模式通过 `ReplacingTonemapper` 接管调色 LUT 和 Tonemap，直接引用引擎 `PostProcessTonemap.usf` 的 VS、PS 和 CS。升级 UE 时需核对 Renderer 私有头、参数和着色器排列。
- 五种自定义模式共用每视图每帧构建的三维 LUT，按模式和调色 LUT 数量编译排列。保留预曝光、眼适应、普通 Bloom、暗角、色差、锐化、胶片颗粒、白平衡、分区调色和最多四张用户 LUT。UE Film 曲线参数不控制这些算法。插件不修改引擎的调色 LUT 缓存。
- 自定义路径要求 SM5 或更高特性级别及三维纹理渲染支持。移动平台、精简 Web 着色器、部分调试视图、线性 EXR 和不支持的输出格式沿用 UE。

## 发布与来源

运行时模块在 `PostConfigInit` 注册着色器目录，编辑器模块只随编辑器构建。`Resources/OpenDRT.bin` 按 UFS 随包，首次选择时读取，GPU 缓冲后续复用。文件缺失或大小异常时记录警告并使用原生模式。`LICENSE` 和 `NOTICE.md` 按 NonUFS 随包。提交插件时需包含二进制查找表。

如需重建查找表，在插件目录使用 Python 3.9+ 运行下列命令，输入来自 [OpenDRT v1.0.0 发布页](https://github.com/jedypod/open-display-transform/releases/tag/v1.0.0) 的原始压缩包。运行游戏不需要 Python 或 OCIO。

```text
python Tools/PackOpenDRT.py OpenDRT_v1.0.0_mini-config_v2.zip
```

原始插件参考 UE5-AgxTonemapper 的 `56b79b05`。第三方实现和数据授权见 [NOTICE.md](NOTICE.md)。
