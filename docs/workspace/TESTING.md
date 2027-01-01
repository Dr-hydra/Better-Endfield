# 工作区测试规范与入口

[套件清单](../../config/test-suites.json) 记录入口、适用平台、样本、依赖和替代关系。行为断言由原有 unittest、CTest、.NET 程序和平台夹具维护。完整套件和数量以当前检出为准。

## 日常使用

从仓库根目录执行。列清单和检查计划只读取配置、Git 状态并写报告，不运行测试、编译器或设备工具。

```powershell
python -B scripts/run_workspace_tests.py --list
python -B scripts/run_workspace_tests.py --plan --platform Android --kind simulation
python -B scripts/run_workspace_tests.py --module workspace
./scripts/Test-Workspace.ps1 -Plan -Module creator -Kind offline
```

Windows x64 下先显式构建已登记的原生和 .NET 测试，再运行当前宿主适用的套件。两条命令都可按模块或套件筛选。执行入口不自动补建、部署或下载设备依赖。发布目标 `Layout` 不负责生成这些测试。

```powershell
python -B scripts/build_workspace_tests.py
python -B scripts/run_workspace_tests.py
python -B scripts/build_workspace_tests.py --suite camera.playback
python -B scripts/run_workspace_tests.py --suite camera.playback
```

- `--module`、`--platform`、`--kind`、`--suite`、`--game-version` 支持重复传入。同字段取并集，跨字段取交集。`platform` 描述行为适用平台，`host_platform` 描述执行平台。`any` 可匹配任意目标。
- 默认运行已接入且适用的项。`catalog_only_count` 统计只登记的活跃和版本限定入口。未接入、已替代、平台或版本不符的条目分别保留原因。显式 `--suite` 会报告未接入、版本不符或未知 ID。缺少实际依赖的已接入项依然受阻。
- `--system-temp` 或 `-SystemTemp` 可将离线 unittest 进程的 `TEMP`、`TMP`、`TMPDIR` 指向系统临时根下的独立目录，用于排查工作区卷上目录改名被占用等问题。执行后清理该目录，清理失败也会报告。报告、显式配置路径、原生程序、游戏和设备目标不变。默认仍用工作区临时目录。
- `--local-build` 或 `-LocalBuild` 仅供离线自测。它检查清单路径和文件是否存在、核对 CTest 实际命令，并在报告中标记本地构建。它不验证文件与当前源码版本一致，也不会为已有二进制补开凭据。游戏和设备入口始终使用原有验证条件。
- `--list` 将结果标为 `not_run`。`--plan` 展示命令、前置条件和受阻原因，`ready` 仅表示条件已具备。

## 配置与输出

默认配置位于 `config/workspace.defaults.json`。显式 `--workspace-config`（PowerShell 用 `-WorkspaceConfig`）优先于 `BE_WORKSPACE_CONFIG`，再取 `config/workspace.local.json`。构建和执行时应采用同一份配置。游戏版本由 `game.version` 确定，热更新由 `game.snapshot` 区分。BEM、BEC 和应用版本各有独立含义。

报告、每个套件的日志和 Python 用例结果默认写到 `paths.build/tests/runs/<run>/`。`--output` 可选择构建根下其他 JSON 路径。每个套件的临时文件位于 `paths.temp/workspace-tests/<run>/<suite>/`。手工复用输出目录会更新同名报告，独立启动夹具仍使用新建空目录。路径解析后须在指定根内，不能与源码、输入、安装、legacy、工具链或其他保留目录重叠。列清单和检查计划不会创建临时目录。

## 构建凭据

[独立构建入口](../../scripts/build_workspace_tests.py) 请求 CMake 的 `codemodel-v2`，核对 Release 实际输出并构建具体目标，包括 `EXCLUDE_FROM_ALL` 目标和输入桥 DLL。.NET 从 MSBuild 的 `TargetPath` 读取目标。多配置生成器使用清单声明的配置。不同生成器或覆盖输出目录时需核对实际路径与清单，避免运行残留的同名文件。

| 来源 | 相对 `paths.build` 的默认位置 |
| --- | --- |
| Windows 主工程测试 | `tests/native/windows/Release`，校验器 `BemValidate` 位于 `tests/native/windows/modules/custom_model/Release` |
| 独立 CTest | `tests/native/<工程名>`，`async_loading` 的模型核心测试位于 `custom_model/Release` 子目录 |
| 常规 .NET 测试 | `dotnet/<项目名>/AnyCPU/bin/Release/<目标框架>` |
| 动作 INI 保存 | `next/dotnet/ActionIniPreservation`，原 `ui/tests/ActionIniPreservation/build.py` 转到同一构建器 |
| 构建凭据 | `tests/receipts/<suite>.json` |

每份 schema 1 凭据包含套件 ID、Git 提交、适用源码修订、成功状态、配置、UTC 时间、工具版本、命令和完整产物清单。产物只记录路径、大小和修改时间，不计算产物哈希。构建前后检查源码修订，执行前再次核对。变更跟踪包含 `.inc`、`.inl`、`.kt`、构建属性和工程定义。原生和托管分别计算相关源码范围的修订，普通 Python 辅助文件的变化不再使无关二进制失效。输入树和历史大文件不参与扫描。

CTest 执行前用 `--show-only=json-v1` 核对完整命令。可执行文件集合与清单必须一致，媒体输入桥 DLL 作为依赖单独核查。BEM 1.4 的夹具和改写输出必须落在约定的测试构建目录。`tools.ctest` 未配置时先找 CMake 同目录的 CTest，然后查 PATH。

## 样本与补充验证

| 范围 | 执行与取舍 |
| --- | --- |
| Host 和启动 | `host.settings` 检查配置交付与资源选择。`host.official_launcher` 和 `host.injector_guard` 各用独立临时目录。启动器测试验证 PE 基本格式、参数及失败清理。发布者签名不在该测试的验证范围。 |
| Windows RPC | `./scripts/Test-HostRpc.ps1` 构建隔离 Host，复用 `ui/tests/Test-SharedHostRpc.py`。可传 `-InstallRoot` 提供安装结构和 BEM 样本。运行中的游戏、缺少样本或预览工具各有跳过提示。发布程序集的元数据检查沿用 `VerifyPublishedMetadata.ps1`。 |
| 相机、动作与媒体 | `camera.playback` 由 Windows CMake 注册 10 项，其他宿主不含 Windows 输入项。`actions.external` 的旧控制器用例由 `actions.pose` 的默认关闭、播放和还原接替。`actions.pose_assets` 单验两份随包姿态。`media_screen.input` 要求可用的交互桌面，只操作隔离夹具窗口。`media_screen.runtime` 独立验证配置、播放和采集 IPC。 |
| 战报与音乐 | `combat.semantics` 使用合成字典和保存队列，也可直接向程序传入 `.besem`。`music.policy` 无需音频设备，传本地 Ogg 文件可额外验证解码。 |
| 创作工具 | 常规组清除 `BEM_VALIDATOR`。`creator.bem.native_validation` 只跑标明需要生产校验器的跨语言方法，含 1.4。`creator.catalog_163` 使用仓内 1.6.3 历史目录。归档列举与路径拒绝独立于可选 7-Zip 转换。`creator.repair` 只处理合成副本。 |
| 模型绑定 | `custom_model.binding` 使用 `test_bem_v1.fixture()` 生成临时包。`custom_model.clone_support` 验证克隆对象与模板的独立约束。`custom_model.core` 含容量、形变和动画驱动。单独构建 `custom_model.v14_resource` 才需要 Python 夹具。 |
| Android 宿主 | `android/tools/CheckOverlayHost.ps1` 使用 Gradle 产生的类。`native/tests/bem_import/run_state_tests.py` 合并流、归档、安装状态，`custom_model.android_stream` 保留替代指向。清单验证另用 `manifest_test.py`。MMD、媒体和重建检查分别保留 `native/tests/android_mmd_*/Run.ps1`、`native/tests/media_screen_android/Run.ps1`、`native/tests/android_rebuild/run.sh`。 |
| 网页和工坊 | 在 `web` 下运行 `npm test`、`npm run check`、`npm run mods:check`。云榜单测试用内存存储。同步端复用 `web/mod-center/sync/test_workshop.py`。 |
| 历史资料 | 本机存在 `legacy/retired-before-next` 且明确设置 `BE_CHECK_LEGACY_ARCHIVE=1` 时才核查其存档。旧第一人称与外置模块专项已随实现迁至 [E Mod Loader](https://github.com/Dr-hydra/Endfield-Mod-Loader)。 |

可把一次原生输出交给桌面 RPC 和 Web 两端验证。`--export-fixture` 只写新文件。以下命令适用于默认构建根。

```powershell
$previous = $env:BE_NATIVE_COMBAT_RECORD
try {
    $env:BE_NATIVE_COMBAT_RECORD = Join-Path (Resolve-Path build/tests) ("combat-" + [guid]::NewGuid() + ".json")
    & build/tests/native/windows/Release/BetterEndfieldNext.CombatSemanticsTests.exe --export-fixture $env:BE_NATIVE_COMBAT_RECORD
    if ($LASTEXITCODE) { throw "Native combat fixture failed" }
    ./scripts/Test-HostRpc.ps1
    npm --prefix web test
} finally {
    $env:BE_NATIVE_COMBAT_RECORD = $previous
}
```

## 游戏与设备入口

现场操作需要显式选择 `--allow-game` 或 `-AllowGame`，也需要对应平台的实际目标。纯 Android 使用 `test.android_serial`，没有隐式默认设备。桌面使用独立 `test.be_install_dir`，不能指向源码或回退目录。`target=both` 需要两者。对现场入口先核对版本、设备、测试数据隔离和采集范围。`--allow-game` 不会启用尚未接入的部署或采集脚本。

历史现场项仍限定在 1.5.3，`pre-1.5.3` 用于更早的旧客户端资料。Android 编译或宿主模拟无法证明真机权限、覆盖层、投屏或实际游戏兼容性。

## 结果与退出码

| 结果 | 含义 |
| --- | --- |
| `passed` | 套件实际通过。Python 可能存在单项跳过，需查 `cases.skips`。 |
| `failed` | 断言失败、程序异常、超时或测试结果损坏。 |
| `skipped` | 平台或版本不适用、已替代或退役、全部用例跳过。 |
| `blocked` | 缺依赖、输入或凭据，明确点名但未接入，或未发现用例。 |
| `not_run` | 仅列清单、生成计划或默认未执行的手工项。 |

报告中的 `selected_count` 记录选中套件数，`executed_count` 统计产生通过或失败结果的套件，`summary` 分列各状态。清单和计划查询成功时退出码为 0。实际运行至少一项通过且没有失败或受阻项时返回 0。测试失败返回 1。全部跳过或未运行、存在受阻项、筛选为空、ID 不存在或入口配置错误时返回 2。

维护时优先更新已有断言和夹具。新增入口需保证模块列表与 `entry.sources` 对应，替代项需有可达且无环的 `replaced_by`。真实设备、发布包、历史回放与合成样本要分别记录。
