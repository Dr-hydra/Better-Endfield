# BEM Tools

完整解压工具包，双击 **BetterEndfieldNext.BemTools.exe** 打开终端。拖入 `.bemproj.json` 并按回车导出工程，拖入 `.bem` 检查包信息，直接回车退出。也可从 PowerShell 运行以下命令。

```powershell
.\BetterEndfieldNext.BemTools.exe --help
.\BetterEndfieldNext.BemTools.exe ".\export.bemproj.json"
.\BetterEndfieldNext.BemTools.exe preview ".\out.bem"
.\BetterEndfieldNext.BemConverter.exe --version
```

预览命令需要 Node.js 18 或以上版本，提取原版模型和动作还需要 .NET 10 运行时。打开终端显示的本机网址即可预览，按 Ctrl+C 退出。未指定 `--game` 时，依次读取 `BE_GAME_DIR` 和管理器已保存的游戏路径。无需安装管理器。游戏不可用时仍可查看 BEM 自带的网格与贴图。预览中的修改不会写回模型包。

请保留同目录的命令行程序和支持文件。主程序的「角色外观 → 设置 → 打开创作者工具终端」会在转换器所在目录打开命令提示符。完整流程见工具包中的 `docs/BEM_CREATOR_GUIDE.md`，也可[在线阅读](https://github.com/Dr-hydra/Better-Endfield/blob/main/docs/custom_model/BEM_CREATOR_GUIDE.md)。

工具包提供外观组合 CLI，原生引擎随 Windows 工具包提供。可运行
`BetterEndfieldNext.BemConverter.exe compose plan --request request.json --json plan.json`，
也可由 agent 调用 `skills/bem-creator/scripts/bem_compose.py`。
组合选项、身体区域与 PC/Android 出包说明见
`skills/bem-creator/references/BEM_COMPOSITION.md`；组合目标为 Android 不表示该 Windows EXE 能在手机执行。

新增资料入口：[1.6.3 目标资料说明](profiles/endfield-1.6.3/README.md) 与
[目标索引](profiles/endfield-1.6.3/index.json)。包含祀的部分常规角色 catalog、
祀完整世界/详情与 cloth_04 的 1.4 起点、明河三个世界模型的 1.4 起点，以及[昼雪世界/详情修订](profiles/endfield-1.6.3/SNOWSHINE.md)。
这些显式项目均为 `keep-only`：可读取、打包，但尚无替换网格；
`runtime_verified`、`conversion_ready`、`render_verified` 均保持 `false`。
便携证据随该目录的 `evidence/` 分发，不需要开发者的研究工作区。

## English

Run `BetterEndfieldNext.BemTools.exe preview package.bem [--game GAME_DIRECTORY]` with Node.js 18+ on PATH. Open the printed loopback URL in a browser. Press Ctrl+C to stop. The .NET 10 runtime enables original game models and animations. The host also checks `BE_GAME_DIR` and the game path saved by Better Endfield. A manager installation is optional. The viewer never modifies your package.

Extract the full archive and open **BetterEndfieldNext.BemTools.exe**. Drop a `.bemproj.json` file into the terminal to build it, or a `.bem` file to inspect it. Press Enter on an empty line to quit.

Keep the converter and support folders together. Run `BetterEndfieldNext.BemTools.exe --help` for all commands and `BetterEndfieldNext.BemConverter.exe --version` for supported formats. Open `docs/BEM_CREATOR_GUIDE.en.md` in the extracted package or [read the creator guide online](https://github.com/Dr-hydra/Better-Endfield/blob/main/docs/custom_model/BEM_CREATOR_GUIDE.en.md).
