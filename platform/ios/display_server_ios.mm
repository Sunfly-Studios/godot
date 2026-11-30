/**************************************************************************/
/*  display_server_ios.mm                                                 */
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

#import "display_server_ios.h"

#import "app_delegate.h"
#import "device_metrics.h"
#import "godot_view.h"
#import "ios.h"
#import "key_mapping_ios.h"
#import "keyboard_input_view.h"
#import "os_ios.h"
#import "tts_ios.h"
#import "view_controller.h"

#include "core/config/project_settings.h"
#include "core/io/file_access_pack.h"

#import <sys/utsname.h>

#import <GameController/GameController.h>

static const float kDisplayServerIOSAcceleration = 1.f;

DisplayServerIOS *DisplayServerIOS::get_singleton() {
	return (DisplayServerIOS *)DisplayServer::get_singleton();
}

DisplayServerIOS::DisplayServerIOS(const String &p_rendering_driver, WindowMode p_mode, DisplayServer::VSyncMode p_vsync_mode, uint32_t p_flags, const Vector2i *p_position, const Vector2i &p_resolution, int p_screen, Context p_context, int64_t p_parent_window, Error &r_error) {
	KeyMappingIOS::initialize();

	rendering_driver = p_rendering_driver;

	// Init TTS
	bool tts_enabled = GLOBAL_GET("audio/general/text_to_speech");
	if (tts_enabled) {
		tts = [[TTS_IOS alloc] init];
	}
	native_menu = memnew(NativeMenu);

	CALayer *layer = nullptr;

	bool multilayer_fallback = GLOBAL_GET("rendering/rendering_device/driver_fallback_multilayer");
	bool fb_vulkan = GLOBAL_GET("rendering/rendering_device/fallback_to_vulkan");
	bool fb_metal = GLOBAL_GET("rendering/rendering_device/fallback_to_metal");
	bool fb_gl3 = GLOBAL_GET("rendering/rendering_device/fallback_to_opengl3");
	bool fb_gl2 = GLOBAL_GET("rendering/rendering_device/fallback_to_opengl2");
	bool fb_gl1 = GLOBAL_GET("rendering/rendering_device/fallback_to_opengl1");
	bool fb_angle3 = GLOBAL_GET("rendering/gl_compatibility/fallback_to_angle");
	bool fb_angle2 = GLOBAL_GET("rendering/gl_legacy/fallback_to_angle");
	bool fb_angle1 = GLOBAL_GET("rendering/gl_classic/fallback_to_angle");

#ifndef VULKAN_ENABLED
	fb_metal = true;
#endif
#ifndef METAL_ENABLED
	fb_vulkan = true;
#endif

	Vector<String> driver_attempts;

	if (multilayer_fallback) {
		Vector<String> rd_attempts;
		Vector<String> tier_order;
		bool prefer_angle = rendering_driver.ends_with("_angle");

		if (rendering_driver == "metal" || rendering_driver == "vulkan") {
			if (rendering_driver == "metal") {
#if defined(METAL_ENABLED)
				rd_attempts.push_back("metal");
#endif
#if defined(VULKAN_ENABLED)
				if (fb_vulkan) {
					rd_attempts.push_back("vulkan");
				}
#endif
			} else {
#if defined(VULKAN_ENABLED)
				rd_attempts.push_back("vulkan");
#endif
#if defined(METAL_ENABLED)
				if (fb_metal) {
					rd_attempts.push_back("metal");
				}
#endif
			}
#if defined(GLES3_ENABLED)
			if (fb_gl3) {
				tier_order.push_back("opengl3");
			}
#endif
#if defined(GLES2_ENABLED)
			if (fb_gl2) {
				tier_order.push_back("opengl2");
			}
#endif
#if defined(GLES1_ENABLED)
			if (fb_gl1) {
				tier_order.push_back("opengl1");
			}
#endif
		} else if (rendering_driver.begins_with("opengl3")) {
#if defined(GLES3_ENABLED)
			tier_order.push_back("opengl3");
#endif
#if defined(GLES2_ENABLED)
			tier_order.push_back("opengl2");
#endif
#if defined(GLES1_ENABLED)
			tier_order.push_back("opengl1");
#endif
		} else if (rendering_driver.begins_with("opengl2")) {
#if defined(GLES2_ENABLED)
			tier_order.push_back("opengl2");
#endif
#if defined(GLES1_ENABLED)
			tier_order.push_back("opengl1");
#endif
#if defined(GLES3_ENABLED)
			tier_order.push_back("opengl3");
#endif
		} else if (rendering_driver.begins_with("opengl1")) {
#if defined(GLES1_ENABLED)
			tier_order.push_back("opengl1");
#endif
#if defined(GLES2_ENABLED)
			tier_order.push_back("opengl2");
#endif
#if defined(GLES3_ENABLED)
			tier_order.push_back("opengl3");
#endif
		} else {
			driver_attempts.push_back(rendering_driver);
		}

		bool started_on_rd = (rendering_driver == "metal" || rendering_driver == "vulkan");
		if (started_on_rd) {
			driver_attempts.append_array(rd_attempts);
		}

		for (int t = 0; t < tier_order.size(); t++) {
			const String &tier = tier_order[t];
			bool allow_angle = false;
			if (tier == "opengl3") {
				allow_angle = fb_angle3 || rendering_driver == "opengl3_angle";
			} else if (tier == "opengl2") {
				allow_angle = fb_angle2 || rendering_driver == "opengl2_angle";
			} else if (tier == "opengl1") {
				allow_angle = fb_angle1 || rendering_driver == "opengl1_angle";
			}

			if (prefer_angle) {
				if (allow_angle) {
					driver_attempts.push_back(tier + "_angle");
				}
				driver_attempts.push_back(tier);
			} else {
				driver_attempts.push_back(tier);
				if (allow_angle) {
					driver_attempts.push_back(tier + "_angle");
				}
			}
		}

#if defined(RD_ENABLED)
		if (!started_on_rd) {
#if defined(METAL_ENABLED)
			if (fb_metal) {
				driver_attempts.push_back("metal");
			}
#endif
#if defined(VULKAN_ENABLED)
			if (fb_vulkan) {
				driver_attempts.push_back("vulkan");
			}
#endif
		}
#endif
	} else {
		driver_attempts.push_back(rendering_driver);
		if (rendering_driver == "metal" || rendering_driver == "vulkan") {
#if defined(VULKAN_ENABLED)
			if (rendering_driver == "metal" && fb_vulkan) {
				driver_attempts.push_back("vulkan");
			}
#endif
#if defined(METAL_ENABLED)
			if (rendering_driver == "vulkan" && fb_metal) {
				driver_attempts.push_back("metal");
			}
#endif
#if defined(GLES3_ENABLED)
			if (fb_gl3) {
				driver_attempts.push_back("opengl3");
				if (fb_angle3) {
					driver_attempts.push_back("opengl3_angle");
				}
			}
#endif
#if defined(GLES2_ENABLED)
			if (fb_gl2) {
				driver_attempts.push_back("opengl2");
				if (fb_angle2) {
					driver_attempts.push_back("opengl2_angle");
				}
			}
#endif
#if defined(GLES1_ENABLED)
			if (fb_gl1) {
				driver_attempts.push_back("opengl1");
				if (fb_angle1) {
					driver_attempts.push_back("opengl1_angle");
				}
			}
#endif
		}
#if defined(GLES3_ENABLED)
		if (rendering_driver == "opengl3" && fb_angle3) {
			driver_attempts.push_back("opengl3_angle");
		}
#endif
#if defined(GLES2_ENABLED)
		if (rendering_driver == "opengl2" && fb_angle2) {
			driver_attempts.push_back("opengl2_angle");
		}
#endif
#if defined(GLES1_ENABLED)
		if (rendering_driver == "opengl1" && fb_angle1) {
			driver_attempts.push_back("opengl1_angle");
		}
#endif
#if defined(RD_ENABLED)
		if (rendering_driver.begins_with("opengl")) {
#if defined(METAL_ENABLED)
			if (fb_metal) {
				driver_attempts.push_back("metal");
			}
#endif
#if defined(VULKAN_ENABLED)
			if (fb_vulkan) {
				driver_attempts.push_back("vulkan");
			}
#endif
		}
#endif
	}

	String requested_driver = rendering_driver;
	bool driver_initialized = false;

#if defined(RD_ENABLED)
	rendering_context = nullptr;
	rendering_device = nullptr;
#endif

	for (int attempt_idx = 0; attempt_idx < driver_attempts.size(); attempt_idx++) {
		rendering_driver = driver_attempts[attempt_idx];
		bool init_failed = false;
		bool driver_compiled = false;
		r_error = OK;

		if (attempt_idx > 0) {
			if ((rendering_driver == "metal" || rendering_driver == "vulkan") && requested_driver.begins_with("opengl")) {
				OS::get_singleton()->set_current_rendering_method("mobile", OS::RENDERING_SOURCE_FALLBACK);
			} else if (rendering_driver.begins_with("opengl3")) {
				OS::get_singleton()->set_current_rendering_method("gl_compatibility", OS::RENDERING_SOURCE_FALLBACK);
			} else if (rendering_driver.begins_with("opengl2")) {
				OS::get_singleton()->set_current_rendering_method("gl_legacy", OS::RENDERING_SOURCE_FALLBACK);
			} else if (rendering_driver.begins_with("opengl1")) {
				OS::get_singleton()->set_current_rendering_method("gl_classic", OS::RENDERING_SOURCE_FALLBACK);
			}
		}

		OS::get_singleton()->set_current_rendering_driver_name(rendering_driver, attempt_idx > 0 ? OS::RENDERING_SOURCE_FALLBACK : OS::get_singleton()->get_current_rendering_driver_name_source());
		layer = nullptr;

#if defined(RD_ENABLED)
		if (rendering_driver == "metal" || rendering_driver == "vulkan") {
			union {
#ifdef VULKAN_ENABLED
				RenderingContextDriverVulkanIOS::WindowPlatformData vulkan;
#endif
#ifdef METAL_ENABLED
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunguarded-availability"
				// Eliminate "RenderingContextDriverMetal is only available on iOS 14.0 or newer".
				RenderingContextDriverMetal::WindowPlatformData metal;
#pragma clang diagnostic pop
#endif
			} wpd;

#if defined(VULKAN_ENABLED)
			if (rendering_driver == "vulkan") {
				driver_compiled = true;
				layer = [AppDelegate.viewController.godotView initializeRenderingForDriver:@"vulkan"];
				if (!layer) {
					init_failed = true;
				} else {
					wpd.vulkan.layer_ptr = (CAMetalLayer *const *)&layer;
					rendering_context = memnew(RenderingContextDriverVulkanIOS);
				}
			}
#endif // VULKAN_ENABLED
#ifdef METAL_ENABLED
			if (rendering_driver == "metal") {
				driver_compiled = true;
				if (@available(iOS 14.0, *)) {
					layer = [AppDelegate.viewController.godotView initializeRenderingForDriver:@"metal"];
					if (!layer) {
						init_failed = true;
					} else {
						wpd.metal.layer = (CAMetalLayer *)layer;
						rendering_context = memnew(RenderingContextDriverMetal);
					}
				} else {
					WARN_PRINT("Metal is only supported on iOS 14.0 and later.");
					init_failed = true;
				}
			}
#endif // METAL_ENABLED
			if (!init_failed && rendering_context) {
				if (rendering_context->initialize() != OK) {
					memdelete(rendering_context);
					rendering_context = nullptr;
					init_failed = true;
				} else {
					if (rendering_context->window_create(MAIN_WINDOW_ID, &wpd) != OK) {
						memdelete(rendering_context);
						rendering_context = nullptr;
						init_failed = true;
					} else {
						Size2i size = Size2i(layer.bounds.size.width, layer.bounds.size.height) * screen_get_max_scale();
						rendering_context->window_set_size(MAIN_WINDOW_ID, size.width, size.height);
						rendering_context->window_set_vsync_mode(MAIN_WINDOW_ID, p_vsync_mode);

						rendering_device = memnew_allocator(RenderingDevice, RenderingDeviceAllocator);
						if (rendering_device->initialize(rendering_context, MAIN_WINDOW_ID) != OK) {
							memdelete_allocator<RenderingDevice, RenderingDeviceAllocator>(rendering_device);
							rendering_device = nullptr;
							rendering_context->window_destroy(MAIN_WINDOW_ID);
							memdelete(rendering_context);
							rendering_context = nullptr;
							init_failed = true;
						} else {
							rendering_device->screen_create(MAIN_WINDOW_ID);
							RendererCompositorRD::make_current();
						}
					}
				}
			}
		}
#endif // RD_ENABLED

#if defined(GLES3_ENABLED)
		if (rendering_driver == "opengl3" || rendering_driver == "opengl3_angle") {
			driver_compiled = true;
			if (rendering_driver == "opengl3_angle") {
#if defined(EGL_ENABLED)
				layer = [AppDelegate.viewController.godotView initializeRenderingForDriver:@"opengl3_angle"];
				if (!layer) {
					init_failed = true;
				} else {
					gl_manager_angle = memnew(GLManagerANGLE_IOS(3, 3));
					if (gl_manager_angle->initialize() != OK || gl_manager_angle->open_display(nullptr) != OK) {
						memdelete(gl_manager_angle);
						gl_manager_angle = nullptr;
						init_failed = true;
					} else {
						Size2i size = Size2i(layer.bounds.size.width, layer.bounds.size.height) * screen_get_max_scale();
						Error err = gl_manager_angle->window_create(MAIN_WINDOW_ID, nullptr, (__bridge void *)layer, size.width, size.height);
						if (err != OK) {
							memdelete(gl_manager_angle);
							gl_manager_angle = nullptr;
							init_failed = true;
						} else {
							RasterizerGLES3::make_current(false, true);
						}
					}
				}
#else
				init_failed = true;
#endif // EGL_ENABLED
			} else if (rendering_driver == "opengl3") {
				layer = [AppDelegate.viewController.godotView initializeRenderingForDriver:@"opengl3"];
				if (!layer) {
					init_failed = true;
				} else {
					RasterizerGLES3::make_current(false, false);
				}
			}
		}
#endif // GLES3_ENABLED

#if defined(GLES2_ENABLED)
		if (rendering_driver == "opengl2" || rendering_driver == "opengl2_angle") {
			driver_compiled = true;
			if (rendering_driver == "opengl2_angle") {
#if defined(EGL_ENABLED)
				layer = [AppDelegate.viewController.godotView initializeRenderingForDriver:@"opengl2_angle"];
				if (!layer) {
					init_failed = true;
				} else {
					gl_manager_angle = memnew(GLManagerANGLE_IOS(2, 1));
					if (gl_manager_angle->initialize() != OK || gl_manager_angle->open_display(nullptr) != OK) {
						memdelete(gl_manager_angle);
						gl_manager_angle = nullptr;
						init_failed = true;
					} else {
						Size2i size = Size2i(layer.bounds.size.width, layer.bounds.size.height) * screen_get_max_scale();
						Error err = gl_manager_angle->window_create(MAIN_WINDOW_ID, nullptr, (__bridge void *)layer, size.width, size.height);
						if (err != OK) {
							memdelete(gl_manager_angle);
							gl_manager_angle = nullptr;
							init_failed = true;
						} else {
							RasterizerGLES2::make_current(false, true);
						}
					}
				}
#else
				init_failed = true;
#endif // EGL_ENABLED
			} else if (rendering_driver == "opengl2") {
				layer = [AppDelegate.viewController.godotView initializeRenderingForDriver:@"opengl2"];
				if (!layer) {
					init_failed = true;
				} else {
					RasterizerGLES2::make_current(false, false);
				}
			}
		}
#endif // GLES2_ENABLED

#if defined(GLES1_ENABLED)
		if (rendering_driver == "opengl1" || rendering_driver == "opengl1_angle") {
			driver_compiled = true;
			if (rendering_driver == "opengl1_angle") {
#if defined(EGL_ENABLED)
				layer = [AppDelegate.viewController.godotView initializeRenderingForDriver:@"opengl1_angle"];
				if (!layer) {
					init_failed = true;
				} else {
					gl_manager_angle = memnew(GLManagerANGLE_IOS(1, 5));
					if (gl_manager_angle->initialize() != OK || gl_manager_angle->open_display(nullptr) != OK) {
						memdelete(gl_manager_angle);
						gl_manager_angle = nullptr;
						init_failed = true;
					} else {
						Size2i size = Size2i(layer.bounds.size.width, layer.bounds.size.height) * screen_get_max_scale();
						Error err = gl_manager_angle->window_create(MAIN_WINDOW_ID, nullptr, (__bridge void *)layer, size.width, size.height);
						if (err != OK) {
							memdelete(gl_manager_angle);
							gl_manager_angle = nullptr;
							init_failed = true;
						} else {
							RasterizerGLES1::make_current(false, true);
						}
					}
				}
#else
				init_failed = true;
#endif // EGL_ENABLED
			} else if (rendering_driver == "opengl1") {
				layer = [AppDelegate.viewController.godotView initializeRenderingForDriver:@"opengl1"];
				if (!layer) {
					init_failed = true;
				} else {
					RasterizerGLES1::make_current(false, false);
				}
			}
		}
#endif // GLES1_ENABLED

		if (!driver_compiled) {
			init_failed = true;
			r_error = ERR_UNAVAILABLE;
		}

		if (!init_failed) {
			driver_initialized = true;
			if (rendering_driver != requested_driver) {
				WARN_PRINT(vformat("The %s driver could not be initialized. Using the %s driver, visuals may be affected.", requested_driver, rendering_driver));
			}
			break;
		}
	}

	if (!driver_initialized) {
		r_error = ERR_CANT_CREATE;
		ERR_FAIL_MSG("Could not initialize any graphics drivers.");
		return;
	}

	bool keep_screen_on = bool(GLOBAL_GET("display/window/energy_saving/keep_screen_on"));
	screen_set_keep_on(keep_screen_on);

	Input::get_singleton()->set_event_dispatch_function(_dispatch_input_events);

	r_error = OK;
}

DisplayServerIOS::~DisplayServerIOS() {
	if (native_menu) {
		memdelete(native_menu);
		native_menu = nullptr;
	}

#if defined(RD_ENABLED)
	if (rendering_device) {
		rendering_device->screen_free(MAIN_WINDOW_ID);
		memdelete_allocator<RenderingDevice, RenderingDeviceAllocator>(rendering_device);
		rendering_device = nullptr;
	}

	if (rendering_context) {
		rendering_context->window_destroy(MAIN_WINDOW_ID);
		memdelete(rendering_context);
		rendering_context = nullptr;
	}
#endif

#if defined(__OBJC__)
	if (tts) {
		tts = nil;
	}
#endif

#if (defined(GLES3_ENABLED) || defined(GLES2_ENABLED) || defined(GLES1_ENABLED)) && defined(EGL_ENABLED)
	if (gl_manager_angle) {
		gl_manager_angle->window_destroy(MAIN_WINDOW_ID);
		memdelete(gl_manager_angle);
		gl_manager_angle = nullptr;
	}
#endif
}

DisplayServer *DisplayServerIOS::create_func(const String &p_rendering_driver, WindowMode p_mode, DisplayServer::VSyncMode p_vsync_mode, uint32_t p_flags, const Vector2i *p_position, const Vector2i &p_resolution, int p_screen, Context p_context, int64_t p_parent_window, Error &r_error) {
	return memnew(DisplayServerIOS(p_rendering_driver, p_mode, p_vsync_mode, p_flags, p_position, p_resolution, p_screen, p_context, p_parent_window, r_error));
}

Vector<String> DisplayServerIOS::get_rendering_drivers_func() {
	Vector<String> drivers;

#if defined(VULKAN_ENABLED)
	drivers.push_back("vulkan");
#endif
#if defined(METAL_ENABLED)
	if (@available(ios 14.0, *)) {
		drivers.push_back("metal");
	}
#endif
#if defined(GLES3_ENABLED)
	drivers.push_back("opengl3");
	drivers.push_back("opengl3_angle");
#endif
#if defined(GLES2_ENABLED)
	drivers.push_back("opengl2");
	drivers.push_back("opengl2_angle");
#endif
#if defined(GLES1_ENABLED)
	drivers.push_back("opengl1");
	drivers.push_back("opengl1_angle");
#endif

	return drivers;
}

void DisplayServerIOS::register_ios_driver() {
	register_create_function("iOS", create_func, get_rendering_drivers_func);
}

// MARK: Events

void DisplayServerIOS::window_set_rect_changed_callback(const Callable &p_callable, WindowID p_window) {
	window_resize_callback = p_callable;
}

void DisplayServerIOS::window_set_window_event_callback(const Callable &p_callable, WindowID p_window) {
	window_event_callback = p_callable;
}
void DisplayServerIOS::window_set_input_event_callback(const Callable &p_callable, WindowID p_window) {
	input_event_callback = p_callable;
}

void DisplayServerIOS::window_set_input_text_callback(const Callable &p_callable, WindowID p_window) {
	input_text_callback = p_callable;
}

void DisplayServerIOS::window_set_drop_files_callback(const Callable &p_callable, WindowID p_window) {
	// Probably not supported for iOS
}

void DisplayServerIOS::process_events() {
	Input::get_singleton()->flush_buffered_events();
}

void DisplayServerIOS::_dispatch_input_events(const Ref<InputEvent> &p_event) {
	DisplayServerIOS::get_singleton()->send_input_event(p_event);
}

void DisplayServerIOS::send_input_event(const Ref<InputEvent> &p_event) const {
	_window_callback(input_event_callback, p_event);
}

void DisplayServerIOS::send_input_text(const String &p_text) const {
	_window_callback(input_text_callback, p_text);
}

void DisplayServerIOS::send_window_event(DisplayServer::WindowEvent p_event) const {
	_window_callback(window_event_callback, int(p_event));
}

void DisplayServerIOS::_window_callback(const Callable &p_callable, const Variant &p_arg) const {
	if (p_callable.is_valid()) {
		// Safely wrap the Variant pointer and execute with strict CallError 
		// validation to prevent the GDScript VM from crashing on mismatched arguments.
		Variant ret;
		Callable::CallError ce;
		const Variant *argp = &p_arg;
		
		p_callable.callp(&argp, 1, ret, ce);
		
		if (ce.error != Callable::CallError::CALL_OK) {
			ERR_PRINT(vformat("Godot iOS: Failed to execute window callback: %s", Variant::get_callable_error_text(p_callable, &argp, 1, ce)));
		}
	}
}

// MARK: - Input

// MARK: Touches

void DisplayServerIOS::touch_press(int p_idx, int p_x, int p_y, bool p_pressed, bool p_double_click) {
	Ref<InputEventScreenTouch> ev;
	ev.instantiate();
	ERR_FAIL_COND(ev.is_null());

	ev->set_index(p_idx);
	ev->set_pressed(p_pressed);
	ev->set_position(Vector2(p_x, p_y));
	ev->set_double_tap(p_double_click);
	perform_event(ev);
}

void DisplayServerIOS::touch_drag(int p_idx, int p_prev_x, int p_prev_y, int p_x, int p_y, float p_pressure, Vector2 p_tilt) {
	Ref<InputEventScreenDrag> ev;
	ev.instantiate();
	ERR_FAIL_COND(ev.is_null());
	ev->set_index(p_idx);
	ev->set_pressure(p_pressure);
	ev->set_tilt(p_tilt);
	ev->set_position(Vector2(p_x, p_y));
	ev->set_relative(Vector2(p_x - p_prev_x, p_y - p_prev_y));
	ev->set_relative_screen_position(ev->get_relative());
	perform_event(ev);
}

void DisplayServerIOS::perform_event(const Ref<InputEvent> &p_event) {
	Input *input_singleton = Input::get_singleton();
	if (input_singleton == nullptr) {
		return;
	}

	input_singleton->parse_input_event(p_event);
}

void DisplayServerIOS::touches_canceled(int p_idx) {
	touch_press(p_idx, -1, -1, false, false);
}

// MARK: Keyboard

void DisplayServerIOS::key(Key p_key, char32_t p_char, Key p_unshifted, Key p_physical, NSInteger p_modifier, bool p_pressed, KeyLocation p_location) {
	Ref<InputEventKey> ev;
	ev.instantiate();

	ERR_FAIL_COND(ev.is_null());

	ev->set_echo(false);
	ev->set_pressed(p_pressed);
	ev->set_keycode(fix_keycode(p_char, p_key));
	if (@available(iOS 13.4, *)) {
		if (p_key != Key::SHIFT) {
			ev->set_shift_pressed(p_modifier & UIKeyModifierShift);
		}
		if (p_key != Key::CTRL) {
			ev->set_ctrl_pressed(p_modifier & UIKeyModifierControl);
		}
		if (p_key != Key::ALT) {
			ev->set_alt_pressed(p_modifier & UIKeyModifierAlternate);
		}
		if (p_key != Key::META) {
			ev->set_meta_pressed(p_modifier & UIKeyModifierCommand);
		}
	}
	ev->set_key_label(p_unshifted);
	ev->set_physical_keycode(p_physical);
	ev->set_unicode(fix_unicode(p_char));
	ev->set_location(p_location);
	perform_event(ev);
}

// MARK: Motion

void DisplayServerIOS::update_gravity(const Vector3 &p_gravity) {
	Input::get_singleton()->set_gravity(p_gravity);
}

void DisplayServerIOS::update_accelerometer(const Vector3 &p_accelerometer) {
	Input::get_singleton()->set_accelerometer(p_accelerometer / kDisplayServerIOSAcceleration);
}

void DisplayServerIOS::update_magnetometer(const Vector3 &p_magnetometer) {
	Input::get_singleton()->set_magnetometer(p_magnetometer);
}

void DisplayServerIOS::update_gyroscope(const Vector3 &p_gyroscope) {
	Input::get_singleton()->set_gyroscope(p_gyroscope);
}

// MARK: -

bool DisplayServerIOS::has_feature(Feature p_feature) const {
	switch (p_feature) {
#ifndef DISABLE_DEPRECATED
		case FEATURE_GLOBAL_MENU: {
			return (native_menu && native_menu->has_feature(NativeMenu::FEATURE_GLOBAL_MENU));
		} break;
#endif
		// case FEATURE_CURSOR_SHAPE:
		// case FEATURE_CUSTOM_CURSOR_SHAPE:
		// case FEATURE_HIDPI:
		// case FEATURE_ICON:
		// case FEATURE_IME:
		// case FEATURE_MOUSE:
		// case FEATURE_MOUSE_WARP:
		// case FEATURE_NATIVE_DIALOG:
		// case FEATURE_NATIVE_DIALOG_INPUT:
		// case FEATURE_NATIVE_DIALOG_FILE:
		// case FEATURE_NATIVE_DIALOG_FILE_EXTRA:
		// case FEATURE_NATIVE_DIALOG_FILE_MIME:
		// case FEATURE_NATIVE_ICON:
		// case FEATURE_WINDOW_TRANSPARENCY:
		case FEATURE_CLIPBOARD:
		case FEATURE_KEEP_SCREEN_ON:
		case FEATURE_ORIENTATION:
		case FEATURE_TOUCHSCREEN:
		case FEATURE_VIRTUAL_KEYBOARD:
		case FEATURE_TEXT_TO_SPEECH:
			return true;
		default:
			return false;
	}
}

String DisplayServerIOS::get_name() const {
	return "iOS";
}

bool DisplayServerIOS::tts_is_speaking() const {
	ERR_FAIL_NULL_V_MSG(tts, false, "Enable the \"audio/general/text_to_speech\" project setting to use text-to-speech.");
	return [tts isSpeaking];
}

bool DisplayServerIOS::tts_is_paused() const {
	ERR_FAIL_NULL_V_MSG(tts, false, "Enable the \"audio/general/text_to_speech\" project setting to use text-to-speech.");
	return [tts isPaused];
}

TypedArray<Dictionary> DisplayServerIOS::tts_get_voices() const {
	ERR_FAIL_NULL_V_MSG(tts, TypedArray<Dictionary>(), "Enable the \"audio/general/text_to_speech\" project setting to use text-to-speech.");
	return [tts getVoices];
}

void DisplayServerIOS::tts_speak(const String &p_text, const String &p_voice, int p_volume, float p_pitch, float p_rate, int p_utterance_id, bool p_interrupt) {
	ERR_FAIL_NULL_MSG(tts, "Enable the \"audio/general/text_to_speech\" project setting to use text-to-speech.");
	[tts speak:p_text voice:p_voice volume:p_volume pitch:p_pitch rate:p_rate utterance_id:p_utterance_id interrupt:p_interrupt];
}

void DisplayServerIOS::tts_pause() {
	ERR_FAIL_NULL_MSG(tts, "Enable the \"audio/general/text_to_speech\" project setting to use text-to-speech.");
	[tts pauseSpeaking];
}

void DisplayServerIOS::tts_resume() {
	ERR_FAIL_NULL_MSG(tts, "Enable the \"audio/general/text_to_speech\" project setting to use text-to-speech.");
	[tts resumeSpeaking];
}

void DisplayServerIOS::tts_stop() {
	ERR_FAIL_NULL_MSG(tts, "Enable the \"audio/general/text_to_speech\" project setting to use text-to-speech.");
	[tts stopSpeaking];
}

bool DisplayServerIOS::is_dark_mode_supported() const {
	if (@available(iOS 13.0, *)) {
		return true;
	} else {
		return false;
	}
}

bool DisplayServerIOS::is_dark_mode() const {
	__block bool is_dark = false;
	
	void (^check_dark)(void) = ^{
		if (@available(iOS 13.0, *)) {
			is_dark = [UITraitCollection currentTraitCollection].userInterfaceStyle == UIUserInterfaceStyleDark;
		}
	};
	
	if ([NSThread isMainThread]) {
		check_dark();
	} else {
		dispatch_sync(dispatch_get_main_queue(), check_dark);
	}
	
	return is_dark;
}

void DisplayServerIOS::set_system_theme_change_callback(const Callable &p_callable) {
	system_theme_changed = p_callable;
}

void DisplayServerIOS::emit_system_theme_changed() {
	if (system_theme_changed.is_valid()) {
		Variant ret;
		Callable::CallError ce;
		system_theme_changed.callp(nullptr, 0, ret, ce);
		if (ce.error != Callable::CallError::CALL_OK) {
			ERR_PRINT(vformat("Failed to execute system theme changed callback: %s.", Variant::get_callable_error_text(system_theme_changed, nullptr, 0, ce)));
		}
	}
}

Rect2i DisplayServerIOS::get_display_safe_area() const {
	__block UIEdgeInsets insets = UIEdgeInsetsZero;
	
	// Accessing UIView geometry off the main thread is risky.
	// We must safely route this query to the main thread if Godot is running this 
	// from a background worker or multithreaded rendering pipeline.
	if ([NSThread isMainThread]) {
		UIView *view = AppDelegate.viewController.godotView;
		if ([view respondsToSelector:@selector(safeAreaInsets)]) {
			insets = [view safeAreaInsets];
		}
	} else {
		dispatch_sync(dispatch_get_main_queue(), ^{
			UIView *view = AppDelegate.viewController.godotView;
			if ([view respondsToSelector:@selector(safeAreaInsets)]) {
				insets = [view safeAreaInsets];
			}
		});
	}

	float scale = screen_get_scale();
	Size2i insets_position = Size2i(insets.left, insets.top) * scale;
	Size2i insets_size = Size2i(insets.left + insets.right, insets.top + insets.bottom) * scale;
	
	return Rect2i(screen_get_position() + insets_position, screen_get_size() - insets_size);
}

int DisplayServerIOS::get_screen_count() const {
	return 1;
}

int DisplayServerIOS::get_primary_screen() const {
	return 0;
}

Point2i DisplayServerIOS::screen_get_position(int p_screen) const {
	return Size2i();
}

Size2i DisplayServerIOS::screen_get_size(int p_screen) const {
	CGRect screenBounds = [UIScreen mainScreen].bounds;
	return Size2i(screenBounds.size.width, screenBounds.size.height) * screen_get_scale(p_screen);
}

Rect2i DisplayServerIOS::screen_get_usable_rect(int p_screen) const {
	return get_display_safe_area();
}

int DisplayServerIOS::screen_get_dpi(int p_screen) const {
	// Hardware DPI cannot change. Cache this as optimisation.
	static int cached_dpi = 0;
	if (cached_dpi > 0) {
		return cached_dpi;
	}

	@autoreleasepool {
		struct utsname systemInfo;
		uname(&systemInfo);

		NSString *string = [NSString stringWithCString:systemInfo.machine encoding:NSUTF8StringEncoding];
		if (string) {
#if __IPHONE_OS_VERSION_MAX_ALLOWED >= 270100
			if (@available(iOS 27.1, *)) {
				if (!GDTAppDelegateService.viewController.godotView.hingeClosed) {
					NSDictionary *iOSModelToDPI = [GDTDeviceMetrics dpiListInternal];
					for (NSArray *keyArray in iOSModelToDPI) {
						if ([keyArray containsObject:string]) {
							NSNumber *value = iOSModelToDPI[keyArray];
							return [value intValue];
						}
					}
				}
			}
#endif
			NSDictionary *iOSModelToDPI = [GodotDeviceMetrics dpiList];
			for (NSArray *keyArray in iOSModelToDPI) {
				if ([keyArray containsObject:string]) {
					NSNumber *value = iOSModelToDPI[keyArray];
					cached_dpi = [value intValue];
					return cached_dpi;
				}
			}
		}

		// If device wasn't found in dictionary, make a best guess from device metrics.
		CGFloat scale = [UIScreen mainScreen].scale;
		UIUserInterfaceIdiom idiom = [UIDevice currentDevice].userInterfaceIdiom;

		switch (idiom) {
			case UIUserInterfaceIdiomPad:
				cached_dpi = (scale == 2) ? 264 : 132;
				break;
			case UIUserInterfaceIdiomPhone: {
				if (scale == 3) {
					CGFloat nativeScale = [UIScreen mainScreen].nativeScale;
					cached_dpi = (nativeScale == 3) ? 458 : 401;
				} else {
					cached_dpi = 326;
				}
				break;
			}
			default:
				cached_dpi = 72;
				break;
		}
	}
	
	return cached_dpi;
}

float DisplayServerIOS::screen_get_refresh_rate(int p_screen) const {
	float fps = [UIScreen mainScreen].maximumFramesPerSecond;
	if ([NSProcessInfo processInfo].lowPowerModeEnabled) {
		fps = 60;
	}
	return fps;
}

float DisplayServerIOS::screen_get_scale(int p_screen) const {
	p_screen = _get_screen_index(p_screen);
	int screen_count = get_screen_count();
	ERR_FAIL_INDEX_V(p_screen, screen_count, 1.0f);

	__block float scale = 1.0f;
	
	// Force the call to be on the main thread.
	void (^get_scale)(void) = ^{
		if (@available(iOS 13, *)) {
			scale = MAX([UITraitCollection currentTraitCollection].displayScale, 1);
		} else {
			scale = [UIScreen mainScreen].scale;
		}
	};

	if ([NSThread isMainThread]) {
		get_scale();
	} else {
		dispatch_sync(dispatch_get_main_queue(), get_scale);
	}
	
	return scale;
}

Vector<DisplayServer::WindowID> DisplayServerIOS::get_window_list() const {
	Vector<DisplayServer::WindowID> list;
	list.push_back(MAIN_WINDOW_ID);
	return list;
}

DisplayServer::WindowID DisplayServerIOS::get_window_at_screen_position(const Point2i &p_position) const {
	return MAIN_WINDOW_ID;
}

int64_t DisplayServerIOS::window_get_native_handle(HandleType p_handle_type, WindowID p_window) const {
	ERR_FAIL_COND_V(p_window != MAIN_WINDOW_ID, 0);
	switch (p_handle_type) {
		case DISPLAY_HANDLE: {
			return 0; // Not supported.
		}
		case WINDOW_HANDLE: {
			return (int64_t)(__bridge void *)AppDelegate.viewController;
		}
		case WINDOW_VIEW: {
			return (int64_t)(__bridge void *)AppDelegate.viewController.godotView;
		}
#if (defined(GLES3_ENABLED) || defined(GLES2_ENABLED) || defined(GLES1_ENABLED)) && defined(EGL_ENABLED)
		case OPENGL_CONTEXT: {
			if (gl_manager_angle) {
				return (int64_t)gl_manager_angle->get_context(p_window);
			}
			return 0;
		}
#endif
		default: {
			return 0;
		}
	}
}

void DisplayServerIOS::window_attach_instance_id(ObjectID p_instance, WindowID p_window) {
	window_attached_instance_id = p_instance;
}

ObjectID DisplayServerIOS::window_get_attached_instance_id(WindowID p_window) const {
	return window_attached_instance_id;
}

void DisplayServerIOS::window_set_title(const String &p_title, WindowID p_window) {
	// Probably not supported for iOS
}

int DisplayServerIOS::window_get_current_screen(WindowID p_window) const {
	return SCREEN_OF_MAIN_WINDOW;
}

void DisplayServerIOS::window_set_current_screen(int p_screen, WindowID p_window) {
	// Probably not supported for iOS
}

Point2i DisplayServerIOS::window_get_position(WindowID p_window) const {
	// iPads (Stage Manager) and Mac Catalyst have movable, floating windows. 
	// We must report actual OS coordinates instead of a hardcoded Point2i(0,0).
	UIView *view = AppDelegate.viewController.godotView;
	if (view && view.window) {
		CGRect frame = view.window.frame;
		return Point2i(frame.origin.x, frame.origin.y) * screen_get_max_scale();
	}
	return Point2i();
}

Point2i DisplayServerIOS::window_get_position_with_decorations(WindowID p_window) const {
	return Point2i();
}

void DisplayServerIOS::window_set_position(const Point2i &p_position, WindowID p_window) {
	// Probably not supported for single window iOS app
}

void DisplayServerIOS::window_set_transient(WindowID p_window, WindowID p_parent) {
	// Probably not supported for iOS
}

void DisplayServerIOS::window_set_max_size(const Size2i p_size, WindowID p_window) {
	// Probably not supported for iOS
}

Size2i DisplayServerIOS::window_get_max_size(WindowID p_window) const {
	return Size2i();
}

void DisplayServerIOS::window_set_min_size(const Size2i p_size, WindowID p_window) {
	// Probably not supported for iOS
}

Size2i DisplayServerIOS::window_get_min_size(WindowID p_window) const {
	return Size2i();
}

void DisplayServerIOS::window_set_size(const Size2i p_size, WindowID p_window) {
	// Probably not supported for iOS
}

Size2i DisplayServerIOS::window_get_size(WindowID p_window) const {
	UIView *view = AppDelegate.viewController.godotView;
	if (!view) {
		return Size2i();
	}
	return Size2i(view.bounds.size.width, view.bounds.size.height) * screen_get_max_scale();
}

Size2i DisplayServerIOS::window_get_size_with_decorations(WindowID p_window) const {
	return window_get_size(p_window);
}

void DisplayServerIOS::window_set_mode(WindowMode p_mode, WindowID p_window) {
	// Probably not supported for iOS
}

DisplayServer::WindowMode DisplayServerIOS::window_get_mode(WindowID p_window) const {
	// Dynamically detect if we are running in an iPadOS multitasking floating window.
	if (@available(iOS 13.0, *)) {
		UIWindow *window = AppDelegate.viewController.godotView.window;
		if (window && window.screen) {
			CGRect windowFrame = window.frame;
			CGRect screenBounds = window.screen.bounds;
			
			// If our window frame doesn't match the monitor bounds, iOS has windowed us.
			if (!CGRectEqualToRect(windowFrame, screenBounds)) {
				return WindowMode::WINDOW_MODE_WINDOWED;
			}
		}
	}
	return WindowMode::WINDOW_MODE_FULLSCREEN;
}

bool DisplayServerIOS::window_is_maximize_allowed(WindowID p_window) const {
	return false;
}

void DisplayServerIOS::window_set_flag(WindowFlags p_flag, bool p_enabled, WindowID p_window) {
	// Probably not supported for iOS
}

bool DisplayServerIOS::window_get_flag(WindowFlags p_flag, WindowID p_window) const {
	return false;
}

void DisplayServerIOS::window_request_attention(WindowID p_window) {
	// Probably not supported for iOS
}

void DisplayServerIOS::window_move_to_foreground(WindowID p_window) {
	// Probably not supported for iOS
}

bool DisplayServerIOS::window_is_focused(WindowID p_window) const {
	return true;
}

float DisplayServerIOS::screen_get_max_scale() const {
	return screen_get_scale(SCREEN_OF_MAIN_WINDOW);
}

void DisplayServerIOS::screen_set_orientation(DisplayServer::ScreenOrientation p_orientation, int p_screen) {
	screen_orientation = p_orientation;
	
	// Forcing device rotation interacts heavily with the iOS Window Manager.
	// It must be performed strictly on the Main Thread to avoid inconsistency crashes.
	dispatch_async(dispatch_get_main_queue(), ^{
		if (@available(iOS 16.0, *)) {
			[AppDelegate.viewController setNeedsUpdateOfSupportedInterfaceOrientations];
		} else {
			[UIViewController attemptRotationToDeviceOrientation];
		}
	});
}

DisplayServer::ScreenOrientation DisplayServerIOS::screen_get_orientation(int p_screen) const {
	return screen_orientation;
}

bool DisplayServerIOS::window_can_draw(WindowID p_window) const {
	return true;
}

bool DisplayServerIOS::can_any_window_draw() const {
	return true;
}

bool DisplayServerIOS::is_touchscreen_available() const {
	return true;
}

_FORCE_INLINE_ int _convert_utf32_offset_to_utf16(const String &p_existing_text, int p_pos) {
	int limit = p_pos;
	for (int i = 0; i < MIN(p_existing_text.length(), p_pos); i++) {
		if (p_existing_text[i] > 0xffff) {
			limit++;
		}
	}
	return limit;
}

void DisplayServerIOS::virtual_keyboard_show(const String &p_existing_text, const Rect2 &p_screen_rect, VirtualKeyboardType p_type, int p_max_length, int p_cursor_start, int p_cursor_end) {
	CharString utf8_str = p_existing_text.utf8();
	const char *utf8_data = utf8_str.get_data();
	
	NSString *existingString = utf8_data ? [[NSString alloc] initWithUTF8String:utf8_data] : @"";
	if (!existingString) {
		existingString = @"";
	}

	int cursor_start = _convert_utf32_offset_to_utf16(p_existing_text, p_cursor_start);
	int cursor_end = _convert_utf32_offset_to_utf16(p_existing_text, p_cursor_end);

	// Force UIKit interactions onto the Main Thread. This prevents GDScript from 
	// crashing the app if it calls `show_virtual_keyboard()` from a background thread.
	dispatch_async(dispatch_get_main_queue(), ^{
		AppDelegate.viewController.keyboardView.keyboardType = UIKeyboardTypeDefault;
		AppDelegate.viewController.keyboardView.textContentType = nil;
		switch (p_type) {
			case KEYBOARD_TYPE_DEFAULT: {
				AppDelegate.viewController.keyboardView.keyboardType = UIKeyboardTypeDefault;
			} break;
			case KEYBOARD_TYPE_MULTILINE: {
				AppDelegate.viewController.keyboardView.keyboardType = UIKeyboardTypeDefault;
			} break;
			case KEYBOARD_TYPE_NUMBER: {
				AppDelegate.viewController.keyboardView.keyboardType = UIKeyboardTypeNumberPad;
			} break;
			case KEYBOARD_TYPE_NUMBER_DECIMAL: {
				AppDelegate.viewController.keyboardView.keyboardType = UIKeyboardTypeDecimalPad;
			} break;
			case KEYBOARD_TYPE_PHONE: {
				AppDelegate.viewController.keyboardView.keyboardType = UIKeyboardTypePhonePad;
				AppDelegate.viewController.keyboardView.textContentType = UITextContentTypeTelephoneNumber;
			} break;
			case KEYBOARD_TYPE_EMAIL_ADDRESS: {
				AppDelegate.viewController.keyboardView.keyboardType = UIKeyboardTypeEmailAddress;
				AppDelegate.viewController.keyboardView.textContentType = UITextContentTypeEmailAddress;
			} break;
			case KEYBOARD_TYPE_PASSWORD: {
				AppDelegate.viewController.keyboardView.keyboardType = UIKeyboardTypeDefault;
				AppDelegate.viewController.keyboardView.textContentType = UITextContentTypePassword;
			} break;
			case KEYBOARD_TYPE_URL: {
				AppDelegate.viewController.keyboardView.keyboardType = UIKeyboardTypeWebSearch;
				AppDelegate.viewController.keyboardView.textContentType = UITextContentTypeURL;
			} break;
		}

		[AppDelegate.viewController.keyboardView
				becomeFirstResponderWithString:existingString
								 cursorStart:cursor_start
								   cursorEnd:cursor_end];
	});
}

bool DisplayServerIOS::is_keyboard_active() const {
	return [AppDelegate.viewController.keyboardView isFirstResponder];
}

void DisplayServerIOS::virtual_keyboard_hide() {
	dispatch_async(dispatch_get_main_queue(), ^{
		[AppDelegate.viewController.keyboardView resignFirstResponder];
	});
}

void DisplayServerIOS::virtual_keyboard_set_height(int height) {
	virtual_keyboard_height = height * screen_get_max_scale();
}

int DisplayServerIOS::virtual_keyboard_get_height() const {
	return virtual_keyboard_height;
}

bool DisplayServerIOS::has_hardware_keyboard() const {
	if (@available(iOS 14.0, *)) {
		return [GCKeyboard coalescedKeyboard];
	} else {
		return false;
	}
}

void DisplayServerIOS::clipboard_set(const String &p_text) {
	CharString utf8_str = p_text.utf8();
	const char *utf8_data = utf8_str.get_data();
	
	if (utf8_data) {
		// Create the NSString on the caller thread, but push the UI pasteboard access to the main thread.
		NSString *ns_str = [NSString stringWithUTF8String:utf8_data];
		if (ns_str) {
			dispatch_async(dispatch_get_main_queue(), ^{
				[UIPasteboard generalPasteboard].string = ns_str;
			});
		}
	}
}

String DisplayServerIOS::clipboard_get() const {
	__block NSString *text = nil;
	
	// UIPasteboard reads trigger a UI Privacy Toast in iOS 14+. 
	// This must be executed synchronously on the main thread to
	// prevent possible UI deadlocks.
	if ([NSThread isMainThread]) {
		text = [UIPasteboard generalPasteboard].string;
	} else {
		dispatch_sync(dispatch_get_main_queue(), ^{
			text = [UIPasteboard generalPasteboard].string;
		});
	}

	if (!text) {
		return String();
	}
	
	const char *utf8_data = [text UTF8String];
	return utf8_data ? String::utf8(utf8_data) : String();
}

void DisplayServerIOS::screen_set_keep_on(bool p_enable) {
	[UIApplication sharedApplication].idleTimerDisabled = p_enable;
}

bool DisplayServerIOS::screen_is_kept_on() const {
	return [UIApplication sharedApplication].idleTimerDisabled;
}

void DisplayServerIOS::resize_window(CGSize viewSize) {
	// viewSize is already multiplied by the hardware contentScaleFactor in GodotView.mm.
	// We remove the redundant `* screen_get_max_scale()` here to prevent the engine 
	// from rendering at 9x resolution and crashing the GPU.
	Size2i size = Size2i(viewSize.width, viewSize.height);

#if defined(RD_ENABLED)
	if (rendering_context) {
		rendering_context->window_set_size(MAIN_WINDOW_ID, size.x, size.y);
	}
#endif
#if (defined(GLES3_ENABLED) || defined(GLES2_ENABLED) || defined(GLES1_ENABLED)) && defined(EGL_ENABLED)
	if (gl_manager_angle) {
		gl_manager_angle->window_resize(MAIN_WINDOW_ID, size.x, size.y);
	}
#endif
	Variant resize_rect = Rect2i(Point2i(), size);
	_window_callback(window_resize_callback, resize_rect);
}

void DisplayServerIOS::window_set_vsync_mode(DisplayServer::VSyncMode p_vsync_mode, WindowID p_window) {
	_THREAD_SAFE_METHOD_
#if defined(RD_ENABLED)
	if (rendering_context) {
		rendering_context->window_set_vsync_mode(p_window, p_vsync_mode);
	}
#endif
#if (defined(GLES3_ENABLED) || defined(GLES2_ENABLED) || defined(GLES1_ENABLED)) && defined(EGL_ENABLED)
	if (gl_manager_angle) {
		gl_manager_angle->set_use_vsync(p_vsync_mode != DisplayServer::VSYNC_DISABLED);
	}
#endif
}

DisplayServer::VSyncMode DisplayServerIOS::window_get_vsync_mode(WindowID p_window) const {
	_THREAD_SAFE_METHOD_
#if defined(RD_ENABLED)
	if (rendering_context) {
		return rendering_context->window_get_vsync_mode(p_window);
	}
#endif
#if (defined(GLES3_ENABLED) || defined(GLES2_ENABLED) || defined(GLES1_ENABLED)) && defined(EGL_ENABLED)
	if (gl_manager_angle) {
		return (gl_manager_angle->is_using_vsync() ? DisplayServer::VSyncMode::VSYNC_ENABLED : DisplayServer::VSyncMode::VSYNC_DISABLED);
	}
#endif
	return DisplayServer::VSYNC_ENABLED;
}
