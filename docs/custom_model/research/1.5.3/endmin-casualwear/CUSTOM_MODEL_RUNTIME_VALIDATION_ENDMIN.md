# 管理员样本的部件与骨骼对应

[样本目录](../../INDEX.md) · 游戏基线 1.5.3 · Windows

以下为单个早期 EFMI 样本的实测对照。11 个部件的源索引数均能对应到 `Mesh_all/lod0` 下的唯一渲染器，每个原始渲染器只有一个子网格。新角色有重复索引数或多子网格时，应结合资源根、渲染器、网格名、骨架和 LOD 判断。

## 渲染器对应

| EFMI | source hash | `match_index_count` | LOD0 Renderer / Mesh | 原 vertex | bones | bindposes |
|---:|---|---:|---|---:|---:|---:|
| C0 | `638e0992` | 27615 | `S_actor_endminf_hair_01_lod0` | 7900 | 28 | 28 |
| C1 | `4eabed4f` | 9000 | `S_actor_endminf_face_01_lod0` | 1807 | 53 | 53 |
| C2 | `5825df15` | 4524 | `S_actor_endminf_cloth_03_lod0` | 1548 | 1 | 1 |
| C3 | `827a29bc` | 20577 | `S_actor_endminf_cloth_04_lod0` | 7811 | 14 | 14 |
| C4 | `586dadd6` | 1638 | `S_actor_endminf_eyebrow_01_lod0` | 508 | 42 | 42 |
| C5 | `fa04a7b6` | 16524 | `S_actor_endminf_body_01_lod0` | 3424 | 44 | 44 |
| C6 | `b1f947ec` | 117 | `S_actor_endminf_cloth_05_lod0` | 40 | 1 | 1 |
| C7 | `57f73db4` | 1386 | `S_actor_endminf_iris_01_lod0` | 276 | 6 | 6 |
| C8 | `ca67e19e` | 90 | `S_actor_endminf_eyeshadow_01_lod0` | 34 | 21 | 21 |
| C9 | `9cd919fa` | 101994 | `S_actor_endminf_cloth_01_lod0` | 27314 | 156 | 156 |
| C10 | `316571b5` | 2286 | `S_actor_endminf_cloth_02_lod0` | 470 | 29 | 29 |

C10 有来源身份但没有自定义顶点或索引，样本通过隐藏原始渲染器实现该效果。C9 的自定义索引缓冲包含 7 个绘制区间。这些区间描述自定义几何的分段，无法用来推算原网格的子网格数量。

## 骨骼索引

| Component | VB2 模式 | 自定义 vertex | EFMI 使用 bone index | 最大 index | Runtime `bones.Length` |
|---:|---|---:|---:|---:|---:|
| C0 | weighted | 7911 | 28 个 | 27 | 28 |
| C1 | weighted | 1807 | 53 个 | 52 | 53 |
| C2 | rigid-index | 1548 | `{0}` | 0 | 1 |
| C3 | weighted | 2639 | 9 个（子集） | 13 | 14 |
| C4 | weighted | 508 | 42 个 | 41 | 42 |
| C5 | weighted | 3490 | 44 个 | 43 | 44 |
| C6 | rigid-index | 41 | `{0}` | 0 | 1 |
| C7 | rigid-index | 276 | 6 个 | 5 | 6 |
| C8 | weighted | 34 | 21 个 | 20 | 21 |
| C9 | weighted | 12873 | 62 个（稀疏子集） | **155** | **156** |
| C10 | no custom geometry | 0 | - | - | 29 |

C9 使用了 62 个骨骼索引，最大值为 155，目标渲染器有 156 根骨骼。稀疏索引必须按目标骨骼顺序解释，不能直接压缩成 0 到 61。部分低精度层次还会复用位置流和索引缓冲，只替换其他顶点流。相关布局见[原始流样本](../mesh-raw-poc/CUSTOM_MODEL_POC22_RAW_STREAM.md)。
