/**************************************************************************/
/*  utilities.cpp                                                         */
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

#ifdef GLES1_ENABLED

#include "utilities.h"

#include "drivers/gles1/rasterizer_gles1.h"
#include "drivers/gles_common/error_macros.h"
#include "config.h"
#include "light_storage.h"
#include "material_storage.h"
#include "mesh_storage.h"
#include "particles_storage.h"
#include "texture_storage.h"

using namespace GLES1;

Utilities *Utilities::singleton = nullptr;

Utilities::Utilities() {
	singleton = this;
	vram_gov_init(GLES1_CONFIG ? GLES1_CONFIG->vram_budget_mb : 0);
	frame = 0;
	for (int i = 0; i < FRAME_COUNT; i++) {
		frames[i].index = 0;

		frames[i].timestamp_names.resize(max_timestamp_query_elements);
		frames[i].timestamp_cpu_values.resize(max_timestamp_query_elements);
		frames[i].timestamp_count = 0;

		frames[i].timestamp_result_names.resize(max_timestamp_query_elements);
		frames[i].timestamp_cpu_result_values.resize(max_timestamp_query_elements);
		frames[i].timestamp_result_values.resize(max_timestamp_query_elements);
		memset(frames[i].timestamp_result_values.ptr(), 0, max_timestamp_query_elements * sizeof(uint64_t));
		frames[i].timestamp_result_count = 0;

#if defined(TOOLS_ENABLED) && defined(GL_API_ENABLED)
		if (GLES1_CONFIG->support_disjoint_timer_query && GLES1_CONFIG->gl_minor_version >= 5) {
			glGenQueries(max_timestamp_query_elements, frames[i].queries);
			GL_CHECK_ERROR("GLES1::Utilities::Utilities: glGenQueries");
		} else {
			memset(frames[i].queries, 0, sizeof(frames[i].queries));
		}
#else
		memset(frames[i].queries, 0, sizeof(frames[i].queries));
#endif // TOOLS_ENABLED && GL_API_ENABLED
	}
}

Utilities::~Utilities() {
	singleton = nullptr;

#if defined(TOOLS_ENABLED) && defined(GL_API_ENABLED)
	if (GLES1_CONFIG->support_disjoint_timer_query && GLES1_CONFIG->gl_minor_version >= 5) {
		for (int i = 0; i < FRAME_COUNT; i++) {
			if (frames[i].queries[0] != 0) {
				glDeleteQueries(max_timestamp_query_elements, frames[i].queries);
				GL_CHECK_ERROR("GLES1::Utilities::~Utilities: glDeleteQueries");
			}
		}
	}
#endif // TOOLS_ENABLED && GL_API_ENABLED

	if (texture_mem_cache) {
		uint32_t leaked_data_size = 0;
		for (const KeyValue<GLuint, ResourceAllocation> &E : texture_allocs_cache) {
#ifdef DEV_ENABLED
			ERR_PRINT(E.value.name + ": leaked " + itos(E.value.size) + " bytes.");
#else
			ERR_PRINT("Texture with GL ID of " + itos(E.key) + ": leaked " + itos(E.value.size) + " bytes.");
#endif
			leaked_data_size += E.value.size;
		}
		if (leaked_data_size < texture_mem_cache) {
			ERR_PRINT("Texture cache is not empty. There may be an additional texture leak of " + itos(texture_mem_cache - leaked_data_size) + " bytes.");
		}
	}

	if (render_buffer_mem_cache) {
		uint32_t leaked_data_size = 0;
		for (const KeyValue<GLuint, ResourceAllocation> &E : render_buffer_allocs_cache) {
#ifdef DEV_ENABLED
			ERR_PRINT(E.value.name + ": leaked " + itos(E.value.size) + " bytes.");
#else
			ERR_PRINT("Render buffer with GL ID of " + itos(E.key) + ": leaked " + itos(E.value.size) + " bytes.");
#endif
			leaked_data_size += E.value.size;
		}
		if (leaked_data_size < render_buffer_mem_cache) {
			ERR_PRINT("Render buffer cache is not empty. There may be an additional render buffer leak of " + itos(render_buffer_mem_cache - leaked_data_size) + " bytes.");
		}
	}

	if (buffer_mem_cache) {
		uint32_t leaked_data_size = 0;

		for (const KeyValue<GLuint, ResourceAllocation> &E : buffer_allocs_cache) {
#ifdef DEV_ENABLED
			ERR_PRINT(E.value.name + ": leaked " + itos(E.value.size) + " bytes.");
#else
			ERR_PRINT("Buffer with GL ID of " + itos(E.key) + ": leaked " + itos(E.value.size) + " bytes.");
#endif
			leaked_data_size += E.value.size;
		}
		if (leaked_data_size < buffer_mem_cache) {
			ERR_PRINT("Buffer cache is not empty. There may be an additional buffer leak of " + itos(buffer_mem_cache - leaked_data_size) + " bytes.");
		}
	}
}

Vector<uint8_t> Utilities::buffer_get_data(GLenum p_target, GLuint p_buffer, uint32_t p_buffer_size) {
	Vector<uint8_t> ret;

	if (p_buffer_size == 0) {
		return ret;
	}

	Utilities *utils = Utilities::get_singleton();
	ERR_FAIL_NULL_V(utils, ret);

	if (utils->buffer_allocs_cache.has(p_buffer)) {
		const ResourceAllocation &alloc = utils->buffer_allocs_cache[p_buffer];
		ERR_FAIL_COND_V_MSG(p_buffer_size > alloc.size, ret, "Requested buffer size exceeds shadowed allocation size.");

		// Read back from the CPU shadow
		ret.resize(p_buffer_size);
		const uint8_t *r = alloc.shadow_data.ptr();
		uint8_t *w = ret.ptrw();
		memcpy(w, r, p_buffer_size);
	} else {
		ERR_PRINT("GLES1::Utilities::buffer_get_data: called on an untracked buffer ID.");
	}

	return ret;
}

bool Utilities::buffer_bind_and_validate(GLenum p_target, GLuint p_buffer) {
	if (unlikely(p_buffer == 0 || !GLES1_CONFIG->support_vbo)) {
		return false;
	}

#ifdef DEBUG_ENABLED
	if (unlikely(glIsBuffer(p_buffer) == GL_FALSE)) {
		ERR_PRINT_ONCE("Dead VBO bound. Context loss?");
		return false; // Alerts the caller to abort or trigger force_context_recovery()
	}
#endif

	glBindBuffer(p_target, p_buffer);
	GL_CHECK_ERROR("GLES1::Utilities::buffer_bind_and_validate: glBindBuffer");
	return true;
}

/* INSTANCES */

RS::InstanceType Utilities::get_base_type(RID p_rid) const {
	if (GLES1::MeshStorage::get_singleton()->owns_mesh(p_rid)) {
		return RS::INSTANCE_MESH;
	} else if (GLES1::MeshStorage::get_singleton()->owns_multimesh(p_rid)) {
		return RS::INSTANCE_MULTIMESH;
	} else if (GLES1::LightStorage::get_singleton()->owns_light(p_rid)) {
		return RS::INSTANCE_LIGHT;
	} else if (GLES1::LightStorage::get_singleton()->owns_lightmap(p_rid)) {
		return RS::INSTANCE_LIGHTMAP;
	} else if (GLES1::ParticlesStorage::get_singleton()->owns_particles(p_rid)) {
		return RS::INSTANCE_PARTICLES;
	} else if (GLES1::LightStorage::get_singleton()->owns_reflection_probe(p_rid)) {
		return RS::INSTANCE_REFLECTION_PROBE;
	} else if (GLES1::ParticlesStorage::get_singleton()->owns_particles_collision(p_rid)) {
		return RS::INSTANCE_PARTICLES_COLLISION;
	} else if (owns_visibility_notifier(p_rid)) {
		return RS::INSTANCE_VISIBLITY_NOTIFIER;
	}
	return RS::INSTANCE_NONE;
}

bool Utilities::free(RID p_rid) {
	if (GLES1::TextureStorage::get_singleton()->owns_render_target(p_rid)) {
		GLES1::TextureStorage::get_singleton()->render_target_free(p_rid);
		return true;
	} else if (GLES1::TextureStorage::get_singleton()->owns_texture(p_rid)) {
		GLES1::TextureStorage::get_singleton()->texture_free(p_rid);
		return true;
	} else if (GLES1::TextureStorage::get_singleton()->owns_canvas_texture(p_rid)) {
		GLES1::TextureStorage::get_singleton()->canvas_texture_free(p_rid);
		return true;
	} else if (GLES1::MaterialStorage::get_singleton()->owns_shader(p_rid)) {
		GLES1::MaterialStorage::get_singleton()->shader_free(p_rid);
		return true;
	} else if (GLES1::MaterialStorage::get_singleton()->owns_material(p_rid)) {
		GLES1::MaterialStorage::get_singleton()->material_free(p_rid);
		return true;
	} else if (GLES1::MeshStorage::get_singleton()->owns_mesh(p_rid)) {
		GLES1::MeshStorage::get_singleton()->mesh_free(p_rid);
		return true;
	} else if (GLES1::MeshStorage::get_singleton()->owns_multimesh(p_rid)) {
		GLES1::MeshStorage::get_singleton()->multimesh_free(p_rid);
		return true;
	} else if (GLES1::MeshStorage::get_singleton()->owns_mesh_instance(p_rid)) {
		GLES1::MeshStorage::get_singleton()->mesh_instance_free(p_rid);
		return true;
	} else if (GLES1::LightStorage::get_singleton()->owns_light(p_rid)) {
		GLES1::LightStorage::get_singleton()->light_free(p_rid);
		return true;
	} else if (GLES1::LightStorage::get_singleton()->owns_lightmap(p_rid)) {
		GLES1::LightStorage::get_singleton()->lightmap_free(p_rid);
		return true;
	} else if (GLES1::LightStorage::get_singleton()->owns_reflection_probe(p_rid)) {
		GLES1::LightStorage::get_singleton()->reflection_probe_free(p_rid);
		return true;
	} else if (GLES1::LightStorage::get_singleton()->owns_reflection_atlas(p_rid)) {
		GLES1::LightStorage::get_singleton()->reflection_atlas_free(p_rid);
		return true;
	} else if (GLES1::LightStorage::get_singleton()->owns_reflection_probe_instance(p_rid)) {
		GLES1::LightStorage::get_singleton()->reflection_probe_instance_free(p_rid);
		return true;
	} else if (GLES1::ParticlesStorage::get_singleton()->owns_particles(p_rid)) {
		GLES1::ParticlesStorage::get_singleton()->particles_free(p_rid);
		return true;
	} else if (GLES1::ParticlesStorage::get_singleton()->owns_particles_collision(p_rid)) {
		GLES1::ParticlesStorage::get_singleton()->particles_collision_free(p_rid);
		return true;
	} else if (GLES1::ParticlesStorage::get_singleton()->owns_particles_collision_instance(p_rid)) {
		GLES1::ParticlesStorage::get_singleton()->particles_collision_instance_free(p_rid);
		return true;
	} else if (GLES1::MeshStorage::get_singleton()->owns_skeleton(p_rid)) {
		GLES1::MeshStorage::get_singleton()->skeleton_free(p_rid);
		return true;
	} else if (owns_visibility_notifier(p_rid)) {
		visibility_notifier_free(p_rid);
		return true;
	} else {
		return false;
	}
}

/* DEPENDENCIES */

void Utilities::base_update_dependency(RID p_base, DependencyTracker *p_instance) {
	if (MeshStorage::get_singleton()->owns_mesh(p_base)) {
		Mesh *mesh = MeshStorage::get_singleton()->get_mesh(p_base);
		ERR_FAIL_NULL(mesh);
		p_instance->update_dependency(&mesh->dependency);
	} else if (MeshStorage::get_singleton()->owns_multimesh(p_base)) {
		MultiMesh *multimesh = MeshStorage::get_singleton()->get_multimesh(p_base);
		ERR_FAIL_NULL(multimesh);
		p_instance->update_dependency(&multimesh->dependency);
		if (multimesh->mesh.is_valid()) {
			base_update_dependency(multimesh->mesh, p_instance);
		}
	} else if (LightStorage::get_singleton()->owns_reflection_probe(p_base)) {
		Dependency *dependency = LightStorage::get_singleton()->reflection_probe_get_dependency(p_base);
		ERR_FAIL_NULL(dependency);
		p_instance->update_dependency(dependency);
	} else if (LightStorage::get_singleton()->owns_light(p_base)) {
		Light *l = LightStorage::get_singleton()->get_light(p_base);
		ERR_FAIL_NULL(l);
		p_instance->update_dependency(&l->dependency);
	} else if (ParticlesStorage::get_singleton()->owns_particles(p_base)) {
		Dependency *dependency = ParticlesStorage::get_singleton()->particles_get_dependency(p_base);
		ERR_FAIL_NULL(dependency);
		p_instance->update_dependency(dependency);
	} else if (ParticlesStorage::get_singleton()->owns_particles_collision(p_base)) {
		Dependency *dependency = ParticlesStorage::get_singleton()->particles_collision_get_dependency(p_base);
		ERR_FAIL_NULL(dependency);
		p_instance->update_dependency(dependency);
	} else if (owns_visibility_notifier(p_base)) {
		VisibilityNotifier *vn = get_visibility_notifier(p_base);
		ERR_FAIL_NULL(vn);
		p_instance->update_dependency(&vn->dependency);
	}
}

/* VISIBILITY NOTIFIER */

RID Utilities::visibility_notifier_allocate() {
	return visibility_notifier_owner.allocate_rid();
}

void Utilities::visibility_notifier_initialize(RID p_notifier) {
	visibility_notifier_owner.initialize_rid(p_notifier, VisibilityNotifier());
}

void Utilities::visibility_notifier_free(RID p_notifier) {
	VisibilityNotifier *vn = visibility_notifier_owner.get_or_null(p_notifier);
	ERR_FAIL_NULL(vn);
	vn->dependency.deleted_notify(p_notifier);
	visibility_notifier_owner.free(p_notifier);
}

void Utilities::visibility_notifier_set_aabb(RID p_notifier, const AABB &p_aabb) {
	VisibilityNotifier *vn = visibility_notifier_owner.get_or_null(p_notifier);
	ERR_FAIL_NULL(vn);
	vn->aabb = p_aabb;
	vn->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_AABB);
}

void Utilities::visibility_notifier_set_callbacks(RID p_notifier, const Callable &p_enter_callbable, const Callable &p_exit_callable) {
	VisibilityNotifier *vn = visibility_notifier_owner.get_or_null(p_notifier);
	ERR_FAIL_NULL(vn);
	vn->enter_callback = p_enter_callbable;
	vn->exit_callback = p_exit_callable;
}

AABB Utilities::visibility_notifier_get_aabb(RID p_notifier) const {
	const VisibilityNotifier *vn = visibility_notifier_owner.get_or_null(p_notifier);
	ERR_FAIL_NULL_V(vn, AABB());
	return vn->aabb;
}

void Utilities::visibility_notifier_call(RID p_notifier, bool p_enter, bool p_deferred) {
	VisibilityNotifier *vn = visibility_notifier_owner.get_or_null(p_notifier);
	ERR_FAIL_NULL(vn);

	if (p_enter) {
		if (!vn->enter_callback.is_null()) {
			if (p_deferred) {
				vn->enter_callback.call_deferred();
			} else {
				vn->enter_callback.call();
			}
		}
	} else {
		if (!vn->exit_callback.is_null()) {
			if (p_deferred) {
				vn->exit_callback.call_deferred();
			} else {
				vn->exit_callback.call();
			}
		}
	}
}

/* TIMING */

void Utilities::capture_timestamps_begin() {
	capture_timestamp("Frame Begin");
}

void Utilities::capture_timestamp(const String &p_name) {
	ERR_FAIL_COND(frames[frame].timestamp_count >= max_timestamp_query_elements);

	uint32_t idx = frames[frame].timestamp_count;
	frames[frame].timestamp_names[idx] = p_name;
	frames[frame].timestamp_cpu_values[idx] = OS::get_singleton()->get_ticks_usec();

#ifdef TOOLS_ENABLED
	if (GLES1_CONFIG->gl_minor_version >= 5) {
#ifdef GL_API_ENABLED
		if (GLES1_CONFIG->support_disjoint_timer_query && frames[frame].queries[idx] != 0) {
			glQueryCounter(frames[frame].queries[idx], GL_TIMESTAMP);
			GL_CHECK_ERROR("GLES1::Utilities::capture_timestamp: glQueryCounter");
		} else
#endif // GL_API_ENABLED
		{
			if (p_name == "Internal End") {
				glFinish();
				GL_CHECK_ERROR("GLES1::Utilities::capture_timestamp: glFinish");
			} else if (p_name == "Internal Begin" || p_name == "Frame Begin") {
				glFlush();
				GL_CHECK_ERROR("GLES1::Utilities::capture_timestamp: glFlush");
			}
			frames[frame].timestamp_result_values[idx] = OS::get_singleton()->get_ticks_usec() * 1000ULL;
		}
	}
#endif // TOOLS_ENABLED

	frames[frame].timestamp_count++;
}

void Utilities::_capture_timestamps_begin() {
	// frame is incremented at the end of the frame so this gives us the queries for frame - 2. By then they should be ready.
	if (frames[frame].timestamp_count) {
#ifdef TOOLS_ENABLED
		if (GLES1_CONFIG->gl_minor_version >= 5) {
#ifdef GL_API_ENABLED
			if (GLES1_CONFIG->support_disjoint_timer_query && frames[frame].queries[0] != 0) {
				GLint disjoint = 0;
				GLES1::Config *config = GLES1::Config::get_singleton();
				if (config && config->extensions.has("GL_EXT_disjoint_timer_query")) {
					glGetIntegerv(GL_GPU_DISJOINT_EXT, &disjoint);
					GL_CHECK_ERROR("GLES1::Utilities::_capture_timestamps_begin: glGetIntegerv GL_GPU_DISJOINT_EXT");
				}
				for (uint32_t i = 0; i < frames[frame].timestamp_count; i++) {
					if (disjoint) {
						frames[frame].timestamp_result_values[i] = 0;
					} else {
						uint64_t temp = 0;
						glGetQueryObjectui64v(frames[frame].queries[i], GL_QUERY_RESULT, &temp);
						GL_CHECK_ERROR("GLES1::Utilities::_capture_timestamps_begin: glGetQueryObjectui64v");
						frames[frame].timestamp_result_values[i] = temp;
					}
				}
			}
#endif // GL_API_ENABLED
		} else {
			memset(frames[frame].timestamp_result_values.ptr(), 0, frames[frame].timestamp_count * sizeof(uint64_t));
		}
#else
		memset(frames[frame].timestamp_result_values.ptr(), 0, frames[frame].timestamp_count * sizeof(uint64_t));
#endif // TOOLS_ENABLED
		SWAP(frames[frame].timestamp_names, frames[frame].timestamp_result_names);
		SWAP(frames[frame].timestamp_cpu_values, frames[frame].timestamp_cpu_result_values);
	}

	frames[frame].timestamp_result_count = frames[frame].timestamp_count;
	frames[frame].timestamp_count = 0;
	frames[frame].index = Engine::get_singleton()->get_frames_drawn();
	capture_timestamp("Internal Begin");
}

void Utilities::capture_timestamps_end() {
	capture_timestamp("Internal End");
	frame = (frame + 1) % FRAME_COUNT;
}

uint32_t Utilities::get_captured_timestamps_count() const {
	return frames[frame].timestamp_result_count;
}

uint64_t Utilities::get_captured_timestamps_frame() const {
	return frames[frame].index;
}

uint64_t Utilities::get_captured_timestamp_gpu_time(uint32_t p_index) const {
	ERR_FAIL_UNSIGNED_INDEX_V(p_index, frames[frame].timestamp_result_count, 0);
	return frames[frame].timestamp_result_values[p_index];
}

uint64_t Utilities::get_captured_timestamp_cpu_time(uint32_t p_index) const {
	ERR_FAIL_UNSIGNED_INDEX_V(p_index, frames[frame].timestamp_result_count, 0);
	return frames[frame].timestamp_cpu_result_values[p_index];
}

String Utilities::get_captured_timestamp_name(uint32_t p_index) const {
	ERR_FAIL_UNSIGNED_INDEX_V(p_index, frames[frame].timestamp_result_count, String());
	return frames[frame].timestamp_result_names[p_index];
}

/* MISC */

void Utilities::update_dirty_resources() {
	MaterialStorage::get_singleton()->_update_global_shader_uniforms();
	MaterialStorage::get_singleton()->_update_queued_materials();
	MeshStorage::get_singleton()->_update_dirty_skeletons();
	MeshStorage::get_singleton()->_update_dirty_multimeshes();
	TextureStorage::get_singleton()->update_texture_atlas();
}

void Utilities::set_debug_generate_wireframes(bool p_generate) {
	Config *config = Config::get_singleton();
	config->generate_wireframes = p_generate;
}

bool Utilities::has_os_feature(const String &p_feature) const {
	Config *config = Config::get_singleton();
	if (!config) {
		return false;
	}

	// TextureStorage decompresses these formats
	// on the CPU when hardware support is absent.
	//
	// However, we still first ask for hardware-support
	// for them so that we don't do CPU work unless
	// absolutely required
	if (p_feature == "s3tc" && config->s3tc_supported) {
		return config->s3tc_supported;
	}
	if (p_feature == "bptc" && config->bptc_supported) {
		return config->bptc_supported;
	}
	if (p_feature == "rgtc" && config->rgtc_supported) {
		return config->rgtc_supported;
	}

	if (
		p_feature == "s3tc" ||
		p_feature == "bptc" ||
		p_feature == "rgtc" ||
		p_feature == "etc" ||
		p_feature == "etc2" ||
		p_feature == "astc"
	) {
		// Use CPU decompression
		return true;
	}

	return false;
}

void Utilities::update_memory_info() {
}

uint64_t Utilities::get_rendering_info(RS::RenderingInfo p_info) {
	if (p_info == RS::RENDERING_INFO_TEXTURE_MEM_USED) {
		return texture_mem_cache + render_buffer_mem_cache; // Add render buffer memory to our texture mem.
	} else if (p_info == RS::RENDERING_INFO_BUFFER_MEM_USED) {
		return buffer_mem_cache;
	} else if (p_info == RS::RENDERING_INFO_VIDEO_MEM_USED) {
		return texture_mem_cache + buffer_mem_cache + render_buffer_mem_cache;
	}
	return 0;
}

String Utilities::get_video_adapter_name() const {
	const GLubyte *extension_string = glGetString(GL_RENDERER);
	GL_CHECK_ERROR("GLES1::Utilities::get_video_adapter_name");
	if (extension_string == nullptr) {
		return String();
	}

	const String rendering_device_name = String::utf8((const char *)extension_string);

	// NVIDIA suffixes all GPU model names with "/PCIe/SSE2" in OpenGL (but not Vulkan). This isn't necessary to display nowadays, so it can be trimmed.
	return rendering_device_name.trim_suffix("/PCIe/SSE2");
}

String Utilities::get_video_adapter_vendor() const {
	const GLubyte *vendor_string = glGetString(GL_VENDOR);
	GL_CHECK_ERROR("GLES1::Utilities::get_video_adapter_vendor");
	if (vendor_string == nullptr) {
		return String();
	}

	const String rendering_device_vendor = String::utf8((const char *)vendor_string);

	// NVIDIA suffixes its vendor name with " Corporation". This is neither necessary to process nor display.
	return rendering_device_vendor.trim_suffix(" Corporation");
}

String Utilities::get_video_adapter_api_version() const {
	const GLubyte *version_string = glGetString(GL_VERSION);
	GL_CHECK_ERROR("GLES1::Utilities::get_video_adapter_api_version");
	if (version_string == nullptr) {
		return String("1.5 unknown");
	}
	const String full_version = String::utf8((const char *)version_string);

	int version_start = 0;
	String api_prefix = "";

	// Mobile and WebGL drivers prefix the version string.
	if (full_version.begins_with("OpenGL ES-CM ")) {
		api_prefix = "OpenGL ES-CM "; // CM = Common Profile
	} else if (full_version.begins_with("OpenGL ES-CL ")) {
		api_prefix = "OpenGL ES-CL "; // CL = Common-Lite Profile
	} else if (full_version.begins_with("OpenGL ES ")) {
		api_prefix = "OpenGL ES ";
	} else if (full_version.begins_with("WebGL ")) {
		api_prefix = "WebGL ";
	}
	
	version_start = api_prefix.length();

	// Extract the version number (e.g., "4.6.0" or "3.2")
	String remainder = full_version.substr(version_start);
	String version_num = remainder.get_slice(" ", 0);

	// Safely parse the major and minor versions.
	int major = version_num.get_slice(".", 0).to_int();
	int minor = version_num.get_slice(".", 1).to_int();

	// If the driver hands us anything higher than OpenGL 1.5 / GLES 1.0,
	// it's a superset context.
	if (major > 1 || (major == 1 && minor > 5)) {
		// Extract the vendor-specific suffix (e.g., " NVIDIA 572.83" or " v1.r49p1...")
		int space_idx = full_version.find(" ", version_start);
		String vendor_info = space_idx != -1 ? full_version.substr(space_idx) : "";

		return vformat("1.5 (backed by %s%s)%s", api_prefix, version_num, vendor_info);
	}

	return full_version;
}

RenderingDevice::DeviceType Utilities::get_video_adapter_type() const {
	return RenderingDevice::DeviceType::DEVICE_TYPE_OTHER;
}

Size2i Utilities::get_maximum_viewport_size() const {
	Config *config = Config::get_singleton();
	if (!config) {
		return Size2i();
	}

	return Size2i(config->max_viewport_size[0], config->max_viewport_size[1]); 
}

uint32_t Utilities::get_maximum_shader_varyings() const {
	// The GLES1 driver does NOT can CANNOT compile or run shaders,
	// but if we set this to 0, then shaders that use varyings
	// will error out and fail to compile, even though they won't actually
	// do anything, and the engine will vomit shader errors that don't bite.
	//
	// So instead, we ask Vegeta to tell us what does the scouter say about
	// the shader's power levels and set it to that instead.
	// 
	// "ACtuALly, In ThE ComIcS He sAiD 8000" WHAT?! 9000?!
	return 9000;
}

uint64_t Utilities::get_maximum_uniform_buffer_size() const {
	// The GLES1 driver does NOT can CANNOT compile or run shaders,
	// but if we set this to 0, then shaders that use varyings
	// will error out and fail to compile, even though they won't actually
	// do anything, and the engine will vomit shader errors that don't bite.
	//
	// So instead, we ask Vegeta to tell us what does the scouter say about
	// the shader's power levels and set it to that instead.
	// 
	// "ACtuALly, In ThE ComIcS He sAiD 8000" WHAT?! 9000?!
	return 9000;
}

#endif // GLES1_ENABLED
