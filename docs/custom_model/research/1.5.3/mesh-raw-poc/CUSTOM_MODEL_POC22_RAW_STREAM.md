# 管理员 C9 的原始顶点流

[样本目录](../../INDEX.md) · 游戏基线 1.5.3 · Windows

早期验证只观察了管理员样本中服装部件 C9。托管元数据缺少某个方法的声明，无法单独证明引擎不支持该数据布局。原始样本通过对照已知网格和新建临时网格的可读声明，核对了顶点属性与缓冲区步长。

```text
stream 0   vertexCount * 16   POSITION f32x3 + ENCODEDDATA u32
stream 1   vertexCount * 12   TEXCOORD0 f32x2 + packed snorm8x4
stream 2   vertexCount * 12   BLENDWEIGHTS unorm16x4 + BLENDINDICES u8x4
indices    indexCount * 2     uint16 triangle list
```

这里保留的是旧实验数据布局。对照时分别检查每项的语义、格式、维度、所属流、缓冲区数量和步长。顶点数量一致不足以证明两个声明可互换，读回声明一致也不等于角色在所有动作下渲染正确。骨骼和部件数量见[管理员样本](../endmin-casualwear/CUSTOM_MODEL_RUNTIME_VALIDATION_ENDMIN.md)。
