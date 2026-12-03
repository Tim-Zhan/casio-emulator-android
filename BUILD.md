# 从源码构建（详细步骤）

本项目的构建**不需要 Gradle、不需要 Android Studio、不需要 Java 源码**。整个 APK 由一条 Python 脚本直接调用 Android SDK/NDK 命令行工具产出。

## 需要准备的东西

全部解压到项目根目录下的 `adtools/`，脚本按这个布局找文件：

| 目录 | 内容 | 获取方式 |
|---|---|---|
| `adtools/android-ndk-r27b` | NDK r27b | https://developer.android.com/ndk/downloads |
| `adtools/android-14` | build-tools 34.0.0 | `sdkmanager "build-tools;34.0.0"` |
| `adtools/android-34/android.jar` | platform 34 | `sdkmanager "platforms;android-34"` |
| `adtools/jdk-17.0.21.1+2` | JDK 17（只用于 apksigner） | https://adoptium.net |
| `adtools/lua-5.3.6/src` | Lua 5.3.6 源码 | https://www.lua.org/ftp/ |

模拟核心源码放在 `build/core/`（或先克隆后由 `port_core.py` 生成）：

```bash
git clone https://github.com/casiosoft/CasioEmuNeo.git
cp -r CasioEmuNeo/emulator build/core
```

ROM 与界面素材放在 `assets/models/<机型>/`：

```
assets/models/fx991cnx/   rom.bin  model.lua  interface.png
assets/models/fx991cncw/  rom.bin  model.lua  interface.png
```

## 三步产出 APK

```bash
python port_core.py     # 移植核心：替换调试器头文件、修正 GCC 专有写法、移植液晶校正常量
python gen_assets.py    # 烘焙顶部标签、提示气泡、启动图标
python build_apk.py     # 编译三 ABI + 链接资源 + 对齐 + 签名
```

产物：`build/apk/CasioCalc-1.0.0.apk`

`build_apk.py` 支持的参数：

```
--abis arm64-v8a,armeabi-v7a,x86_64   只编指定 ABI（默认三个都编）
--jobs 8                              并行编译线程数
```

## 签名

脚本使用 `release.jks` 自签名。**本仓库不包含该文件**，请自行生成：

```bash
keytool -genkeypair -keystore release.jks -alias casiocalc \
        -keyalg RSA -keysize 2048 -validity 10000 \
        -storepass <你的口令> -dname "CN=Casio Calculator, O=Personal, C=CN"
```

口令通过环境变量传入，不写进代码：

```bash
export CASIO_KS_PASS=<你的口令>
export CASIO_KS_ALIAS=casiocalc
python build_apk.py
```

不设环境变量时会退回脚本内的默认值，仅供本地调试。

## 桌面无头验证器（可选）

用来做"安卓画面 vs 电脑端画面"的逐像素比对：

```bash
bash build_headless.sh          # 编出 headless.exe（同一套核心 + 同一套 shim）
./headless.exe                  # 从 stdin 读命令
```

命令：

```
tick N              推进 N 个 tick
tap x y [ms]        在 (x,y) 按下 ms 毫秒（默认 15）
shot out.bin        导出当前帧（int w, int h + BGRX 像素）
quit
```

把 `shot` 出来的图和真实 Windows 版窗口的 GDI 截图比对，差异应低于 1%。

## 已知坑

- **NDK 的 `*-clang++.exe` 是 bash 脚本**，不是真正的可执行文件。在 Windows 上要直接调 `clang++.exe --target=aarch64-linux-android21`
- **`android_native_app_glue.c` 必须按 C 编译**（`clang -std=c11`），用 C++ 编会因为 `calloc` 返回 `void*` 而报错
- **核心里的 `enum Screen<HW>::Sprite : unsigned` 是 GCC 扩展**，clang 不接受，`port_core.py` 会把它改写成 `SpriteSet<HardwareId>` 辅助结构
- **必须带 `-Wl,-z,max-page-size=16384`**，否则在 16 KB 页大小的新设备上装不上
- **`android:extractNativeLibs="true"`** 保证老设备也能加载 `.so`
