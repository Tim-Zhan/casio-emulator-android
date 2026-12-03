/*
 * Android host for the CasioEmuNeo core.
 *
 * The emulator itself is upstream code running an unmodified Casio ROM; this
 * file only does what the Windows host does with a window and a mouse:
 *
 *   - draws the finished 284x597 frame the core produces, scaled to fit the
 *     screen, with a small caption bar to pick fx-991CN X or fx-991CN CW;
 *   - turns a finger press into the same mouse event the desktop build sends,
 *     so the key matrix, the ghosting logic and the "2nd" behaviour are all
 *     whatever the original engine does;
 *   - swaps models by tearing the core down and building it again, exactly
 *     like restarting the desktop engine for the other calculator.
 *
 * Nothing about the calculator - ROM, CPU, LCD timing, contrast - is
 * reimplemented here.
 */
#include <android_native_app_glue.h>
#include <android/log.h>
#include <android/asset_manager.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Emulator.hpp"
#include "SDL.h"

#define LOG_TAG "CasioCalc"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace
{
	const char *kModelDir[2] = { "fx991cnx", "fx991cncw" };
	const char *kModelName[2] = { "fx-991CN X", "fx-991CN CW" };
	const char *kAssetFiles[3] = { "model.lua", "rom.bin", "interface.png" };

	/* ------------------------------------------------------------ shaders */

	const char *kVertSrc =
		"attribute vec2 aPos;\n"
		"attribute vec2 aUV;\n"
		"varying vec2 vUV;\n"
		"void main() {\n"
		"    vUV = aUV;\n"
		"    gl_Position = vec4(aPos, 0.0, 1.0);\n"
		"}\n";

	/* uSwizzle swaps R and B: the core hands us 0xAARRGGBB words, which sit in
	 * memory as B,G,R,A. Sampling them as RGBA and swapping in the shader costs
	 * nothing, while a CPU-side conversion would touch 170k pixels per frame. */
	const char *kFragSrc =
		"precision mediump float;\n"
		"varying vec2 vUV;\n"
		"uniform sampler2D uTex;\n"
		"uniform vec4 uColor;\n"
		"uniform float uSwizzle;\n"
		"void main() {\n"
		"    vec4 c = texture2D(uTex, vUV);\n"
		"    if (uSwizzle > 0.5) c = vec4(c.b, c.g, c.r, 1.0);\n"
		"    gl_FragColor = c * uColor;\n"
		"}\n";

	struct Vertex { float x, y, u, v; };

	GLuint compile(GLenum type, const char *src)
	{
		GLuint s = glCreateShader(type);
		glShaderSource(s, 1, &src, nullptr);
		glCompileShader(s);
		GLint ok = 0;
		glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
		if (!ok)
		{
			char log[512];
			glGetShaderInfoLog(s, sizeof(log), nullptr, log);
			LOGE("shader: %s", log);
		}
		return s;
	}

	/* -------------------------------------------------------------- state */

	struct App
	{
		android_app *android = nullptr;
		std::string dataDir;

		EGLDisplay dpy = EGL_NO_DISPLAY;
		EGLSurface surface = EGL_NO_SURFACE;
		EGLContext ctx = EGL_NO_CONTEXT;
		int winW = 0, winH = 0;
		float density = 2.0f;

		GLuint prog = 0;
		GLint aPos = -1, aUV = -1, uTex = -1, uColor = -1, uSwizzle = -1;
		GLuint whiteTex = 0;
		GLuint calcTex = 0;
		GLuint tabTex[2] = { 0, 0 };
		int tabW[2] = { 1, 1 }, tabH[2] = { 1, 1 };
		GLuint hintTex = 0;
		int hintW = 1, hintH = 1;
		GLuint loadTex = 0;
		int loadW = 1, loadH = 1;

		std::map<std::string, std::string> args;
		std::unique_ptr<casioemu::Emulator> emu;
		int model = 0;
		int imgW = 0, imgH = 0;
		bool coreReady = false;

		/* layout, recomputed whenever the surface size changes */
		float barH = 0.0f;
		float calcX = 0, calcY = 0, calcW = 0, calcH = 0;

		/* input */
		bool touching = false;
		bool longFired = false;
		double downAt = 0;
		int downX = 0, downY = 0;
		bool releasePending = false;
		double releaseAt = 0;

		/* a model switch is requested by the input callback and carried out by
		 * the main loop, so no emulator is torn down underneath a handler */
		int pendingModel = -1;
		bool busy = false;

		bool paused = false;
		double hintUntil = 0;
	};

	std::vector<Uint32> g_frame;      /* ARGB, straight out of the shim */

	double now_seconds()
	{
		struct timespec ts;
		clock_gettime(CLOCK_MONOTONIC, &ts);
		return ts.tv_sec + ts.tv_nsec / 1e9;
	}

	/* ---------------------------------------------------------- EGL setup */

	bool egl_init(App &a)
	{
		if (a.dpy != EGL_NO_DISPLAY) return true;

		a.dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
		if (a.dpy == EGL_NO_DISPLAY) { LOGE("no EGL display"); return false; }
		if (!eglInitialize(a.dpy, nullptr, nullptr)) { LOGE("eglInitialize failed"); return false; }

		const EGLint cfgAttr[] = {
			EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
			EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
			EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
			EGL_NONE
		};
		EGLConfig cfg;
		EGLint count = 0;
		if (!eglChooseConfig(a.dpy, cfgAttr, &cfg, 1, &count) || count < 1)
		{
			LOGE("no EGL config");
			return false;
		}

		EGLint fmt;
		eglGetConfigAttrib(a.dpy, cfg, EGL_NATIVE_VISUAL_ID, &fmt);
		ANativeWindow_setBuffersGeometry(a.android->window, 0, 0, fmt);

		a.surface = eglCreateWindowSurface(a.dpy, cfg, a.android->window, nullptr);
		if (a.surface == EGL_NO_SURFACE) { LOGE("eglCreateWindowSurface failed"); return false; }

		const EGLint ctxAttr[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
		a.ctx = eglCreateContext(a.dpy, cfg, EGL_NO_CONTEXT, ctxAttr);
		if (a.ctx == EGL_NO_CONTEXT) { LOGE("eglCreateContext failed"); return false; }

		if (!eglMakeCurrent(a.dpy, a.surface, a.surface, a.ctx))
		{
			LOGE("eglMakeCurrent failed");
			return false;
		}

		eglQuerySurface(a.dpy, a.surface, EGL_WIDTH, &a.winW);
		eglQuerySurface(a.dpy, a.surface, EGL_HEIGHT, &a.winH);
		LOGI("surface %dx%d", a.winW, a.winH);

		a.prog = glCreateProgram();
		glAttachShader(a.prog, compile(GL_VERTEX_SHADER, kVertSrc));
		glAttachShader(a.prog, compile(GL_FRAGMENT_SHADER, kFragSrc));
		glBindAttribLocation(a.prog, 0, "aPos");
		glBindAttribLocation(a.prog, 1, "aUV");
		glLinkProgram(a.prog);

		GLint linked = 0;
		glGetProgramiv(a.prog, GL_LINK_STATUS, &linked);
		if (!linked)
		{
			char log[512];
			glGetProgramInfoLog(a.prog, sizeof(log), nullptr, log);
			LOGE("link: %s", log);
			return false;
		}
		a.aPos = glGetAttribLocation(a.prog, "aPos");
		a.aUV = glGetAttribLocation(a.prog, "aUV");
		a.uTex = glGetUniformLocation(a.prog, "uTex");
		a.uColor = glGetUniformLocation(a.prog, "uColor");
		a.uSwizzle = glGetUniformLocation(a.prog, "uSwizzle");

		unsigned char px[4] = { 255, 255, 255, 255 };
		glGenTextures(1, &a.whiteTex);
		glBindTexture(GL_TEXTURE_2D, a.whiteTex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);

		return true;
	}

	void egl_term(App &a)
	{
		if (a.prog) { glDeleteProgram(a.prog); a.prog = 0; }
		if (a.whiteTex) { glDeleteTextures(1, &a.whiteTex); a.whiteTex = 0; }
		if (a.calcTex) { glDeleteTextures(1, &a.calcTex); a.calcTex = 0; }
		for (int i = 0; i < 2; ++i)
			if (a.tabTex[i]) { glDeleteTextures(1, &a.tabTex[i]); a.tabTex[i] = 0; }
		if (a.hintTex) { glDeleteTextures(1, &a.hintTex); a.hintTex = 0; }
		if (a.loadTex) { glDeleteTextures(1, &a.loadTex); a.loadTex = 0; }

		if (a.dpy != EGL_NO_DISPLAY)
		{
			eglMakeCurrent(a.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
			if (a.ctx != EGL_NO_CONTEXT) eglDestroyContext(a.dpy, a.ctx);
			if (a.surface != EGL_NO_SURFACE) eglDestroySurface(a.dpy, a.surface);
			eglTerminate(a.dpy);
		}
		a.dpy = EGL_NO_DISPLAY;
		a.surface = EGL_NO_SURFACE;
		a.ctx = EGL_NO_CONTEXT;
	}

	/* -------------------------------------------------------- GL drawing */

	void draw_quad(App &a, float x, float y, float w, float h, GLuint tex,
	               float r, float g, float b, float alpha, bool swizzle)
	{
		if (w <= 0 || h <= 0) return;

		float x0 = x / a.winW * 2.0f - 1.0f;
		float x1 = (x + w) / a.winW * 2.0f - 1.0f;
		float y0 = 1.0f - y / a.winH * 2.0f;
		float y1 = 1.0f - (y + h) / a.winH * 2.0f;

		Vertex v[6] = {
			{ x0, y0, 0.0f, 0.0f }, { x1, y0, 1.0f, 0.0f }, { x0, y1, 0.0f, 1.0f },
			{ x1, y0, 1.0f, 0.0f }, { x1, y1, 1.0f, 1.0f }, { x0, y1, 0.0f, 1.0f }
		};

		glUseProgram(a.prog);
		glBindTexture(GL_TEXTURE_2D, tex);
		glUniform1i(a.uTex, 0);
		glUniform4f(a.uColor, r, g, b, alpha);
		glUniform1f(a.uSwizzle, swizzle ? 1.0f : 0.0f);
		glEnableVertexAttribArray(a.aPos);
		glEnableVertexAttribArray(a.aUV);
		glVertexAttribPointer(a.aPos, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), &v[0].x);
		glVertexAttribPointer(a.aUV, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), &v[0].u);
		glDrawArrays(GL_TRIANGLES, 0, 6);
		glDisableVertexAttribArray(a.aPos);
		glDisableVertexAttribArray(a.aUV);
	}

	/* ---------------------------------------------------------- resources */

	bool copy_asset(android_app *app, const char *asset, const std::string &dest)
	{
		AAsset *src = AAssetManager_open(app->activity->assetManager, asset, AASSET_MODE_BUFFER);
		if (!src) { LOGE("missing asset %s", asset); return false; }

		FILE *fp = fopen(dest.c_str(), "wb");
		if (!fp) { AAsset_close(src); return false; }

		char buf[16 * 1024];
		int n;
		while ((n = AAsset_read(src, buf, sizeof(buf))) > 0)
			fwrite(buf, 1, (size_t)n, fp);

		fclose(fp);
		AAsset_close(src);
		return true;
	}

	bool file_ok(const std::string &path, long min_size)
	{
		FILE *fp = fopen(path.c_str(), "rb");
		if (!fp) return false;
		fseek(fp, 0, SEEK_END);
		long n = ftell(fp);
		fclose(fp);
		return n >= min_size;
	}

	/* Copies the ROM, the interface picture and the model script out of the
	 * APK on first launch: the core opens them by path, and assets inside an
	 * APK are not real files. */
	void ensure_model_files(App &a, int idx)
	{
		std::string dir = a.dataDir + "/models/" + kModelDir[idx];
		mkdir(a.dataDir.c_str(), 0770);
		mkdir((a.dataDir + "/models").c_str(), 0770);
		mkdir(dir.c_str(), 0770);

		for (int i = 0; i < 3; ++i)
		{
			std::string dst = dir + "/" + kAssetFiles[i];
			bool present = file_ok(dst, i == 1 ? 65536 : 512);
			if (present) continue;
			std::string asset = std::string("models/") + kModelDir[idx] + "/" + kAssetFiles[i];
			if (!copy_asset(a.android, asset.c_str(), dst))
				LOGE("could not extract %s", asset.c_str());
			else
				LOGI("extracted %s", asset.c_str());
		}
	}

	GLuint load_png_texture(App &a, const char *asset, int *w, int *h)
	{
		AAsset *f = AAssetManager_open(a.android->activity->assetManager, asset, AASSET_MODE_BUFFER);
		if (!f) { LOGE("missing %s", asset); return 0; }
		long size = AAsset_getLength(f);
		std::vector<unsigned char> data((size_t)size);
		AAsset_read(f, data.data(), (size_t)size);
		AAsset_close(f);

		/* reuse the core's PNG decoder through the shim */
		std::string tmp = a.dataDir + "/.ui.png";
		FILE *fp = fopen(tmp.c_str(), "wb");
		if (!fp) return 0;
		fwrite(data.data(), 1, data.size(), fp);
		fclose(fp);

		SDL_Surface *surf = IMG_Load(tmp.c_str());
		remove(tmp.c_str());
		if (!surf) { LOGE("decode failed: %s", asset); return 0; }

		int sw = 0, sh = 0;
		shim_surface_size(surf, &sw, &sh);
		/* the shim hands back ARGB8888 words; PNG alpha must survive */
		std::vector<unsigned char> rgba((size_t)sw * sh * 4);
		shim_surface_to_rgba(surf, rgba.data());

		GLuint tex = 0;
		glGenTextures(1, &tex);
		glBindTexture(GL_TEXTURE_2D, tex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, sw, sh, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());

		if (w) *w = sw;
		if (h) *h = sh;
		SDL_FreeSurface(surf);
		return tex;
	}

	/* ------------------------------------------------------------ core */

	void load_setting(App &a)
	{
		FILE *fp = fopen((a.dataDir + "/setting.txt").c_str(), "rb");
		if (!fp) return;
		char buf[64] = { 0 };
		if (fread(buf, 1, sizeof(buf) - 1, fp) > 0)
		{
			if (strstr(buf, "cncw")) a.model = 1;
			else if (strstr(buf, "cnx")) a.model = 0;
		}
		fclose(fp);
	}

	void save_setting(App &a)
	{
		FILE *fp = fopen((a.dataDir + "/setting.txt").c_str(), "wb");
		if (!fp) return;
		fprintf(fp, "model=%s\n", kModelDir[a.model]);
		fclose(fp);
	}

	/* Destroying an emulator means stopping its tick thread first. The thread
	 * only leaves its loop once Shutdown() clears the running flag, and the
	 * destructor joins it - so a plain delete would wait for a thread that
	 * never stops, which is exactly what froze the app when switching model. */
	void stop_core(App &a)
	{
		if (!a.emu) return;
		a.emu->Shutdown();
		a.emu.reset();
		a.coreReady = false;
	}

	bool start_core(App &a, int idx)
	{
		stop_core(a);

		ensure_model_files(a, idx);

		std::string dir = a.dataDir + "/models/" + kModelDir[idx];
		if (!file_ok(dir + "/rom.bin", 65536) ||
		    !file_ok(dir + "/interface.png", 512) ||
		    !file_ok(dir + "/model.lua", 128))
		{
			LOGE("model %s is incomplete", kModelDir[idx]);
			return false;
		}

		a.args.clear();
		a.args["model"] = dir;

		/* The core only needs argv_map and a paused flag; the window, renderer
		 * and texture it asks SDL for are the software ones from the shim. */
		a.emu.reset(new casioemu::Emulator(a.args, false));
		a.coreReady = true;

		/* draws once immediately so the surface size is known before the first
		 * frame request arrives; the picture is blank until the ROM boots */
		a.emu->Frame();

		LOGI("model %s up", kModelDir[idx]);
		return true;
	}

	/* ----------------------------------------------------------- layout */

	void layout(App &a)
	{
		a.barH = std::max(56.0f * a.density, a.winH * 0.07f);
		if (a.barH > a.winH * 0.16f) a.barH = a.winH * 0.16f;

		float availH = a.winH - a.barH - 8.0f * a.density;
		float availW = a.winW - 16.0f * a.density;
		if (a.imgW <= 0 || a.imgH <= 0)
		{
			a.calcW = availW;
			a.calcH = availH;
		}
		else
		{
			float s = std::min(availW / a.imgW, availH / a.imgH);
			a.calcW = a.imgW * s;
			a.calcH = a.imgH * s;
		}
		a.calcX = (a.winW - a.calcW) * 0.5f;
		a.calcY = a.barH + (availH - a.calcH) * 0.5f;
	}

	/* ------------------------------------------------------------ input */

	void send_event(App &a, Uint32 type, int x, int y, int button, int state)
	{
		if (!a.emu) return;
		SDL_Event ev;
		SDL_zero(ev);
		ev.type = type;
		ev.button.type = type;
		ev.button.button = (Uint8)button;
		ev.button.state = (Uint8)state;
		ev.button.x = x;
		ev.button.y = y;
		a.emu->UIEvent(ev);
	}

	/* Release never depends on where the finger ended up: a press that dragged
	 * outside the picture would otherwise stay latched forever. The keyboard
	 * peripheral ignores the coordinates on a button-up anyway. */
	void release_all(App &a)
	{
		send_event(a, SDL_MOUSEBUTTONUP, 0, 0, SDL_BUTTON_LEFT, SDL_RELEASED);
	}

	void tap_xy(App &a, float px, float py, bool release)
	{
		if (a.imgW <= 0) return;
		float scale = a.calcW / (float)a.imgW;
		int ix = (int)((px - a.calcX) / scale);
		int iy = (int)((py - a.calcY) / scale);
		if (ix < 0 || iy < 0 || ix >= a.imgW || iy >= a.imgH) return;
		send_event(a, release ? SDL_MOUSEBUTTONUP : SDL_MOUSEBUTTONDOWN, ix, iy,
		           SDL_BUTTON_LEFT, release ? SDL_RELEASED : SDL_PRESSED);
	}

	/* Called from the input callback: only records the request. Rebuilding the
	 * core inside an event handler would stall input dispatch, so the work is
	 * left to the main loop. */
	void request_switch(App &a, int idx)
	{
		if (a.busy || a.pendingModel >= 0) return;
		if (idx == a.model && a.coreReady) return;
		a.pendingModel = idx;
	}

	void apply_switch(App &a, int idx)
	{
		a.busy = true;
		LOGI("switch -> %s", kModelDir[idx]);

		a.model = idx;
		save_setting(a);

		if (!start_core(a, idx))
			LOGE("model %s failed to start", kModelDir[idx]);
		else
		{
			SDL_ShimSurfaceSize(&a.imgW, &a.imgH);
			layout(a);
		}

		a.hintUntil = now_seconds() + 4.0;
		a.busy = false;
	}

	int32_t on_input(android_app *app, AInputEvent *ev)
	{
		App *a = (App *)app->userData;
		if (AInputEvent_getType(ev) != AINPUT_EVENT_TYPE_MOTION || !a->emu)
			return 0;

		int32_t action = AMotionEvent_getAction(ev) & AMOTION_EVENT_ACTION_MASK;
		float x = AMotionEvent_getX(ev, 0);
		float y = AMotionEvent_getY(ev, 0);

		switch (action)
		{
		case AMOTION_EVENT_ACTION_DOWN:
			a->touching = true;
			a->longFired = false;
			a->downAt = now_seconds();
			a->downX = (int)x;
			a->downY = (int)y;
			if (y < a->barH)
			{
				a->touching = false;
				request_switch(*a, x < a->winW * 0.5f ? 0 : 1);
			}
			else
			{
				tap_xy(*a, x, y, false);
			}
			return 1;

		case AMOTION_EVENT_ACTION_MOVE:
			return 1;

		case AMOTION_EVENT_ACTION_UP:
		case AMOTION_EVENT_ACTION_CANCEL:
		{
			if (!a->touching) return 1;
			a->touching = false;

			/* A quick tap can be shorter than one keyboard scan of the ROM
			 * (measured: 15 ms is dropped, 60 ms is always seen), so the
			 * release is deferred until the press has been visible long
			 * enough. Without this, fast tapping on a phone loses digits. */
			double held = now_seconds() - a->downAt;
			if (!a->longFired && held < 0.09)
			{
				a->releasePending = true;
				a->releaseAt = a->downAt + 0.09;
			}
			else
			{
				release_all(*a);
			}
			return 1;
		}

		default:
			return 1;
		}
	}

	/* ------------------------------------------------------------- frame */

	void upload_frame(App &a)
	{
		int w = 0, h = 0;
		SDL_ShimSurfaceSize(&w, &h);
		if (w <= 0 || h <= 0) return;

		/* The shim copied the last presented frame into its own buffer; take a
		 * reference to it and upload in place as RGBA (the shader swaps R/B). */
		static std::vector<Uint32> local;
		local.resize((size_t)w * h);
		if (!SDL_ShimTakeFrame(local.data(), &w, &h)) return;

		if (!a.calcTex || w != a.imgW || h != a.imgH)
		{
			if (a.calcTex) glDeleteTextures(1, &a.calcTex);
			glGenTextures(1, &a.calcTex);
			glBindTexture(GL_TEXTURE_2D, a.calcTex);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA,
			             GL_UNSIGNED_BYTE, local.data());
			a.imgW = w;
			a.imgH = h;
			layout(a);
		}
		else
		{
			glBindTexture(GL_TEXTURE_2D, a.calcTex);
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA,
			                GL_UNSIGNED_BYTE, local.data());
		}
	}

	void render(App &a)
	{
		glViewport(0, 0, a.winW, a.winH);
		glDisable(GL_DEPTH_TEST);
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

		/* backdrop */
		glClearColor(0.055f, 0.066f, 0.086f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);

		/* caption bar */
		draw_quad(a, 0, 0, (float)a.winW, a.barH, a.whiteTex, 0.086f, 0.102f, 0.129f, 1.0f, false);
		draw_quad(a, 0, a.barH - 1.0f, (float)a.winW, 1.0f, a.whiteTex, 0.16f, 0.19f, 0.24f, 1.0f, false);

		float half = a.winW * 0.5f;
		int active = a.model;

		/* selected pill */
		float ph = a.barH * 0.66f;
		float py = (a.barH - ph) * 0.5f;
		float pad = 10.0f * a.density;
		draw_quad(a, active == 0 ? pad : half + pad * 0.5f, py,
		          half - pad * 1.5f, ph, a.whiteTex,
		          0.18f, 0.36f, 0.86f, 0.55f, false);

		for (int i = 0; i < 2; ++i)
		{
			if (!a.tabTex[i]) continue;
			float lh = a.barH * 0.34f;
			float lw = lh * a.tabW[i] / (float)a.tabH[i];
			float cx = half * i + half * 0.5f;
			float lx = cx - lw * 0.5f;
			float ly = (a.barH - lh) * 0.5f;
			float tint = (i == active) ? 1.0f : 0.52f;
			draw_quad(a, lx, ly, lw, lh, a.tabTex[i], tint, tint, tint, 1.0f, false);
		}

		/* one-time hint: tapping is obvious, long-press is not */
		double now = now_seconds();
		if (a.hintTex && now < a.hintUntil)
		{
			float hh = a.barH * 0.42f;
			float hw = hh * a.hintW / (float)a.hintH;
			float hx = (a.winW - hw) * 0.5f;
			float hy = a.barH + 12.0f * a.density;
			float fade = (a.hintUntil - now < 0.6) ? (float)((a.hintUntil - now) / 0.6) : 1.0f;
			draw_quad(a, hx - 18.0f * a.density, hy - 8.0f * a.density,
			          hw + 36.0f * a.density, hh + 16.0f * a.density,
			          a.whiteTex, 0.03f, 0.04f, 0.06f, 0.72f * fade, false);
			draw_quad(a, hx, hy, hw, hh, a.hintTex, 1.0f, 1.0f, 1.0f, fade, false);
		}

		/* the calculator */
		if (a.calcTex && a.imgW > 0)
		{
			draw_quad(a, a.calcX, a.calcY, a.calcW, a.calcH, a.calcTex,
			          1.0f, 1.0f, 1.0f, 1.0f, true);
		}
		else
		{
			draw_quad(a, a.calcX, a.calcY, a.calcW, a.calcH, a.whiteTex,
			          0.13f, 0.15f, 0.18f, 1.0f, false);
		}
	}

	/* Present a plain "loading" frame before doing work that blocks this thread
	 * (asset extraction on first launch, building an emulator on a switch), so
	 * the phone shows something meaningful instead of the previous picture
	 * sitting frozen. */
	void draw_boot_screen(App &a)
	{
		glViewport(0, 0, a.winW, a.winH);
		glDisable(GL_DEPTH_TEST);
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		glClearColor(0.055f, 0.066f, 0.086f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);

		if (a.loadTex && a.loadW > 1)
		{
			float lh = a.winH * 0.055f;
			float lw = lh * a.loadW / (float)a.loadH;
			draw_quad(a, (a.winW - lw) * 0.5f, (a.winH - lh) * 0.5f, lw, lh,
			          a.loadTex, 1.0f, 1.0f, 1.0f, 1.0f, false);
		}

		if (a.surface != EGL_NO_SURFACE)
			eglSwapBuffers(a.dpy, a.surface);
	}

	/* ------------------------------------------------------------ lifecycle */

	void on_cmd(android_app *app, int32_t cmd)
	{
		App *a = (App *)app->userData;
		switch (cmd)
		{
		case APP_CMD_INIT_WINDOW:
			if (app->window && egl_init(*a))
			{
				for (int i = 0; i < 2; ++i)
					if (!a->tabTex[i])
						a->tabTex[i] = load_png_texture(*a,
							i == 0 ? "ui/tab_cnx.png" : "ui/tab_cncw.png",
							&a->tabW[i], &a->tabH[i]);
				if (!a->hintTex)
					a->hintTex = load_png_texture(*a, "ui/hint.png", &a->hintW, &a->hintH);
				if (!a->loadTex)
					a->loadTex = load_png_texture(*a, "ui/loading.png", &a->loadW, &a->loadH);
				layout(*a);
			}
			break;

		case APP_CMD_TERM_WINDOW:
			egl_term(*a);
			break;

		case APP_CMD_WINDOW_RESIZED:
		case APP_CMD_CONFIG_CHANGED:
			if (a->surface != EGL_NO_SURFACE)
			{
				eglQuerySurface(a->dpy, a->surface, EGL_WIDTH, &a->winW);
				eglQuerySurface(a->dpy, a->surface, EGL_HEIGHT, &a->winH);
				layout(*a);
			}
			break;

		case APP_CMD_GAINED_FOCUS:
			if (a->emu) a->emu->SetPaused(false);
			a->paused = false;
			break;

		case APP_CMD_LOST_FOCUS:
			if (a->emu) a->emu->SetPaused(true);
			a->paused = true;
			break;

		default:
			break;
		}
	}
}

void android_main(struct android_app *state)
{
	App app;
	app.android = state;
	app.dataDir = state->activity->internalDataPath;
	app.density = (float)AConfiguration_getDensity(state->config) / 160.0f;
	if (app.density < 1.0f) app.density = 1.0f;

	state->userData = &app;
	state->onAppCmd = on_cmd;
	state->onInputEvent = on_input;

	load_setting(app);

	/* wait for the surface before touching GL or the core */
	while (!state->window && !state->destroyRequested)
	{
		int events;
		android_poll_source *source;
		if (ALooper_pollOnce(-1, nullptr, &events, (void **)&source) >= 0 && source)
			source->process(state, source);
	}

	if (!state->destroyRequested)
	{
		if (egl_init(app)) {
			for (int i = 0; i < 2; ++i)
				app.tabTex[i] = load_png_texture(app,
					i == 0 ? "ui/tab_cnx.png" : "ui/tab_cncw.png",
					&app.tabW[i], &app.tabH[i]);
			app.hintTex = load_png_texture(app, "ui/hint.png", &app.hintW, &app.hintH);
			app.loadTex = load_png_texture(app, "ui/loading.png", &app.loadW, &app.loadH);
		}
		layout(app);
		draw_boot_screen(app);      /* first launch extracts ~1.3 MB of assets */
		if (start_core(app, app.model))
		{
			SDL_ShimSurfaceSize(&app.imgW, &app.imgH);
			layout(app);
			app.hintUntil = now_seconds() + 5.0;
		}
	}

	while (!state->destroyRequested)
	{
		int events;
		android_poll_source *source;
		while (ALooper_pollOnce(0, nullptr, &events, (void **)&source) >= 0)
		{
			if (source) source->process(state, source);
			if (state->destroyRequested) break;
		}

		if (state->destroyRequested) break;

		/* a switch requested by the tab bar is carried out here, not inside the
		 * input callback: stopping the old core and building the new one both
		 * take long enough that the caller must not be blocked */
		if (app.pendingModel >= 0)
		{
			int idx = app.pendingModel;
			app.pendingModel = -1;
			draw_boot_screen(app);
			apply_switch(app, idx);
			continue;
		}

		double now = now_seconds();

		if (app.touching && !app.longFired && now - app.downAt > 0.55 &&
		    app.downY >= (int)app.barH && app.emu)
		{
			/* Long press latches a key, the touch equivalent of holding it
			 * down: the second function key can then be armed and released
			 * before the next digit is tapped. */
			float scale = app.calcW / (float)app.imgW;
			int ix = (int)((app.downX - app.calcX) / scale);
			int iy = (int)((app.downY - app.calcY) / scale);
			send_event(app, SDL_MOUSEBUTTONDOWN, ix, iy, SDL_BUTTON_RIGHT, SDL_PRESSED);
			app.longFired = true;
		}

		if (app.releasePending && now >= app.releaseAt)
		{
			app.releasePending = false;
			release_all(app);
		}

		if (app.emu && !app.paused && SDL_ShimConsumeFrameRequest())
			app.emu->Frame();

		if (app.surface != EGL_NO_SURFACE)
		{
			upload_frame(app);
			render(app);
			eglSwapBuffers(app.dpy, app.surface);
		}

		usleep(16000);
	}

	stop_core(app);
	egl_term(app);
}
