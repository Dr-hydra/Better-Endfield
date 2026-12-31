# 角色资料与运行时历史样本

[模型文档](../INDEX.md) · [版本研究](../../research/INDEX.md) · [角色资料解析器](../CUSTOM_MODEL_NATIVE_PARSER.md)

这些记录用于解释角色目录中的 `evidence` 和旧资源的来源。对应版本是采样时的游戏基线，不能从样本外推当前格式或其他平台的支持范围。

| 样本 | 能说明什么 |
| --- | --- |
| [1.5.3 角色资源采集](1.5.3/runtime-probes/CUSTOM_MODEL_RUNTIME_SWEEP.md) | 世界与详情模型分别记录，区分直接观测和依据共同资源复用 |
| [1.5.3 原生身份核对](1.5.3/bem-character-catalog/BEM_EFMI_IDENTITIES.md) | 旧版部件和纹理对应关系、验证范围及上游来源 |
| [管理员部件样本](1.5.3/endmin-casualwear/CUSTOM_MODEL_RUNTIME_VALIDATION_ENDMIN.md)与[顶点流样本](1.5.3/mesh-raw-poc/CUSTOM_MODEL_POC22_RAW_STREAM.md) | 验证实际渲染器、网格声明、绘制范围及顶点流布局 |
| [噗切娜资料](1.5.3/purrche-catalog/CUSTOM_MODEL_PURRCHE.md) | 同一个角色跨资源根的等价性和多子网格例外 |
| [资源交付](1.5.3/resource-delivery/CUSTOM_MODEL_RESOURCE_RELEASE_CALL_CHAIN.md)与[LOD 对照](1.5.3/resource-delivery/CUSTOM_MODEL_RESOURCE_AB_VALIDATION.md) | 同步交付、重复观察、资源复用和未证实的故障原因 |
| [Windows 1.6.3 与 Android 1.6.4 核对](1.6.3/bem-chain-audit/BEM_CHAIN_AUDIT.md) | 两端实测与离线证据的不同范围 |

## 解释旧版适配结果

- **同名与同形状**。资源根、角色、平台、LOD、网格名、索引数、骨骼顺序和材质槽应分别记录。只匹配到同名对象或相同索引数不足以证明是同一个目标。收藏目录中的身份只对其所记录的输入负责。
- **兼容修复**。早期昼雪和槽位适配研究表明，找出可选来源只是第一步，还需通过调用方对候选的完整校验。已有槽位与缺失槽位要分别核对，不能把相邻 LOD 或同角色的其他资源视为无条件替代。
- **阴影与克隆**。Windows 样本中的可见网格和桌面阴影代理具有独立归属。矩阵不同不一定表示来自不同角色。复现时记录资源根、骨骼归属、缓存代次和克隆目标，检查应用、切换失败与恢复原版三个阶段。Android 需要自己的证据。
- **移动设备**。[纹理问题 #25](https://github.com/Dr-hydra/Better-Endfield/issues/25) 提示应分开检查 GPU 格式支持、纹理驻留预算与实际模型 LOD。应用导入成功只说明文件能通过导入检查。

涉及具体角色和版本的原始资料见[模型研究目录](../../../research/custom_model/)。角色创作应从[创作者指南](../BEM_CREATOR_GUIDE.md)进入。
