#!/usr/bin/env python3
"""
Builds the Android APK without Gradle.

Everything here is a direct call to the SDK tools that Gradle would otherwise
drive: aapt2 to link the manifest and resources, clang (NDK) to produce one
shared object per ABI, zipalign to page-align them, and apksigner to sign.

Usage:  python build_apk.py [--abis arm64-v8a,armeabi-v7a,x86_64] [--jobs 4]
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import zipfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
ADTOOLS = os.path.join(os.path.dirname(WORK), "adtools")
NDK = os.path.join(ADTOOLS, "android-ndk-r27b")
BUILD_TOOLS = os.path.join(ADTOOLS, "android-14")
PLATFORM = os.path.join(ADTOOLS, "android-34", "android.jar")
JDK = os.path.join(ADTOOLS, "jdk-17.0.21.1+2")
LUA = os.path.join(ADTOOLS, "lua-5.3.6", "src")
CORE = os.path.join(HERE, "build", "core")
JNI = os.path.join(HERE, "jni")
OUT = os.path.join(HERE, "build", "apk")
DIST = os.path.join(WORK, "dist")

TOOLCHAIN = os.path.join(NDK, "toolchains", "llvm", "prebuilt", "windows-x86_64")
GLUE = os.path.join(NDK, "sources", "android", "native_app_glue", "android_native_app_glue.c")

API = "21"
APP = "casiocalc"
KEYSTORE = os.path.join(HERE, "release.jks")
KS_PASS = os.environ.get("CASIO_KS_PASS", "casiocalc2024")
KS_ALIAS = os.environ.get("CASIO_KS_ALIAS", "casiocalc")

ABI_TRIPLE = {
    "arm64-v8a": "aarch64-linux-android",
    "armeabi-v7a": "armv7a-linux-androideabi",
    "x86_64": "x86_64-linux-android",
}


def run(cmd, **kw):
    r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", **kw)
    if r.returncode != 0:
        print("FAILED:", " ".join(cmd[:6]), "...")
        print(r.stdout[-4000:])
        print(r.stderr[-8000:])
        raise SystemExit(1)
    return r


def prepare_assets():
    """Pulls the ROM, model script and interface picture out of dist/."""
    models = os.path.join(HERE, "assets", "models")
    for name in ("fx991cnx", "fx991cncw"):
        dst = os.path.join(models, name)
        os.makedirs(dst, exist_ok=True)
        for f in ("model.lua", "rom.bin", "interface.png"):
            src = os.path.join(DIST, name, f)
            if not os.path.exists(src):
                raise SystemExit("missing %s" % src)
            shutil.copy2(src, os.path.join(dst, f))
        print("assets/models/%s: %s" % (name, ", ".join(sorted(os.listdir(dst)))))

    # the skins ship at interface.png resolution, which a phone would have to
    # magnify ~3.7x; bake a higher-resolution copy and scale the sprite table
    # to match so the GPU samples it close to 1:1
    import gen_hires
    gen_hires.bake_all(4)


def sources():
    core = [os.path.join(CORE, f) for f in ("Emulator.cpp", "Logger.cpp", "utils.cpp")]
    for sub in ("Chipset", "Data", "Peripheral"):
        d = os.path.join(CORE, sub)
        core += [os.path.join(d, f) for f in sorted(os.listdir(d)) if f.endswith(".cpp")]
    lua = [os.path.join(LUA, f) for f in sorted(os.listdir(LUA))
           if f.endswith(".c") and f not in ("lua.c", "luac.c", "onelua.c")]
    app = [os.path.join(JNI, "main_android.cpp"),
           os.path.join(JNI, "shim", "sdl_shim.cpp"),
           GLUE]
    return core, lua, app


def build_so(abi):
    cxx = os.path.join(TOOLCHAIN, "bin", "clang++.exe")
    cc = os.path.join(TOOLCHAIN, "bin", "clang.exe")
    target = "--target=%s%s" % (ABI_TRIPLE[abi], API)
    core, lua, app = sources()
    objdir = os.path.join(OUT, "obj", abi)
    os.makedirs(objdir, exist_ok=True)

    incs = ["-I", os.path.join(JNI, "shim"), "-I", CORE, "-I", LUA,
            "-I", os.path.dirname(GLUE)]
    cxxflags = ["-O2", "-fPIC", "-std=c++17", "-DNDEBUG", "-Wno-unused-parameter"] + incs
    cflags = ["-O2", "-fPIC", "-std=c11", "-DNDEBUG", "-Wno-unused-parameter"] + incs

    def compile_one(src):
        obj = os.path.join(objdir, os.path.basename(src) + ".o")
        if os.path.exists(obj) and os.path.getmtime(obj) > os.path.getmtime(src):
            return obj
        if src.endswith(".c"):
            run([cc, target] + cflags + ["-c", src, "-o", obj])
        else:
            run([cxx, target] + cxxflags + ["-c", src, "-o", obj])
        return obj

    all_src = core + lua + app
    with ThreadPoolExecutor(max_workers=max(2, (os.cpu_count() or 4))) as ex:
        objs = list(ex.map(compile_one, all_src))

    so = os.path.join(OUT, "lib", abi, "lib%s.so" % APP)
    os.makedirs(os.path.dirname(so), exist_ok=True)
    run([cxx, target, "-shared", "-o", so] + objs +
        ["-Wl,--no-undefined",
         "-Wl,-z,max-page-size=16384",
         "-Wl,-u,ANativeActivity_onCreate",
         "-static-libstdc++",
         "-landroid", "-llog", "-lEGL", "-lGLESv2", "-lm", "-ldl"])
    print("  %-12s %s  %.1f MB" % (abi, os.path.basename(so), os.path.getsize(so) / 1e6))
    return so


def make_keystore():
    if os.path.exists(KEYSTORE):
        return
    keytool = os.path.join(JDK, "bin", "keytool.exe")
    run([keytool, "-genkeypair", "-keystore", KEYSTORE, "-alias", KS_ALIAS,
         "-keyalg", "RSA", "-keysize", "2048", "-validity", "10000",
         "-storepass", KS_PASS, "-keypass", KS_PASS,
         "-dname", "CN=Casio Calculator, OU=Home, O=zcl, L=Beijing, ST=Beijing, C=CN"])
    print("keystore created")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--abis", default="arm64-v8a,armeabi-v7a,x86_64")
    args = ap.parse_args()
    abis = [a.strip() for a in args.abis.split(",") if a.strip()]

    os.makedirs(OUT, exist_ok=True)
    prepare_assets()

    print("== compile ==")
    for abi in abis:
        build_so(abi)

    print("== aapt2 ==")
    aapt2 = os.path.join(BUILD_TOOLS, "aapt2.exe")
    compiled = os.path.join(OUT, "res.zip")
    run([aapt2, "compile", "--dir", os.path.join(HERE, "res"), "-o", compiled])

    unsigned = os.path.join(OUT, "app.unsigned.apk")
    run([aapt2, "link", "-o", unsigned,
         "-I", PLATFORM,
         "--manifest", os.path.join(HERE, "AndroidManifest.xml"),
         "-A", os.path.join(HERE, "assets"),
         "--min-sdk-version", API,
         "--target-sdk-version", "34",
         "--version-code", "2", "--version-name", "1.0.1",
         compiled])

    # shared objects must be stored, not deflated, so zipalign can page-align
    print("== add .so ==")
    with zipfile.ZipFile(unsigned, "a", zipfile.ZIP_STORED) as z:
        for abi in abis:
            so = os.path.join(OUT, "lib", abi, "lib%s.so" % APP)
            z.write(so, "lib/%s/lib%s.so" % (abi, APP))

    print("== zipalign ==")
    aligned = os.path.join(OUT, "app.aligned.apk")
    run([os.path.join(BUILD_TOOLS, "zipalign.exe"), "-f", "-p", "4", unsigned, aligned])

    print("== sign ==")
    make_keystore()
    signed = os.path.join(OUT, "CasioCalc-1.0.1.apk")
    apksigner = os.path.join(BUILD_TOOLS, "apksigner.bat")
    env = dict(os.environ, JAVA_HOME=JDK, PATH=os.path.join(JDK, "bin") + os.pathsep + os.environ["PATH"])
    run([apksigner, "sign",
         "--ks", KEYSTORE, "--ks-key-alias", KS_ALIAS,
         "--ks-pass", "pass:" + KS_PASS, "--key-pass", "pass:" + KS_PASS,
         "--min-sdk-version", API,
         "--out", signed, aligned], env=env)
    run([apksigner, "verify", "--min-sdk-version", API, "--print-certs", signed], env=env)

    print("== summary ==")
    with zipfile.ZipFile(signed) as z:
        names = z.namelist()
        bad = z.testzip()
        print("entries: %d  testzip: %s  size: %.2f MB"
              % (len(names), bad, os.path.getsize(signed) / 1e6))
        for n in sorted(names):
            if n.endswith(".so") or n in ("AndroidManifest.xml", "resources.arsc"):
                print("  %-42s %8d" % (n, z.getinfo(n).file_size))
    print("APK:", signed)
    return 0


if __name__ == "__main__":
    sys.exit(main())
