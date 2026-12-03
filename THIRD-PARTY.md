# 第三方组件与版权说明

## 1. CasioEmuNeo — 模拟核心

- 来源：https://github.com/casiosoft/CasioEmuNeo
- 许可：GNU Lesser General Public License v2.1
- 用途：CPU、内存管理单元、液晶控制器、键盘矩阵与外设的指令级模拟
- 本项目对核心的改动仅限于使其能被 NDK 的 clang 编译：
  1. 替换 `../Gui/*` 调试器头文件引用为一个空壳头（调试器不参与安卓版）
  2. 把 GCC 专有的成员枚举特化 `enum Screen<HW>::Sprite : unsigned` 改写为 `SpriteSet<HardwareId>` 辅助结构
  3. 移植 Windows 发行版中已有的两处液晶对比度校正常量

  ROM 载入、CPU 时序、MMU、液晶扫描与键盘扫描逻辑均保持上游原样。
- LGPL-2.1 全文：https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html

## 2. 卡西欧 ROM 与界面素材

- `rom.bin` —— 卡西欧 fx-991CN X / fx-991CN CW 的原机固件镜像
- `model.lua`、`interface.png` —— 配套的机型描述脚本与键盘界面图
- `CASIO`、`CLASSWIZ`、`fx-991CN X`、`fx-991CN CW` 为卡西欧计算机株式会社的商标

上述文件版权归 **CASIO Computer Co., Ltd.** 所有。本项目不主张任何权利，仅以学习、研究与个人怀旧为目的随模拟器提供，禁止商业使用。若权利人要求移除，请开 issue，我们会立即删除。

## 3. SDL2 / SDL2_image（仅头文件接口，无链接）

- 许可：zlib
- 本项目不链接 SDL 库，而是按核心实际调用的符号子集自行实现了兼容层（`src/jni/shim/`）。接口名称与语义沿用 SDL2，以保持核心源码零改动。

## 4. stb_image

- 来源：https://github.com/nothings/stb
- 许可：MIT / Public Domain
- 用途：PNG 解码（`interface.png` 等界面素材）

## 5. Lua

- 来源：https://www.lua.org
- 许可：MIT
- 用途：执行机型描述脚本 `model.lua`

## 6. android_native_app_glue

- 来源：Android NDK
- 许可：Apache License 2.0
- 用途：NativeActivity 生命周期与输入事件分发

## 7. 本项目自有代码

`src/jni/main_android.cpp`（EGL/GLES 显示、触摸、机型切换）、`src/jni/shim/`（SDL 兼容层）、`src/jni/headless_main.cpp`（验证器）、`src/*.py`（构建脚本）由本项目编写，以 MIT 许可发布，详见 [LICENSE](LICENSE)。
