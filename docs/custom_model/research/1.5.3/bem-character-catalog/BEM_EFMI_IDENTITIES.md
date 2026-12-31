# EFMI 部件与纹理身份核对

[样本目录](../../INDEX.md) · 游戏基线 1.5.3 · Windows

BEM Tools 1.1.3 的来源快照为 `2954fa80-23c1-1579-2b22-4ecfd6d70418`。当时的 32 个角色共获得 360 个完整单子网格入口和 1,181 项角色内纹理对应关系。10 个多子网格部件未纳入自动入口表。

## 算法及证据

标准 ComponentN 模板使用原 `ib_hash`。EFMI 默认启用 region hashing，XXMI 对绘制区域内的原始索引字节计算 CRC32C；此身份不包含 Buffer 创建描述符。当前只批准首偏移为零、基顶点为零、完整覆盖一个子网格的情况。

纹理采用 `texture_hash=0` 的数据算法再追加 44 字节 `D3D11_TEXTURE2D_DESC`。固定政策为原始完整 mip 链、类型化格式、单层 Texture2D、DEFAULT usage、SRV bind，无 MSAA/CPU/misc 标志。对紧密排列的原始 mip0，数据长度取 `min(width*height, mip0_bytes)`；色彩空间由序列化字段读取，同时检查运行时 GraphicsFormat 和尺寸属于原 mip 链。不会用 `_D` 等文件名后缀推断 sRGB。

该描述符政策由管理员 22 项已审阅纹理身份一致性验证支撑，不宣称所有 GPU 创建方式等价。低分辨率驻留链、不同纹理 hash 模式、动态生成纹理、非上述描述符可能产生不同身份；工具不枚举描述符碰撞来强行放行。

官方代码来源：

- [EFMI ComponentN 模板](https://github.com/SpectrumQT/EFMI-Tools/blob/eaa903624529e4cff93fa5c6cf999b3d44d40eff/efmi-tools/templates/mod.ini.j2)
- [EFMI 配置](https://github.com/SpectrumQT/EFMI-Package/blob/3cc2f4b89e791983484ac00ad5a3e15779957350/EFMI/d3dx.ini)
- [XXMI 区域和纹理 hash 算法](https://github.com/SpectrumQT/XXMI-Libs-Package/blob/43e5c9b16f12526f3dbf65355cc2b8f4f3e69138/DirectX11/ResourceHash.cpp)
- [Unity GraphicsFormat 枚举](https://github.com/Unity-Technologies/UnityCsReference/blob/master/Runtime/Export/Graphics/GraphicsEnums.cs)

这里计算的是请求补全的原游戏资源标识，没有计算交付产物哈希。

合成入口测试验证了角色识别和几何准备。真实游戏运行仍依赖实际包、材质与平台条件，详见[采样覆盖范围](../runtime-probes/CUSTOM_MODEL_RUNTIME_SWEEP.md)。
