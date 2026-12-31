# 大世界角色分步重载归档

这里的 `model_owner_reload.inc` 是提交 `9b7de4ac` 中同名文件的完整副本，保留旧调用顺序和跨帧恢复逻辑。它只供查阅，不参与 Windows、Android 构建，也不由兼容模式启用。

旧流程先调用 `BaseModelComponent.RemoveMainPart()`，下一次调度清理对应路径的预制体代理和对象池，再调用无参 `LoadMainModelSync()`。收到新根后通过 `ChangeAnimationConfig` 恢复动画。该路径没有完整处理装备武器的重建。

相关方法声明及测试夹具可从上述提交的 `native/modules/custom_model/module.cpp` 和 `native/tests/custom_model_scene_rebind_tests.inc` 查阅。此文件依赖当时的宿主环境，不能单独编译。

现行实现见[角色重载](../../native/modules/custom_model/model_owner_reload.inc)与[武器恢复](../../native/modules/custom_model/model_weapon_recovery.inc)。UI 原位重绑、原生模板跟踪和旧包格式兼容继续维护。
