/**************************************************************************/
/*  rasterizer_gles1.cpp                                                  */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "rasterizer_gles1.h"
#include "storage/utilities.h"

#ifdef GLES1_ENABLED

#include "drivers/gles_common/error_macros.h"
#include "drivers/gles_common/common_defines.h"
#include "core/config/project_settings.h"
#include "core/io/dir_access.h"
#include "core/io/image.h"
#include "core/os/os.h"
#include "storage/texture_storage.h"

#ifdef ANDROID_ENABLED
#include <dlfcn.h> // Required for dlopen/dlsym
#endif

#define _EXT_DEBUG_OUTPUT_SYNCHRONOUS_ARB 0x8242
#define _EXT_DEBUG_NEXT_LOGGED_MESSAGE_LENGTH_ARB 0x8243
#define _EXT_DEBUG_CALLBACK_FUNCTION_ARB 0x8244
#define _EXT_DEBUG_CALLBACK_USER_PARAM_ARB 0x8245
#define _EXT_DEBUG_SOURCE_API_ARB 0x8246
#define _EXT_DEBUG_SOURCE_WINDOW_SYSTEM_ARB 0x8247
#define _EXT_DEBUG_SOURCE_SHADER_COMPILER_ARB 0x8248
#define _EXT_DEBUG_SOURCE_THIRD_PARTY_ARB 0x8249
#define _EXT_DEBUG_SOURCE_APPLICATION_ARB 0x824A
#define _EXT_DEBUG_SOURCE_OTHER_ARB 0x824B
#define _EXT_DEBUG_TYPE_ERROR_ARB 0x824C
#define _EXT_DEBUG_TYPE_DEPRECATED_BEHAVIOR_ARB 0x824D
#define _EXT_DEBUG_TYPE_UNDEFINED_BEHAVIOR_ARB 0x824E
#define _EXT_DEBUG_TYPE_PORTABILITY_ARB 0x824F
#define _EXT_DEBUG_TYPE_PERFORMANCE_ARB 0x8250
#define _EXT_DEBUG_TYPE_OTHER_ARB 0x8251
#define _EXT_MAX_DEBUG_MESSAGE_LENGTH_ARB 0x9143
#define _EXT_MAX_DEBUG_LOGGED_MESSAGES_ARB 0x9144
#define _EXT_DEBUG_LOGGED_MESSAGES_ARB 0x9145
#define _EXT_DEBUG_SEVERITY_HIGH_ARB 0x9146
#define _EXT_DEBUG_SEVERITY_MEDIUM_ARB 0x9147
#define _EXT_DEBUG_SEVERITY_LOW_ARB 0x9148
#define _EXT_DEBUG_OUTPUT 0x92E0

#ifndef GL_FRAMEBUFFER_SRGB
#define GL_FRAMEBUFFER_SRGB 0x8DB9
#endif

#ifndef GLAPIENTRY
#if defined(WINDOWS_ENABLED)
#define GLAPIENTRY APIENTRY
#else
#define GLAPIENTRY
#endif
#endif

#if !defined(IOS_ENABLED) && !defined(WEB_ENABLED)
// We include EGL below to get debug callback on GLES2 platforms,
// but EGL is not available on iOS or the web.
#define CAN_DEBUG
#endif

#include "platform_gl.h"

#if defined(MINGW_ENABLED) || defined(_MSC_VER)
#define strcpy strcpy_s
#endif

#ifdef WINDOWS_ENABLED
bool RasterizerGLES1::screen_flipped_y = false;
#endif

bool RasterizerGLES1::gles_over_gl = true;
bool RasterizerGLES1::use_egl = true;

void RasterizerGLES1::begin_frame(double frame_step) {
	if (canvas && canvas->is_context_lost()) {
		// Detect context loss
		canvas->force_context_recovery();
	}

	frame++;
	delta = frame_step;

	time_total += frame_step;

	double time_roll_over = GLOBAL_GET("rendering/limits/time/time_rollover_secs");
	time_total = Math::fmod(time_total, time_roll_over);

	canvas->set_time(time_total);
	scene->set_time(time_total, frame_step);

	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
	utils->_capture_timestamps_begin();

	//scene->iteration();
}

void RasterizerGLES1::end_frame(bool p_swap_buffers) {
	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
	utils->capture_timestamps_end();
}

void RasterizerGLES1::gl_end_frame(bool p_swap_buffers) {
	if (p_swap_buffers) {
		DisplayServer::get_singleton()->swap_buffers();
	} else {
		glFinish();
	}
}

#ifdef CAN_DEBUG
static void GLAPIENTRY _gl_debug_print(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length, const GLchar *message, const GLvoid *userParam) {
	// These are ultimately annoying, so removing for now.
	if (type == _EXT_DEBUG_TYPE_OTHER_ARB || type == _EXT_DEBUG_TYPE_PERFORMANCE_ARB) {
		return;
	}

	char debSource[256], debType[256], debSev[256];

	if (source == _EXT_DEBUG_SOURCE_API_ARB) {
		strcpy(debSource, "OpenGL");
	} else if (source == _EXT_DEBUG_SOURCE_WINDOW_SYSTEM_ARB) {
		strcpy(debSource, "Windows");
	} else if (source == _EXT_DEBUG_SOURCE_SHADER_COMPILER_ARB) {
		strcpy(debSource, "Shader Compiler");
	} else if (source == _EXT_DEBUG_SOURCE_THIRD_PARTY_ARB) {
		strcpy(debSource, "Third Party");
	} else if (source == _EXT_DEBUG_SOURCE_APPLICATION_ARB) {
		strcpy(debSource, "Application");
	} else if (source == _EXT_DEBUG_SOURCE_OTHER_ARB) {
		strcpy(debSource, "Other");
	} else {
		ERR_FAIL_MSG(vformat("GL ERROR: Invalid or unhandled source '%d' in debug callback.", source));
	}

	if (type == _EXT_DEBUG_TYPE_ERROR_ARB) {
		strcpy(debType, "Error");
	} else if (type == _EXT_DEBUG_TYPE_DEPRECATED_BEHAVIOR_ARB) {
		strcpy(debType, "Deprecated behavior");
	} else if (type == _EXT_DEBUG_TYPE_UNDEFINED_BEHAVIOR_ARB) {
		strcpy(debType, "Undefined behavior");
	} else if (type == _EXT_DEBUG_TYPE_PORTABILITY_ARB) {
		strcpy(debType, "Portability");
	} else {
		ERR_FAIL_MSG(vformat("GL ERROR: Invalid or unhandled type '%d' in debug callback.", type));
	}

	if (severity == _EXT_DEBUG_SEVERITY_HIGH_ARB) {
		strcpy(debSev, "High");
	} else if (severity == _EXT_DEBUG_SEVERITY_MEDIUM_ARB) {
		strcpy(debSev, "Medium");
	} else if (severity == _EXT_DEBUG_SEVERITY_LOW_ARB) {
		strcpy(debSev, "Low");
	} else {
		ERR_FAIL_MSG(vformat("GL ERROR: Invalid or unhandled severity '%d' in debug callback.", severity));
	}

	String output = String() + "GL ERROR: Source: " + debSource + "\tType: " + debType + "\tID: " + itos(id) + "\tSeverity: " + debSev + "\tMessage: " + message;

	ERR_PRINT(output);
}
#endif

typedef void(GLAPIENTRY *DEBUGPROCARB)(GLenum source,
		GLenum type,
		GLuint id,
		GLenum severity,
		GLsizei length,
		const char *message,
		const void *userParam);

typedef void(GLAPIENTRY *DebugMessageCallbackARB)(DEBUGPROCARB callback, const void *userParam);

void RasterizerGLES1::initialize() {
	Engine::get_singleton()->print_header(vformat("OpenGL API %s - Classic - Using Device: %s - %s", RS::get_singleton()->get_video_adapter_api_version(), RS::get_singleton()->get_video_adapter_vendor(), RS::get_singleton()->get_video_adapter_name()));
}

void RasterizerGLES1::finalize() {
	memdelete(scene);
	memdelete(canvas);
	memdelete(gi);
	memdelete(fog);
	memdelete(post_effects);
	memdelete(glow);
	memdelete(cubemap_filter);
	memdelete(copy_effects);
	memdelete(feed_effects);
	memdelete(light_storage);
	memdelete(particles_storage);
	memdelete(mesh_storage);
	memdelete(material_storage);
	memdelete(texture_storage);
	memdelete(utilities);
	memdelete(config);
	memdelete(polyfill);
}

RasterizerGLES1 *RasterizerGLES1::singleton = nullptr;

#ifdef EGL_ENABLED
void *_egl_load_function_wrapper_gles1(const char *p_name) {
	void *ptr = nullptr;

#ifdef ANDROID_ENABLED
	// Try dlsym first for older drivers that report
	// null for core ES functions
	static void *gles_cm_dll = dlopen("libGLESv1_CM.so", RTLD_LOCAL | RTLD_LAZY);
	if (gles_cm_dll) {
		ptr = dlsym(gles_cm_dll, p_name);
	}
	if (!ptr) {
		static void *gles_cl_dll = dlopen("libGLESv1_CL.so", RTLD_LOCAL | RTLD_LAZY);
		if (gles_cl_dll) {
			ptr = dlsym(gles_cl_dll, p_name);
		}
	}
#endif
	if (!ptr) {
		ptr = (void *)eglGetProcAddress(p_name);
	}
	return ptr;
}
#endif

RasterizerGLES1::RasterizerGLES1() {
	singleton = this;

#ifdef GLAD_ENABLED
	bool glad_loaded = false;

#ifdef ANDROID_ENABLED

#ifdef EGL_ENABLED
	if (gles_over_gl) {
		gladLoadGL((GLADloadfunc)&_egl_load_function_wrapper_gles1);
	} else {
		// This will technically return 0 because it expects GLES 2.0/3.0, 
		// but the shared function pointers will be successfully populated.
		gladLoadGLES2((GLADloadfunc)&_egl_load_function_wrapper_gles1);
	}
	
	glad_loaded = true; 
#endif // EGL_ENABLED

#else // Rest of other platforms.

#ifdef EGL_ENABLED
	// There should be a more flexible system for getting the GL pointer, as
	// different DisplayServers can have different ways. We can just use the GLAD
	// version global to see if it loaded for now though, otherwise we fall back to
	// the generic loader below.
#if defined(EGL_STATIC)
	bool has_egl = use_egl;
#else
	bool has_egl = use_egl && (eglGetProcAddress != nullptr);
#endif

	if (gles_over_gl) {
		if (has_egl && !glad_loaded && gladLoadGL((GLADloadfunc)&_egl_load_function_wrapper_gles1)) {
			glad_loaded = true;
		}
	} else {
		if (has_egl && !glad_loaded && gladLoadGLES1((GLADloadfunc)&_egl_load_function_wrapper_gles1)) {
			glad_loaded = true;
		}
	}
#endif // EGL_ENABLED

	if (gles_over_gl) {
		if (!glad_loaded && gladLoaderLoadGL()) {
			glad_loaded = true;
		}
	} else {
		if (!glad_loaded && gladLoaderLoadGLES2()) {
			glad_loaded = true;
		}
	}

#endif // ANDROID_ENABLED

	if (unlikely(!glad_loaded)) {
		singleton = nullptr;
		ERR_FAIL_MSG("GLES1: Error initializing GLAD. OpenGL driver failed to load.");
		return;
	}

#ifdef CAN_DEBUG
	if (gles_over_gl) {
		if (OS::get_singleton()->is_stdout_verbose()) {
			if (GLAD_GL_ARB_debug_output) {
				glEnable(_EXT_DEBUG_OUTPUT_SYNCHRONOUS_ARB);
				glDebugMessageCallbackARB((GLDEBUGPROCARB)_gl_debug_print, nullptr);
				glEnable(_EXT_DEBUG_OUTPUT);
			} else {
				print_line("OpenGL debugging not supported!");
			}
		}
	}
#endif // CAN_DEBUG
#endif // GLAD_ENABLED

	// For debugging
#ifdef CAN_DEBUG
#ifdef GL_API_ENABLED
	if (gles_over_gl) {
		if (OS::get_singleton()->is_stdout_verbose() && GLAD_GL_ARB_debug_output) {
			glDebugMessageControlARB(_EXT_DEBUG_SOURCE_API_ARB, _EXT_DEBUG_TYPE_ERROR_ARB, _EXT_DEBUG_SEVERITY_HIGH_ARB, 0, nullptr, GL_TRUE);
			glDebugMessageControlARB(_EXT_DEBUG_SOURCE_API_ARB, _EXT_DEBUG_TYPE_DEPRECATED_BEHAVIOR_ARB, _EXT_DEBUG_SEVERITY_HIGH_ARB, 0, nullptr, GL_TRUE);
			glDebugMessageControlARB(_EXT_DEBUG_SOURCE_API_ARB, _EXT_DEBUG_TYPE_UNDEFINED_BEHAVIOR_ARB, _EXT_DEBUG_SEVERITY_HIGH_ARB, 0, nullptr, GL_TRUE);
			glDebugMessageControlARB(_EXT_DEBUG_SOURCE_API_ARB, _EXT_DEBUG_TYPE_PORTABILITY_ARB, _EXT_DEBUG_SEVERITY_HIGH_ARB, 0, nullptr, GL_TRUE);
			glDebugMessageControlARB(_EXT_DEBUG_SOURCE_API_ARB, _EXT_DEBUG_TYPE_PERFORMANCE_ARB, _EXT_DEBUG_SEVERITY_HIGH_ARB, 0, nullptr, GL_TRUE);
			glDebugMessageControlARB(_EXT_DEBUG_SOURCE_API_ARB, _EXT_DEBUG_TYPE_OTHER_ARB, _EXT_DEBUG_SEVERITY_HIGH_ARB, 0, nullptr, GL_TRUE);
		}
	}
#endif // GL_API_ENABLED
#ifdef GLES_API_ENABLED
	if (!gles_over_gl) {
		if (OS::get_singleton()->is_stdout_verbose()) {
			DebugMessageCallbackARB callback = (DebugMessageCallbackARB)eglGetProcAddress("glDebugMessageCallback");
			if (!callback) {
				callback = (DebugMessageCallbackARB)eglGetProcAddress("glDebugMessageCallbackKHR");
			}

			if (callback) {
				print_line("godot: ENABLING GL DEBUG");
				glEnable(_EXT_DEBUG_OUTPUT_SYNCHRONOUS_ARB);
				callback((DEBUGPROCARB)_gl_debug_print, nullptr);
				glEnable(_EXT_DEBUG_OUTPUT);
			}
		}
	}
#endif // GLES_API_ENABLED
#endif // CAN_DEBUG

	{
		String shader_cache_dir = Engine::get_singleton()->get_shader_cache_path();
		if (shader_cache_dir.is_empty()) {
			shader_cache_dir = "user://";
		}
		Ref<DirAccess> da = DirAccess::open(shader_cache_dir);
		if (da.is_null()) {
			ERR_PRINT("Can't create shader cache folder, no shader caching will happen: " + shader_cache_dir);
		} else {
			Error err = da->change_dir("shader_cache");
			if (err != OK) {
				err = da->make_dir("shader_cache");
			}
			if (err != OK) {
				ERR_PRINT("Can't create shader cache folder, no shader caching will happen: " + shader_cache_dir);
			} else {
				shader_cache_dir = shader_cache_dir.path_join("shader_cache");

				bool shader_cache_enabled = GLOBAL_GET("rendering/shader_compiler/shader_cache/enabled");
				if (!Engine::get_singleton()->is_editor_hint() && !shader_cache_enabled) {
					shader_cache_dir = String(); //disable only if not editor
				}

				if (!shader_cache_dir.is_empty()) {
					ShaderGLES1::set_shader_cache_dir(shader_cache_dir);
				}
			}
		}
	}

	// OpenGL needs to be initialized before initializing the Rasterizers
	polyfill = memnew(GLES1::Polyfill);
	ERR_FAIL_NULL(polyfill);

	config = memnew(GLES1::Config);
	ERR_FAIL_NULL(config);

	GLES1::Router::initialize();

	utilities = memnew(GLES1::Utilities);
	ERR_FAIL_NULL(utilities);

	texture_storage = memnew(GLES1::TextureStorage);
	ERR_FAIL_NULL(texture_storage);

	material_storage = memnew(GLES1::MaterialStorage);
	ERR_FAIL_NULL(material_storage);

	mesh_storage = memnew(GLES1::MeshStorage);
	ERR_FAIL_NULL(mesh_storage);

	particles_storage = memnew(GLES1::ParticlesStorage);
	ERR_FAIL_NULL(particles_storage);

	light_storage = memnew(GLES1::LightStorage);
	ERR_FAIL_NULL(light_storage);

	copy_effects = memnew(GLES1::CopyEffects);
	ERR_FAIL_NULL(copy_effects);

	cubemap_filter = memnew(GLES1::CubemapFilter);
	ERR_FAIL_NULL(cubemap_filter);

	glow = memnew(GLES1::Glow);
	ERR_FAIL_NULL(glow);

	post_effects = memnew(GLES1::PostEffects);
	ERR_FAIL_NULL(post_effects);

	feed_effects = memnew(GLES1::FeedEffects);
	ERR_FAIL_NULL(feed_effects);

	gi = memnew(GLES1::GI);
	ERR_FAIL_NULL(gi);

	fog = memnew(GLES1::Fog);
	ERR_FAIL_NULL(fog);

	canvas = memnew(RasterizerCanvasGLES1());
	ERR_FAIL_NULL(canvas);
	
	scene = memnew(RasterizerSceneGLES1());
	ERR_FAIL_NULL(scene);

	// Disable OpenGL linear to sRGB conversion, because Godot will always do this conversion itself.
	if (config->srgb_framebuffer_supported) {
		glDisable(GL_FRAMEBUFFER_SRGB_EXT);
		GL_CHECK_ERROR("GLES1::RasterizerGLES1::initialize: glDisable(GL_FRAMEBUFFER_SRGB_EXT)");
	}
}

RasterizerGLES1::~RasterizerGLES1() {
}

void RasterizerGLES1::_blit_render_target_to_screen(RID p_render_target, DisplayServer::WindowID p_screen, const Rect2 &p_screen_rect, uint32_t p_layer, bool p_first) {
	GLES1::RenderTarget *rt = GLES1::TextureStorage::get_singleton()->get_render_target(p_render_target);
	ERR_FAIL_NULL(rt);

	// Abort if this render target is routing directly to the screen (no FBO)
	// or if its color texture is invalid (0).
	if (rt->direct_to_screen || rt->color == 0) {
		return;
	}

	// State capture
	const bool can_query = GLES1_CONFIG->support_state_queries;
	GLint num_tex_units = CLAMP(GLES1_CONFIG->max_texture_units, 1, 32);

	GLboolean prev_blend = GL_FALSE;
	GLboolean prev_depth_test = GL_FALSE;
	GLboolean prev_cull_face = GL_FALSE;
	GLboolean prev_scissor_test = GL_FALSE;
	GLboolean prev_depth_mask = GL_TRUE;
	GLint prev_viewport[4] = {};
	GLfloat prev_clear_color[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	GLboolean prev_color_array = GL_FALSE;
	GLboolean prev_normal_array = GL_FALSE;
	GLboolean prev_vertex_array = GL_FALSE;
	GLint prev_active_tex = GL_TEXTURE0;
	GLint prev_client_active_tex = GL_TEXTURE0;
	GLboolean prev_tex_2d_units[32] = { 0 };
	GLboolean prev_tex_coord_array_units[32] = { 0 };
	GLint prev_bound_tex_units[32] = { 0 };
	GLint prev_array_buffer = 0;
	GLint prev_element_buffer = 0;

	if (can_query) {
		prev_blend = glIsEnabled(GL_BLEND);
		prev_depth_test = glIsEnabled(GL_DEPTH_TEST);
		prev_cull_face = glIsEnabled(GL_CULL_FACE);
		prev_scissor_test = glIsEnabled(GL_SCISSOR_TEST);
		glGetBooleanv(GL_DEPTH_WRITEMASK, &prev_depth_mask);
		glGetIntegerv(GL_VIEWPORT, prev_viewport);
		if (!GLES1_CONFIG->is_common_lite) {
			glGetFloatv(GL_COLOR_CLEAR_VALUE, prev_clear_color);
		}
		glGetBooleanv(GL_COLOR_ARRAY, &prev_color_array);
		glGetBooleanv(GL_NORMAL_ARRAY, &prev_normal_array);
		glGetBooleanv(GL_VERTEX_ARRAY, &prev_vertex_array);
		if (num_tex_units > 1) {
			glGetIntegerv(GL_ACTIVE_TEXTURE, &prev_active_tex);
			glGetIntegerv(GL_CLIENT_ACTIVE_TEXTURE, &prev_client_active_tex);
		}

		for (int i = 0; i < num_tex_units; i++) {
			if (num_tex_units > 1) {
				glActiveTexture(GL_TEXTURE0 + i);
			}
			prev_tex_2d_units[i] = glIsEnabled(GL_TEXTURE_2D);
			glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_bound_tex_units[i]);

			if (num_tex_units > 1) {
				glClientActiveTexture(GL_TEXTURE0 + i);
			}
			glGetBooleanv(GL_TEXTURE_COORD_ARRAY, &prev_tex_coord_array_units[i]);
		}

		if (num_tex_units > 1) {
			glActiveTexture(GL_TEXTURE0);
			glClientActiveTexture(GL_TEXTURE0);
		}

		if (GLES1_CONFIG->support_vbo) {
			glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_array_buffer);
			glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &prev_element_buffer);
		}
		GL_CHECK_ERROR("GLES1::RasterizerGLES1::_blit_render_target_to_screen: state capture");
	}
	GL_CHECK_ERROR("GLES1::RasterizerGLES1::_blit_render_target_to_screen: state capture");

	// Execute blit
	GLES1::TextureStorage::get_singleton()->bind_framebuffer_system();
	GL_CHECK_ERROR("GLES1::RasterizerGLES1::_blit_render_target_to_screen: bind_framebuffer_system");

	// If the OS reclaims the physical surface while the GL thread is mid-frame
	// FBO 0 becomes incomplete.
	if (GLES1_CONFIG->support_fbo && glCheckFramebufferStatusOES(GL_FRAMEBUFFER_OES) != GL_FRAMEBUFFER_COMPLETE_OES) {
		// Restore state before early out
		if (prev_blend) {
			glEnable(GL_BLEND);
		} else {
			glDisable(GL_BLEND);
		}
		if (prev_depth_test) {
			glEnable(GL_DEPTH_TEST);
		} else {
			glDisable(GL_DEPTH_TEST);
		}
		if (prev_cull_face) {
			glEnable(GL_CULL_FACE);
		} else {
			glDisable(GL_CULL_FACE);
		}
		if (prev_scissor_test) {
			glEnable(GL_SCISSOR_TEST);
		} else {
			glDisable(GL_SCISSOR_TEST);
		}

		glDepthMask(prev_depth_mask);
		glViewport(prev_viewport[0], prev_viewport[1], prev_viewport[2], prev_viewport[3]);
		GLES1::Router::clear_color(prev_clear_color[0], prev_clear_color[1], prev_clear_color[2], prev_clear_color[3]);

		if (GLES1_CONFIG->support_vbo) {
			glBindBuffer(GL_ARRAY_BUFFER, prev_array_buffer);
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, prev_element_buffer);
		}

		if (prev_color_array) {
			glEnableClientState(GL_COLOR_ARRAY);
		} else {
			glDisableClientState(GL_COLOR_ARRAY);
		}
		if (prev_normal_array) {
			glEnableClientState(GL_NORMAL_ARRAY);
		} else {
			glDisableClientState(GL_NORMAL_ARRAY);
		}
		if (prev_vertex_array) {
			glEnableClientState(GL_VERTEX_ARRAY);
		} else {
			glDisableClientState(GL_VERTEX_ARRAY);
		}

		for (int i = 0; i < num_tex_units; i++) {
			glActiveTexture(GL_TEXTURE0 + i);
			glBindTexture(GL_TEXTURE_2D, prev_bound_tex_units[i]);
			if (prev_tex_2d_units[i]) {
				glEnable(GL_TEXTURE_2D);
			} else {
				glDisable(GL_TEXTURE_2D);
			}

			glClientActiveTexture(GL_TEXTURE0 + i);
			if (prev_tex_coord_array_units[i]) {
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			} else {
				glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			}
		}

		glActiveTexture(prev_active_tex);
		glClientActiveTexture(prev_client_active_tex);
		return;
	}

	Size2i win_size = DisplayServer::get_singleton()->window_get_size(p_screen);

	if (win_size.width > 0 && win_size.height > 0) {
		if (p_first) {
			if (p_screen_rect.position != Vector2() || p_screen_rect.size != rt->size) {
				glViewport(0, 0, win_size.width, win_size.height);
				glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
				// Respect the FBO's transparency when clearing the OS window
				if (rt->is_transparent) {
					GLES1::Router::clear_color(0.0, 0.0, 0.0, 0.0);
				} else {
					GLES1::Router::clear_color(0.0, 0.0, 0.0, 1.0);
				}
				glClear(GL_COLOR_BUFFER_BIT);
				GL_CHECK_ERROR("GLES1::RasterizerGLES1::_blit_render_target_to_screen: first pass clear");
			}
		}

		// Calculate the correct viewport for the destination rect
		// OpenGL has bottom-left origin, so we must flip the Y axis for the viewport
		GLsizei vp_w = MAX(0, p_screen_rect.size.width);
		GLsizei vp_h = MAX(0, p_screen_rect.size.height);

		// Clamp origin
		GLint vp_x = MAX(0, p_screen_rect.position.x);
		GLint vp_y = MAX(0, win_size.height - p_screen_rect.position.y - p_screen_rect.size.height);

		glViewport(vp_x, vp_y, vp_w, vp_h);
		GL_CHECK_ERROR("GLES1::RasterizerGLES1::_blit_render_target_to_screen: glViewport");

		// Disable states that could ruin a direct copy
		glDisable(GL_BLEND);
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_CULL_FACE);
		glDisable(GL_SCISSOR_TEST);
		glDepthMask(GL_FALSE);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		GL_CHECK_ERROR("GLES1::RasterizerGLES1::_blit_render_target_to_screen: disable states");

		// Bind the RenderTarget's color texture
		glActiveTexture(GL_TEXTURE0);
		glEnable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, rt->color);

		// Make sure we don't blur the image when the RT is smaller than the screen
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		GL_CHECK_ERROR("GLES1::RasterizerGLES1::_blit_render_target_to_screen: texture setup");

		// Unbind VBOs so glVertexPointer reads from our local CPU array
		if (GLES1_CONFIG->support_vbo) {
			glBindBuffer(GL_ARRAY_BUFFER, 0);
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		}

		glDisable(GL_LIGHTING);
		glDisable(GL_FOG);
		glDisable(GL_ALPHA_TEST);
		glDisable(GL_COLOR_MATERIAL);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

		glClientActiveTexture(GL_TEXTURE0);
		glDisableClientState(GL_NORMAL_ARRAY);
		glDisableClientState(GL_COLOR_ARRAY);
		GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);
		GL_CHECK_ERROR("GLES1::RasterizerGLES1::_blit_render_target_to_screen: VBO unbind and color reset");

		// Eradicate secondary texture unit state leaks
		for (int i = 1; i < num_tex_units; i++) {
			glActiveTexture(GL_TEXTURE0 + i);
			glDisable(GL_TEXTURE_2D);
			if (GLES1_CONFIG->support_cubemap) {
				glDisable(GL_TEXTURE_CUBE_MAP);
			}
			glClientActiveTexture(GL_TEXTURE0 + i);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		glActiveTexture(GL_TEXTURE0);
		if (GLES1_CONFIG->support_cubemap) {
			glDisable(GL_TEXTURE_CUBE_MAP);
		}
		glClientActiveTexture(GL_TEXTURE0);

		// Reset the texture matrix
		glMatrixMode(GL_TEXTURE);
		glPushMatrix();
		glLoadIdentity();

		glMatrixMode(GL_PROJECTION);
		glPushMatrix();
		glLoadIdentity();

		glMatrixMode(GL_MODELVIEW);
		glPushMatrix();
		glLoadIdentity();
		GL_CHECK_ERROR("GLES1::RasterizerGLES1::_blit_render_target_to_screen: matrix resets");

		bool flip_y = true;
		if (rt->overridden.color.is_valid()) {
			flip_y = false;
		}

		// Godot 4 renders to FBOs upside down.
		// We must invert the UVs when copying to the system screen.
#ifdef WINDOWS_ENABLED
		if (screen_flipped_y) {
			// If overridden (e.g., XR), it wasn't rendered upside down.
			flip_y = !flip_y;
		}
#endif

		// Use static arrays to prevent stack pointers from becoming dangling
		// in deferred software rasterizer pipelines.
		static constexpr float uvs_flipped[8] = {
			0.0f, 0.0f,
			0.0f, 1.0f,
			1.0f, 0.0f,
			1.0f, 1.0f
		};

		static constexpr float uvs_normal[8] = {
			0.0f, 1.0f,
			0.0f, 0.0f,
			1.0f, 1.0f,
			1.0f, 0.0f
		};

		static constexpr float vertices[8] = {
			-1.0f, 1.0f,
			-1.0f, -1.0f,
			1.0f, 1.0f,
			1.0f, -1.0f
		};

		glEnableClientState(GL_VERTEX_ARRAY);
		glEnableClientState(GL_TEXTURE_COORD_ARRAY);

		if (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) {
			static constexpr GLES1::GLfixed_t uvs_flipped_x[8] = {
				0, 0,
				0, 65536,
				65536, 0,
				65536, 65536
			};
			static constexpr GLES1::GLfixed_t uvs_normal_x[8] = {
				0, 65536,
				0, 0,
				65536, 65536,
				65536, 0
			};
			static constexpr GLES1::GLfixed_t vertices_x[8] = {
				-65536, 65536,
				-65536, -65536,
				65536, 65536,
				65536, -65536
			};
			glVertexPointer(2, GL_FIXED, 0, vertices_x);
			glTexCoordPointer(2, GL_FIXED, 0, flip_y ? uvs_flipped_x : uvs_normal_x);
		} else {
			glVertexPointer(2, GL_FLOAT, 0, vertices);
			glTexCoordPointer(2, GL_FLOAT, 0, flip_y ? uvs_flipped : uvs_normal);
		}
		GL_CHECK_ERROR("GLES1::RasterizerGLES1::_blit_render_target_to_screen: pointer setup");

		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		GL_CHECK_ERROR("GLES1::RasterizerGLES1::_blit_render_target_to_screen: glDrawArrays");

		glMatrixMode(GL_TEXTURE);
		glPopMatrix();
		glMatrixMode(GL_PROJECTION);
		glPopMatrix();
		glMatrixMode(GL_MODELVIEW);
		glPopMatrix();
	}

	// State restore
	if (can_query) {
		if (prev_blend) {
			glEnable(GL_BLEND);
		} else {
			glDisable(GL_BLEND);
		}
		if (prev_depth_test) {
			glEnable(GL_DEPTH_TEST);
		} else {
			glDisable(GL_DEPTH_TEST);
		}
		if (prev_cull_face) {
			glEnable(GL_CULL_FACE);
		} else {
			glDisable(GL_CULL_FACE);
		}
		if (prev_scissor_test) {
			glEnable(GL_SCISSOR_TEST);
		} else {
			glDisable(GL_SCISSOR_TEST);
		}

		// Restore global depth mask
		glDepthMask(prev_depth_mask);
		glViewport(prev_viewport[0], prev_viewport[1], prev_viewport[2], prev_viewport[3]);
		GLES1::Router::clear_color(prev_clear_color[0], prev_clear_color[1], prev_clear_color[2], prev_clear_color[3]);

		if (GLES1_CONFIG->support_vbo) {
			glBindBuffer(GL_ARRAY_BUFFER, prev_array_buffer);
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, prev_element_buffer);
		}

		if (prev_color_array) {
			glEnableClientState(GL_COLOR_ARRAY);
		} else {
			glDisableClientState(GL_COLOR_ARRAY);
		}
		if (prev_normal_array) {
			glEnableClientState(GL_NORMAL_ARRAY);
		} else {
			glDisableClientState(GL_NORMAL_ARRAY);
		}
		if (prev_vertex_array) {
			glEnableClientState(GL_VERTEX_ARRAY);
		} else {
			glDisableClientState(GL_VERTEX_ARRAY);
		}

		for (int i = 0; i < num_tex_units; i++) {
			if (num_tex_units > 1) {
				glActiveTexture(GL_TEXTURE0 + i);
			}
			glBindTexture(GL_TEXTURE_2D, prev_bound_tex_units[i]);
			if (prev_tex_2d_units[i]) {
				glEnable(GL_TEXTURE_2D);
			} else {
				glDisable(GL_TEXTURE_2D);
			}

			if (num_tex_units > 1) {
				glClientActiveTexture(GL_TEXTURE0 + i);
			}
			if (prev_tex_coord_array_units[i]) {
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			} else {
				glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			}
		}

		if (num_tex_units > 1) {
			glActiveTexture(prev_active_tex);
			glClientActiveTexture(prev_client_active_tex);
		}
	} else {
		glDisableClientState(GL_VERTEX_ARRAY);
		glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		glBindTexture(GL_TEXTURE_2D, 0);
		glDisable(GL_TEXTURE_2D);
		glDepthMask(GL_TRUE);
		if (GLES1_CONFIG->support_vbo) {
			glBindBuffer(GL_ARRAY_BUFFER, 0);
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		}
		if (num_tex_units > 1) {
			glActiveTexture(GL_TEXTURE0);
			glClientActiveTexture(GL_TEXTURE0);
		}
	}
	GL_CHECK_ERROR("GLES1::RasterizerGLES1::_blit_render_target_to_screen: state restore");
}

// is this p_screen useless in a multi window environment?
void RasterizerGLES1::blit_render_targets_to_screen(DisplayServer::WindowID p_screen, const BlitToScreen *p_render_targets, int p_amount) {
	for (int i = 0; i < p_amount; i++) {
		const BlitToScreen &blit = p_render_targets[i];
		RID rid_rt = blit.render_target;
		Rect2 dst_rect = blit.dst_rect;

		_blit_render_target_to_screen(rid_rt, p_screen, dst_rect, blit.multi_view.use_layer ? blit.multi_view.layer : 0, i == 0);
	}
}

void RasterizerGLES1::set_boot_image(const Ref<Image> &p_image, const Color &p_color, bool p_scale, bool p_use_filter) {
	if (p_image.is_null() || p_image->is_empty()) {
		return;
	}

	Size2i win_size = DisplayServer::get_singleton()->window_get_size();
	win_size.width = MAX(1, win_size.width);
	win_size.height = MAX(1, win_size.height);

	GLES1::TextureStorage::get_singleton()->bind_framebuffer_system();
	glViewport(0, 0, win_size.width, win_size.height);
	glEnable(GL_BLEND);
	if (GLES1_CONFIG->support_blend_func_separate) {
		glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
	} else {
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	}
	glDepthMask(GL_FALSE);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	GLES1::Router::clear_color(p_color.r, p_color.g, p_color.b, 1.0);
	glClear(GL_COLOR_BUFFER_BIT);
	GL_CHECK_ERROR("GLES1::RasterizerGLES1::set_boot_image: viewport and clear");

	RID texture = texture_storage->texture_allocate();
	texture_storage->texture_2d_initialize(texture, p_image);

	float img_w = MAX(1.0f, p_image->get_width());
	float img_h = MAX(1.0f, p_image->get_height());
	Rect2 imgrect(0, 0, img_w, img_h);
	Rect2 screenrect;
	if (p_scale) {
		if (win_size.width > win_size.height) {
			//scale horizontally
			screenrect.size.y = win_size.height;
			screenrect.size.x = img_w * win_size.height / img_h;
			screenrect.position.x = (win_size.width - screenrect.size.x) / 2;

		} else {
			//scale vertically
			screenrect.size.x = win_size.width;
			screenrect.size.y = img_h * win_size.width / img_w;
			screenrect.position.y = (win_size.height - screenrect.size.y) / 2;
		}
	} else {
		screenrect = imgrect;
		screenrect.position += ((Size2(win_size.width, win_size.height) - screenrect.size) / 2.0).floor();
	}

#ifdef WINDOWS_ENABLED
	if (!screen_flipped_y)
#endif
	{
		// Flip Y.
		screenrect.position.y = win_size.y - screenrect.position.y;
		screenrect.size.y = -screenrect.size.y;
	}

	// Normalize texture coordinates to window size.
	screenrect.position /= win_size;
	screenrect.size /= win_size;

	GLES1::Texture *t = texture_storage->get_texture(texture);
	t->gl_set_filter(p_use_filter ? RS::CANVAS_ITEM_TEXTURE_FILTER_LINEAR : RS::CANVAS_ITEM_TEXTURE_FILTER_NEAREST);
	glActiveTexture(GL_TEXTURE0);
	glEnable(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, t->tex_id);
	GL_CHECK_ERROR("GLES1::RasterizerGLES1::set_boot_image: texture bind");

	glDisable(GL_CULL_FACE);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_SCISSOR_TEST);
	glDisableClientState(GL_COLOR_ARRAY);
	GL_CHECK_ERROR("GLES1::RasterizerGLES1::set_boot_image: disable states");

	// Ensure the texture is multiplied by pure white,
	// not whatever ghost color was left over
	GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);

	// Godot's logo has a transparent background.
	glEnable(GL_BLEND);
	if (GLES1_CONFIG->support_blend_func_separate) {
		glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
	} else {
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	}
	GL_CHECK_ERROR("GLES1::RasterizerGLES1::set_boot_image: blend and color setup");

	copy_effects->copy_to_rect(screenrect);

	// Clean up
	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	}
	glBindTexture(GL_TEXTURE_2D, 0);
	glDisable(GL_TEXTURE_2D);
	glDisable(GL_BLEND);
	glDepthMask(GL_TRUE);
	GL_CHECK_ERROR("GLES1::RasterizerGLES1::set_boot_image: cleanup");

	DisplayServer::get_singleton()->swap_buffers();

	texture_storage->texture_free(texture);
}

#endif // GLES1_ENABLED
