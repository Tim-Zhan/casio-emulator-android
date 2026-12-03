# 安卓端卡西欧模拟器（fx-991CN X / fx-991CN CW）

**安卓手机上的卡西欧科学计算器模拟器**。一部手机只显示一台计算器，顶部一键在 `fx-991CN X` 和 `fx-991CN CW` 之间切换。内置卡西欧官方 ROM，逐周期执行原厂固件，显示和电脑端完全一致 —— 不重写计算逻辑，不画假界面。

> 关键词：安卓端卡西欧模拟器 · 卡西欧模拟器安卓版 · 手机卡西欧模拟器 · 卡西欧计算器模拟器 APK · fx-991CN X 安卓 · fx-991CN CW 安卓 · 991CNX 模拟器 · 991CNCW 模拟器 · Casio emulator for Android · 卡西欧仿真器手机版

<p align="center">
  <img src="docs/android_cnx_1080.png" width="30%" alt="安卓端 fx-991CN X 卡西欧模拟器">
  <img src="docs/android_cncw_1080.png" width="30%" alt="安卓端 fx-991CN CW 卡西欧模拟器">
  <img src="docs/android_tablet_1200.png" width="30%" alt="平板端的卡西欧模拟器">
</p>

---

## 为什么要用官方 ROM

市面上很多"计算器 App"是自己重写的一套表达式求值器，界面上画一个像卡西欧的样子。这类 App 的共同问题是：某些函数结果和真机不一致、菜单结构对不上、`SHIFT` 第二功能缺失、分数与小数转换行为不同。

本项目的做法相反：**把卡西欧官方固件（`rom.bin`）跑起来**。CPU、内存管理、液晶控制器、键盘矩阵全部由模拟层逐周期驱动，屏幕上每一位数字都是 ROM 里原本那段代码执行的结果。因此：

- 全部功能可用：`SHIFT` / `ALPHA` / `SOLVE` / `CALC` / `TABLE` / 复数 / 方程 / 不等式 / 统计 / 分布 / 单位换算 / 进制转换
- 运算行为与真机一致，包括进位、精度、显示位数、错误提示
- 两台机型的差异是真实的：CN X 与 CN CW 是两套不同的固件、两套不同的键盘布局

## 功能

- **单机显示 + 一键切换** —— 手机屏幕放两台会太小，所以一次只显示一台；点顶部标签即可在 `fx-991CN X` / `fx-991CN CW` 之间切换，切换后原机型状态保留在自己的引擎里
- **官方 ROM** —— 内置两份原机固件镜像，不做算法级重写
- **无花屏** —— 与电脑端共用同一套渲染代码路径，逐像素比对验证（见下文「显示一致性」）
- **触摸操作** —— 手指点按键即可输入，按下去有按压反馈；短按是一次按键，长按 0.55 秒表示锁定（相当于按住不放）
- **自适应布局** —— 竖屏 / 横屏 / 平板全部适配，计算器等比缩放并居中，任何分辨率下都不会被裁切
- **全屏沉浸** —— 隐藏状态栏与导航栏，不做挖孔避让，画面完整
- **三 ABI** —— `arm64-v8a` / `armeabi-v7a` / `x86_64`，新手机、老手机、模拟器都能装

## 下载与安装

到 [Releases](../../releases) 页面下载 `CasioCalc-1.0.0.apk`（6.1 MB）。

- 系统要求：Android 5.0（API 21）及以上
- 安装时系统会提示"未知来源应用"，选择允许即可（APK 使用自签名证书，未上架应用商店）
- 校验值（SHA-256）：`d5894e936f4372634ca1daf72cb2b4fd2a0634b914c8997fb7fe082cc8f5b3f1`

```
包名     com.zcl.casiocalc
版本     1.0.0 (versionCode 1)
体积     6.12 MB
ABI      arm64-v8a, armeabi-v7a, x86_64
minSdk   21      targetSdk 34
```

## 怎么用

| 操作 | 效果 |
|---|---|
| 点击计算器按键 | 输入该键 |
| 长按按键 0.55 秒 | 锁定该键（相当于按住不放） |
| 点击顶部「fx-991CN X」 | 切换到 CN X |
| 点击顶部「fx-991CN CW」 | 切换到 CN CW |

首次启动会把 ROM 与界面素材释放到应用私有目录，大约需要一两秒；之后每次启动都是秒开。

## 显示一致性

"和电脑端一样、不花屏"不是靠肉眼判断，而是有自动化比对：

- 安卓端与 Windows 端**编译的是同一批翻译单元**（同一套模拟核心 + 同一套渲染实现），唯一差别是最后的显示后端（安卓走 GLES，Windows 走 GDI）
- `src/` 下的无头验证器（`headless_main.cpp`）用同一套代码在桌面上出图，再和真实 Windows 版窗口的 GDI 截图逐像素比对
- 实测结果：CN X 首屏差异 **0.02%**、CW 首屏 **0.00%**、静置 10 秒 **0.00%**，单通道最大偏差 1（即肉眼不可见的舍入误差）
- 液晶对比度：把 Windows 版出厂的两处校正常量一并移植到安卓，CN CW 不再出现"淡到看不清"的灰字

## 从源码构建

不需要 Gradle、不需要 Android Studio。整套构建是一条 Python 脚本，直接调 NDK 的 clang。

```bash
# 1. 准备工具链（约 1.2 GB）
#    Android NDK r27b、build-tools 34、platform-34、JDK 17，解压到 adtools/

# 2. 取模拟核心源码
git clone https://github.com/casiosoft/CasioEmuNeo.git
#    把 emulator/ 目录放到 build 输入位置

# 3. 移植核心（替换调试器依赖、修正 GCC 专有写法、移植液晶校正常量）
python src/port_core.py

# 4. 生成 UI 素材（顶部标签、提示气泡、启动图标）
python src/gen_assets.py

# 5. 编译 + 打包 + 对齐 + 签名
python src/build_apk.py
```

`build_apk.py` 做的事：`aapt2 compile` → `aapt2 link -A assets` → 编译三个 ABI 的 `.so` → 用 `ZIP_STORED` 追加 `lib/<abi>/libcasiocalc.so` → `zipalign -p 4` → `apksigner sign`。

源码结构：

```
src/
├── AndroidManifest.xml        NativeActivity，无 Java 代码
├── build_apk.py               无 Gradle 构建脚本
├── port_core.py               把上游核心移植到 clang/NDK
├── gen_assets.py              烘焙 UI 素材
├── build_headless.sh          桌面无头验证器（用于逐像素比对）
├── res/                       主题与启动图标
└── jni/
    ├── main_android.cpp       EGL + GLES2 显示、触摸输入、机型切换
    ├── headless_main.cpp      桌面验证器入口（同一套核心 + shim）
    └── shim/
        ├── SDL.h              核心用到的 SDL2 子集声明
        ├── sdl_shim.cpp       软件实现的 SDL 渲染/事件层
        ├── SDL_image.h        IMG_Load（stb_image 实现）
        ├── imgui.h            Dear ImGui 空壳（核心的头文件需要）
        └── stb_image.h        PNG 解码
```

## 技术要点

**为什么能"不重写"就跑在安卓上？**
上游核心依赖 SDL2 做窗口与贴图。安卓上没有 SDL，所以手写了一层 SDL 兼容层（`sdl_shim.cpp`），实现核心实际调用到的那六十来个符号：`SDL_CreateWindow`、`SDL_CreateRenderer`、`SDL_RenderCopy`（含颜色调制与 alpha 混合）、`SDL_SetRenderTarget`、`SDL_CreateTextureFromSurface`、`SDL_PushEvent`、`SDL_GetKeyFromName` 等。混合公式与 SDL 逐位对齐：

```
a = (src >> 24) * texAlpha / 255
r = R * texColorR / 255
out = (s * a + d * (255 - a) + 127) / 255
```

这样一来，**核心源码一行不改**就能同时编出 Windows 版和安卓版，两条产线的画面自然一致。

**机型切换怎么做的？**
核心是全局状态的（ROM、输入、Lua 脚本都挂在全局），所以切换机型 = 销毁 `casioemu::Emulator` 再按新型号重建，和电脑端重启引擎等价。重建期间会先保存设置，重建后按新型号的 `interface.png` 尺寸（284×597 / 284×562）重新计算布局。

**按键为什么要按 60 毫秒？**
ROM 的键盘扫描周期是固定的，按下时间过短会被扫描错过。实测 15 ms 会被丢弃，60 ms 起稳定识别。所以短按的抬手事件会延迟到按下后 90 ms 才发出，保证每次点击都被识别成一次完整按键。

## 相关项目

- **[casio-emulator-desktop](https://github.com/Tim-Zhan/casio-emulator-desktop)** —— 电脑端卡西欧模拟器：Windows 上双计算器同屏，fx-991CN X 与 fx-991CN CW 左右并排同时可用

## 许可

本仓库的宿主与兼容层代码以 MIT 许可发布（见 [LICENSE](LICENSE)）；模拟核心 CasioEmuNeo 遵循 LGPL-2.1；卡西欧 ROM 与界面素材版权归卡西欧计算机株式会社所有，仅供学习研究。详见 [THIRD-PARTY.md](THIRD-PARTY.md)。

---

<sub>搜索关键词：安卓端卡西欧模拟器，卡西欧模拟器安卓版下载，手机卡西欧计算器，卡西欧计算器模拟器 apk，fx-991CN X 安卓版，fx-991CN CW 安卓版，991CNX 模拟器，991CNCW 模拟器，CLASSWIZ 模拟器，卡西欧仿真器，Casio calculator emulator Android APK</sub>
