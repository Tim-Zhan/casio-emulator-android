# 卡西欧计算器手机版 · fx-991CN X 与 fx-991CN CW

手机上的卡西欧科学计算器，装好即用，不用开浏览器。支持两台机型，都运行卡西欧原版 ROM。主要是给**上海的高中生**准备的：作业天天要用计算器，忘带的时候能顶一下。

| 机型 | 特征 |
|---|---|
| **fx-991CN X** | 经典布局，图标菜单 |
| **fx-991CN CW** | 圆形按键，列表菜单 |

一次显示一台，点顶部标签即可切换。

**跑的是卡西欧原版 ROM。** 不是照着真机外观仿写的计算器程序，而是直接加载卡西欧官方固件运行——和真机里跑的是同一份程序，所以运算逻辑、菜单层级、光标移动、显示精度都由固件自己决定，跟原机一致。

**是一个装到手机上的应用，不是网页。** 下载 APK 安装，打开就是计算器，全程离线，不申请任何权限，不需要联网加载。

<p align="center">
  <img src="docs/android_cnx_1080.png" width="30%" alt="fx-991CN X">
  <img src="docs/android_cncw_1080.png" width="30%" alt="fx-991CN CW">
  <img src="docs/android_tablet_1200.png" width="30%" alt="平板布局">
</p>

## 为什么做这个

起因是图书馆自习时忘了带计算器，回家取一趟太远。

用手机搜个在线计算器吧，要么功能不全，要么用起来不顺手，按半天出来的不是想要的东西。

对上海学生来说，计算器是日常文具——作业天天要用，高考也允许带进考场。所以忘带一次，可能整晚的题都写不下去。

手机本来就在口袋里，所以做了这个手机版：打开就是一台真的 fx-991CN X 或 fx-991CN CW，按键位置和功能菜单跟课堂上那台一样。

## 用在哪里

**图书馆、自习室。** 忘带计算器、或者手边只有手机的时候，掏出来就能算。功能和真机一样全——`SHIFT` 菜单、`SOLVE`、`CALC`、`TABLE`、复数、方程、不等式、统计、单位换算都在，不用为了某个功能临时换工具。

**写作业对答案。** 竖屏横屏都能用，没网也能跑，不占后台，算完直接退出。

## 功能

- **全部功能可用** —— `SHIFT` / `ALPHA` / `SOLVE` / `CALC` / `TABLE`、复数、方程、不等式、统计、分布、单位换算、进制转换
- **触摸操作** —— 点按按键输入，长按 0.55 秒锁定该键
- **自适应布局** —— 竖屏、横屏、平板均等比缩放居中，不裁切
- **全屏沉浸** —— 隐藏状态栏与导航栏
- **三 ABI** —— `arm64-v8a` / `armeabi-v7a` / `x86_64`

## 下载与安装

到 [Releases](../../releases) 页面下载 `CasioCalc-1.0.1.apk`（7.6 MB）。

安装时系统会提示"未知来源应用"，允许即可（APK 使用自签名证书，未上架应用商店）。

```
包名      com.zcl.casiocalc
版本      1.0.1 (versionCode 2)
体积      7.62 MB
ABI       arm64-v8a, armeabi-v7a, x86_64
系统要求  Android 5.0 (API 21) 及以上
SHA-256   723751ee66880e3cff631eb6b3880214fae13995169b0cbf8c6e96c7c4e6694e
```

## 使用方法

| 操作 | 效果 |
|---|---|
| 点击计算器按键 | 输入该键 |
| 长按按键 0.55 秒 | 锁定该键（相当于按住不放） |
| 点击顶部「fx-991CN X」 | 切换到 CN X |
| 点击顶部「fx-991CN CW」 | 切换到 CN CW |

首次启动会把固件与界面素材释放到应用私有目录，约需一两秒；之后每次启动都是秒开。

## 常见问题

**切换机型后之前的计算还在吗？**
不在。切换相当于换一台机器，会重新开机。需要保留中间结果请先记下来。

**按键点了没反应？**
点按时间过短可能被键盘扫描漏掉，正常点一下即可。如果要按住不放（例如连续翻列表），按住 0.55 秒进入锁定状态。

**能不能同时显示两台？**
不能。手机屏幕并排放两台，按键会小到点不准，所以只做单台显示加切换。需要同时看两台请用 Windows 版，见下方相关项目。

**需要联网吗？**
不需要。全部离线运行，不申请任何权限。

**iPhone 能用吗？**
没有做 iOS 版。这个安装包是安卓（Android）的 APK，苹果手机装不了。

**和网上那些网页版计算器有什么区别？**
网页版一般是按外观仿画的界面，按 1+2 出来一个 3，看着像，但菜单层级、光标移动、循环小数、单位换算这些细节对不上。这里跑的是卡西欧原厂固件本身，这些行为是固件自己算出来的。

## 技术说明

**显示后端**：`NativeActivity` + EGL 1.4 + GLES 2.0，每帧用 `glTexSubImage2D` 上传模拟器输出的帧缓冲，由 GPU 等比缩放到屏幕。

**SDL 兼容层**：模拟核心原本依赖 SDL2 做窗口与贴图。Android 上没有 SDL，因此按核心实际引用到的符号子集手写了一层兼容实现（`src/jni/shim/`），包含 `SDL_CreateWindow`、`SDL_CreateRenderer`、`SDL_RenderCopy`（含颜色调制与 alpha 混合）、`SDL_SetRenderTarget`、`SDL_CreateTextureFromSurface`、`SDL_PushEvent`、`SDL_GetKeyFromName` 等。混合公式与 SDL 保持一致：

```
a   = (src >> 24) * texAlpha / 255
r   = R * texColorR / 255
out = (s * a + d * (255 - a) + 127) / 255
```

核心的帧缓冲格式是 `0xAARRGGBB`，而 GL 的 `GL_RGBA` 按 R 在前的字节顺序解释，直接上传会红蓝互换，因此片元着色器里做一次通道重排。

**机型切换**：核心的 ROM、输入、Lua 脚本都挂在全局状态上，所以切换机型是销毁 `casioemu::Emulator` 再按新型号重建。重建后按该机型 `interface.png` 的尺寸（1228×2460 / 1136×2300）重新计算布局。

**皮肤素材**：原始皮肤只有 284 px 宽，手机上要放大近 4 倍，字形发虚。构建时用 Lanczos 预放大 4 倍并做一次轻度锐化，同时把 `model.lua` 里全部 `rsd_*` 与按键矩形同比放大，GPU 采样回到接近 1:1，液晶点阵成为整数像素块。

**按键时序**：ROM 的键盘扫描周期固定，按下时间过短会被漏掉（实测 15 ms 不可靠，60 ms 起稳定）。因此短按的抬手事件延迟到按下后 90 ms 发出，保证每次点按都被识别为一次完整按键。

## 从源码构建

不需要 Gradle 与 Android Studio，构建由一条 Python 脚本直接调用 NDK 完成。工具链准备、三步构建、签名与常见坑见 **[BUILD.md](BUILD.md)**。

```
src/
├── AndroidManifest.xml        NativeActivity，无 Java 代码
├── build_apk.py               aapt2 → clang → 打包 → zipalign → apksigner
├── port_core.py               把上游核心移植到 clang/NDK
├── gen_assets.py              烘焙 UI 素材与启动图标
├── build_headless.sh          桌面无头渲染器（调试与出图用）
├── res/                       主题与启动图标
└── jni/
    ├── main_android.cpp       EGL + GLES2 显示、触摸输入、机型切换
    ├── headless_main.cpp      桌面渲染器入口
    └── shim/                  SDL2 兼容层、PNG 解码、ImGui 空壳
```

## 相关项目

- **[casio-emulator-desktop](https://github.com/Tim-Zhan/casio-emulator-desktop)** —— Windows 版，fx-991CN X 与 fx-991CN CW 左右并排同时使用

## 许可

宿主与兼容层代码以 MIT 许可发布（见 [LICENSE](LICENSE)）。模拟核心 CasioEmuNeo 遵循 LGPL-2.1；卡西欧 ROM、机型脚本与键盘素材版权归卡西欧计算机株式会社所有，仅供学习与研究使用。详见 [THIRD-PARTY.md](THIRD-PARTY.md)。

