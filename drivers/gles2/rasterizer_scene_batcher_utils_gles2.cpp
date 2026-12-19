/**************************************************************************/
/*  rasterizer_scene_batcher_utils_gles2.cpp                              */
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

#include "rasterizer_scene_gles2.h"

#include "servers/rendering/rendering_server_globals.h"
#include "storage/config.h"
#include "storage/particles_storage.h"
#include "storage/utilities.h"

#ifdef GLES2_ENABLED

/* BATCH UTILS API */

bool RasterizerSceneGLES2::_batch_util_is_depth_pass() const {
    return bdata.pass_mode == PASS_MODE_SHADOW || bdata.pass_mode == PASS_MODE_DEPTH;
}

bool RasterizerSceneGLES2::_batch_util_is_depth_only_flags(uint32_t p_flags) const {
    return _batch_util_is_depth_pass() && !(p_flags & BatcherEnums::BTF_3D_USES_ALPHA_CLIP);
}

bool RasterizerSceneGLES2::_batch_util_is_depth_alpha_flags(uint32_t p_flags) const {
    return _batch_util_is_depth_pass() && (p_flags & BatcherEnums::BTF_3D_USES_ALPHA_CLIP) != 0;
}

bool RasterizerSceneGLES2::_batch_util_is_depth_only_fvf(BatcherEnums::FVF p_fvf) {
    return p_fvf == BatcherEnums::FVF_3D_DEPTH_MINIMAL || p_fvf == BatcherEnums::FVF_DEPTH_ONLY;
}

bool RasterizerSceneGLES2::_batch_util_is_depth_alpha_fvf(BatcherEnums::FVF p_fvf) {
    return p_fvf == BatcherEnums::FVF_3D_DEPTH_ALPHA_MINIMAL || p_fvf == BatcherEnums::FVF_DEPTH_ALPHA;
}

bool RasterizerSceneGLES2::_batch_util_has_vertex_colors(BatcherEnums::FVF p_fvf, uint32_t p_batch_flags) {
    return (
        ((p_fvf == BatcherEnums::FVF_UNBATCHED || p_fvf == BatcherEnums::FVF_3D_DEPTH_ALPHA_MINIMAL || p_fvf == BatcherEnums::FVF_DEPTH_ALPHA) &&
         (p_batch_flags & BatcherEnums::BTF_3D_USES_COLORS) != 0) ||
        p_fvf == BatcherEnums::FVF_3D_TIER2_COLOR ||
        p_fvf == BatcherEnums::FVF_3D_TIER3_TANGENT ||
        p_fvf == BatcherEnums::FVF_3D_TIER4_PALETTE ||
        p_fvf == BatcherEnums::FVF_3D_PALETTE_INSTANCED ||
        p_fvf == BatcherEnums::FVF_REGULAR ||
        p_fvf == BatcherEnums::FVF_INSTANCED
    );
}

bool RasterizerSceneGLES2::_batch_util_promote_to_instancing(BatcherEnums::FVF p_fvf, uint32_t p_flags) const {
	if (GLES2_CONFIG->max_vertex_attribs < 16) {
		return false;
	}
	if (p_fvf == BatcherEnums::FVF_3D_PALETTE_INSTANCED || p_fvf == BatcherEnums::FVF_INSTANCED) {
		return true;
	}
	if (p_fvf == BatcherEnums::FVF_3D_DEPTH_MINIMAL || p_fvf == BatcherEnums::FVF_3D_DEPTH_ALPHA_MINIMAL) {
		return _render_item_state.curr_batch && _render_item_state.curr_batch->mpi_palette_capacity >= 2;
	}
	return false;
}

void RasterizerSceneGLES2::_batch_util_bind_surface_static_arrays_and_ibo(const GeometryInstanceSurface *p_surface, uint64_t p_input_mask, bool p_allow_deformed_instance, uint32_t p_vertex_offset, bool p_use_wireframe, bool &r_use_index_buffer, int &r_drawn_count, GLenum &r_index_type) {
	GLES2::MeshStorage *mesh_storage = GLES2::MeshStorage::get_singleton();

	bool bind_deformed = false;
	if (p_allow_deformed_instance && p_surface->owner->data->base_type == RS::INSTANCE_MESH && p_surface->owner->mesh_instance.is_valid()) {
		GLES2::MeshInstance *mi = mesh_storage->get_mesh_instance(p_surface->owner->mesh_instance);
		const bool has_skel = mi && mi->skeleton.is_valid();
		const int blend_count = mesh_storage->mesh_get_blend_shape_count(p_surface->owner->data->base);
		bind_deformed = has_skel || blend_count > 0;
	}

	if (bind_deformed) {
		mesh_storage->mesh_instance_surface_bind_arrays_gles2(p_surface->owner->mesh_instance, p_surface->surface_index, p_input_mask);
	} else {
		mesh_storage->mesh_surface_bind_arrays_gles2(p_surface->surface, p_input_mask, p_vertex_offset);
	}

	scene_state.current_array_buffer = 0;
	scene_state.enabled_vertex_attrib_mask = static_cast<uint32_t>(
		(p_input_mask & mesh_storage->mesh_surface_get_format(p_surface->surface)) &
		((1ULL << RS::ARRAY_INDEX) - 1ULL)
	);

	GLuint index_array_gl = 0;
	if (p_use_wireframe) {
		index_array_gl = mesh_storage->mesh_surface_get_index_buffer_wireframe(p_surface->surface);
	}

	if (index_array_gl != 0) {
		// Bind wireframe IBO and use its line-expanded index count and index type.
		r_use_index_buffer = true;
		scene_state.bind_gl_element_array_buffer(index_array_gl);
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_bind_surface_static_arrays_and_ibo: glBindBuffer GL_ELEMENT_ARRAY_BUFFER wireframe");
		r_drawn_count = static_cast<int>(mesh_storage->mesh_surface_get_index_count_wireframe(p_surface->surface));
		r_index_type = mesh_storage->mesh_surface_get_index_type_wireframe(p_surface->surface);
	} else {
		index_array_gl = mesh_storage->mesh_surface_get_index_buffer(p_surface->surface, p_surface->lod_index);
		r_use_index_buffer = index_array_gl != 0;
		scene_state.bind_gl_element_array_buffer(r_use_index_buffer ? index_array_gl : 0);
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_bind_surface_static_arrays_and_ibo: glBindBuffer GL_ELEMENT_ARRAY_BUFFER");

		r_drawn_count = mesh_storage->mesh_surface_get_vertices_drawn_count(p_surface->surface);
		r_index_type = r_use_index_buffer ? mesh_storage->mesh_surface_get_index_type(p_surface->surface) : 0;
	}
}

void RasterizerSceneGLES2::_batch_util_mpi_flush_chunk(GLint p_palette_loc, const float *p_palette_buf, GLint p_color_palette_loc, const float *p_color_palette_buf, uint32_t &r_chunk_count, RS::PrimitiveType p_primitive, uint32_t p_base_indices, bool p_is_strip, const BatchBoundGeometryStateGLES2 &p_bound_state) {
	if (r_chunk_count == 0) {
		return;
	}

	glUniform4fv(p_palette_loc, static_cast<GLsizei>(r_chunk_count * 3), p_palette_buf);
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_mpi_flush_chunk: glUniform4fv transform palette");

	if (p_color_palette_loc != -1) {
		glUniform4fv(p_color_palette_loc, static_cast<GLsizei>(r_chunk_count), p_color_palette_buf);
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_mpi_flush_chunk: glUniform4fv color palette");
	}

	const uint32_t stitches = (p_is_strip && r_chunk_count > 1) ? ((r_chunk_count - 1) * 2) : 0;
	const uint32_t draw_indices = (r_chunk_count * p_base_indices) + stitches;
	_batch_util_batch_draw_bound_buffers(p_primitive, 0, draw_indices, p_bound_state);
	r_chunk_count = 0;
}

SceneShaderGLES2::ShaderVariant RasterizerSceneGLES2::_batch_util_get_batch_shader_variant() {
	// Just to make sure current code works
	return _get_batch_shader_variant();
}

void RasterizerSceneGLES2::_batch_util_begin_additive_light_gl_state(bool &r_was_blend, GLES2::SceneShaderData::BlendMode &r_was_blend_mode, bool &r_was_depth_draw) {
	r_was_blend = scene_state.current_blend_enabled;
	r_was_blend_mode = scene_state.current_blend_mode;
	r_was_depth_draw = scene_state.current_depth_draw_enabled;

	scene_state.enable_gl_blend(true);
	glBlendEquation(GL_FUNC_ADD);
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_begin_additive_light_gl_state: glBlendFuncSeparate additive");
	scene_state.enable_gl_depth_draw(false);
	glDepthFunc(GL_GEQUAL);
}

void RasterizerSceneGLES2::_batch_util_end_additive_light_gl_state(bool p_was_blend, GLES2::SceneShaderData::BlendMode p_was_blend_mode, bool p_was_depth_draw) {
	scene_state.enable_gl_blend(p_was_blend);
	if (p_was_blend) {
		scene_state.current_blend_mode = GLES2::SceneShaderData::BLEND_MODE_ADD;
		scene_state.set_gl_blend_mode(p_was_blend_mode);
	}
	scene_state.enable_gl_depth_draw(p_was_depth_draw);
	glDepthFunc(GL_GREATER);
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_end_additive_light_gl_state: restore blend and depth state");
}

bool RasterizerSceneGLES2::_batch_util_allocate_vbo_pool(BatchType::VBOPool &r_pool, uint32_t p_vbo_bytes, uint32_t p_ibo_bytes, VRAMDomain p_domain) {
	const uint64_t slab_bytes = static_cast<uint64_t>(p_vbo_bytes) + static_cast<uint64_t>(p_ibo_bytes);
	GLES2::Utilities *utils = GLES2::Utilities::get_singleton();

	if (!utils->vram_gov_can_allocate(p_domain, slab_bytes)) {
		return false;
	}

	// Ensure no half-allocated buffer handles leak before generating a fresh pair.
	if (r_pool.gl_vertex_buffer != 0) {
		glDeleteBuffers(1, &r_pool.gl_vertex_buffer);
		r_pool.gl_vertex_buffer = 0;
	}
	if (r_pool.gl_index_buffer != 0) {
		glDeleteBuffers(1, &r_pool.gl_index_buffer);
		r_pool.gl_index_buffer = 0;
	}

	glGenBuffers(1, &r_pool.gl_vertex_buffer);
	glGenBuffers(1, &r_pool.gl_index_buffer);

	bool alloc_ok = (r_pool.gl_vertex_buffer != 0 && r_pool.gl_index_buffer != 0);
	bool hit_oom = false;
	if (alloc_ok) {
		scene_state.bind_gl_array_buffer(r_pool.gl_vertex_buffer);
		glBufferData(GL_ARRAY_BUFFER, p_vbo_bytes, nullptr, GL_DYNAMIC_DRAW);
		if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
			alloc_ok = false;
			hit_oom = true;
		}
	}
	if (alloc_ok) {
		scene_state.bind_gl_element_array_buffer(r_pool.gl_index_buffer);
		glBufferData(GL_ELEMENT_ARRAY_BUFFER, p_ibo_bytes, nullptr, GL_DYNAMIC_DRAW);
		if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
			alloc_ok = false;
			hit_oom = true;
		}
	}

	scene_state.bind_gl_array_buffer(0);
	scene_state.bind_gl_element_array_buffer(0);

	if (unlikely(!alloc_ok)) {
		if (r_pool.gl_vertex_buffer != 0) {
			glDeleteBuffers(1, &r_pool.gl_vertex_buffer);
			r_pool.gl_vertex_buffer = 0;
		}
		if (r_pool.gl_index_buffer != 0) {
			glDeleteBuffers(1, &r_pool.gl_index_buffer);
			r_pool.gl_index_buffer = 0;
		}
		if (hit_oom) {
			utils->vram_gov_report_oom(slab_bytes, slab_bytes);
		}
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_allocate_vbo_pool: OOM cleanup");
		return false;
	}

	utils->vram_gov_record_alloc(p_domain, slab_bytes);
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_allocate_vbo_pool: pool allocation");
	return true;
}

void RasterizerSceneGLES2::_batch_util_reset_vbo_pools() {
	// Reset VBO index and sub-allocation cursors. We require this to
	// preserve full-scene VBO caching for our multi-pass lighting replays
	// while retaining cached_slots for frame N+1.
	if (bdata.vbo_pool.size() > BatchType::BatchData3D::SOFT_PERSISTENT_VBO_POOLS) {
		GLES2::Utilities *utils = GLES2::Utilities::get_singleton();
		const uint64_t slab_bytes = static_cast<uint64_t>(bdata.hardware_limits.max_vbo_bytes) + static_cast<uint64_t>(bdata.indices.max_size() * sizeof(uint16_t));
		const uint64_t current_frame = RSG::rasterizer->get_frame_number();
		uint32_t live_pools = bdata.vbo_pool.size();
		for (uint32_t i = 0; i < bdata.vbo_pool.size() && live_pools > BatchType::BatchData3D::SOFT_PERSISTENT_VBO_POOLS; i++) {
			BatchType::VBOPool &pool = bdata.vbo_pool[i];
			if (
				pool.gl_vertex_buffer != 0 &&
				current_frame > pool.last_used_frame &&
				(current_frame - pool.last_used_frame) >= BatchType::BatchData3D::PERSISTENT_POOL_EVICT_AGE_FRAMES
			) {
				bdata.clear_pool_cached_slots(i);
				glDeleteBuffers(1, &pool.gl_vertex_buffer);
				pool.gl_vertex_buffer = 0;
				if (pool.gl_index_buffer != 0) {
					glDeleteBuffers(1, &pool.gl_index_buffer);
					pool.gl_index_buffer = 0;
				}
				utils->vram_gov_record_free(VRAM_DOMAIN_SCENE_PERSISTENT, slab_bytes);
				live_pools--;
			}
		}
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_reset_vbo_pools: stale persistent VBO pool shrink");
	}

	bdata.advance_persistent_admission_frame();
	bdata.advance_transient_ring();
	bdata.current_vbo_index = 0;
	bdata.current_vbo_byte_offset = 0;
	bdata.current_ibo_byte_offset = 0;
	bdata.current_vbo_slot_index = 0;
}

void RasterizerSceneGLES2::_batch_util_mpi_push_transform(const Transform3D &p_xform, const Color &p_color, GLint p_palette_loc, float *p_palette_buf, GLint p_color_palette_loc, float *p_color_palette_buf, uint32_t &r_chunk_count, uint32_t p_cap, RS::PrimitiveType p_primitive, uint32_t p_base_indices, bool p_is_strip, const BatchBoundGeometryStateGLES2 &p_bound_state) {
	float *d = p_palette_buf + (r_chunk_count * 12);
	d[0] = p_xform.basis.rows[0][0];
	d[1] = p_xform.basis.rows[0][1];
	d[2] = p_xform.basis.rows[0][2];
	d[3] = p_xform.origin.x;
	d[4] = p_xform.basis.rows[1][0];
	d[5] = p_xform.basis.rows[1][1];
	d[6] = p_xform.basis.rows[1][2];
	d[7] = p_xform.origin.y;
	d[8] = p_xform.basis.rows[2][0];
	d[9] = p_xform.basis.rows[2][1];
	d[10] = p_xform.basis.rows[2][2];
	d[11] = p_xform.origin.z;

	if (p_color_palette_loc != -1) {
		float *c = p_color_palette_buf + (r_chunk_count * 4);
		c[0] = p_color.r;
		c[1] = p_color.g;
		c[2] = p_color.b;
		c[3] = p_color.a;
	}

	r_chunk_count++;
	if (r_chunk_count == p_cap) {
		_batch_util_mpi_flush_chunk(p_palette_loc, p_palette_buf, p_color_palette_loc, p_color_palette_buf, r_chunk_count, p_primitive, p_base_indices, p_is_strip, p_bound_state);
	}
}

bool RasterizerSceneGLES2::_batch_dispatch_mpi_chunks(const BatchType::Batch3D &p_batch, RS::PrimitiveType p_primitive, const BatchBoundGeometryStateGLES2 &p_bound_state, GLint p_palette_loc, GLint p_color_palette_loc, const LightData *p_cull_lights, const uint32_t *p_cull_chunk_ids, uint32_t p_cull_chunk_count, bool p_is_spot) {
	if (p_palette_loc == -1 || p_batch.mpi_palette_capacity == 0) {
		return false;
	}

	const BatchType::BItemRef3D &first_ref = bdata.item_refs[p_batch.first_item_ref];
	const uint32_t base_indices = first_ref.base_indices;
	const bool is_strip = (
		p_primitive == RS::PRIMITIVE_TRIANGLE_STRIP ||
		p_primitive == RS::PRIMITIVE_LINE_STRIP
	);
	const uint32_t max_hw_mpi = GLES2_CONFIG ? GLES2_CONFIG->max_mpi_instances : 32U;
	const uint32_t cap = MIN(p_batch.mpi_palette_capacity, max_hw_mpi);

	float palette_buf[96 * 4] = {};
	float color_palette_buf[32 * 4] = {};
	uint32_t chunk_count = 0;
	const Color white_color(1.0f, 1.0f, 1.0f, 1.0f);

	for (uint32_t r = 0; r < p_batch.num_item_refs; r++) {
		const BatchType::BItemRef3D &ref = bdata.item_refs[p_batch.first_item_ref + r];
		const GeometryInstanceSurface *surf = static_cast<const GeometryInstanceSurface *>(ref.surface);
		if (!surf || !surf->owner || ref.instance_count == 0) {
			continue;
		}
		if (
			p_cull_lights &&
			p_cull_chunk_ids &&
			p_cull_chunk_count > 0 &&
			_is_aabb_culled_by_positional_light_chunk(surf->owner->transformed_aabb, p_cull_lights, p_cull_chunk_ids, p_cull_chunk_count, p_is_spot)
		) {
			continue;
		}

		if (surf->owner->data->base_type == RS::INSTANCE_MULTIMESH) {
			MultiMeshInstanceData mm = _get_multimesh_data(surf);
			if (!mm.data) {
				continue;
			}
			const float *src_base = mm.data + (ref.instance_offset * mm.stride);
			const bool decode_colors = (p_color_palette_loc != -1) && mm.uses_colors;
			for (uint32_t inst = 0; inst < ref.instance_count; inst++) {
				Transform3D inst_xform;
				Color inst_color(1.0f, 1.0f, 1.0f, 1.0f);
				_gl_batch_decode_multimesh_instance(src_base + (inst * mm.stride), mm.format, decode_colors, mm.color_offset, inst_xform, inst_color);
				_batch_util_mpi_push_transform(ref.transform * inst_xform, inst_color, p_palette_loc, palette_buf, p_color_palette_loc, color_palette_buf, chunk_count, cap, p_primitive, base_indices, is_strip, p_bound_state);
			}
		} else {
			_batch_util_mpi_push_transform(ref.transform, white_color, p_palette_loc, palette_buf, p_color_palette_loc, color_palette_buf, chunk_count, cap, p_primitive, base_indices, is_strip, p_bound_state);
		}
	}

	_batch_util_mpi_flush_chunk(p_palette_loc, palette_buf, p_color_palette_loc, color_palette_buf, chunk_count, p_primitive, base_indices, is_strip, p_bound_state);
	return true;
}

void RasterizerSceneGLES2::_batch_util_draw_surface_instances(const GeometryInstanceSurface *p_surface, const Transform3D &p_base_transform, int p_instances, const MultiMeshInstanceData *p_mm, RID p_shader_version, SceneShaderGLES2::ShaderVariant p_variant, uint64_t p_spec_constants, bool p_set_instancing_color, bool p_use_index_buffer, GLenum p_primitive_gl, int p_drawn_count, GLenum p_index_type, uint32_t p_index_offset) {
	if (!p_surface || !p_surface->owner || p_instances <= 0 || p_drawn_count <= 0) {
		return;
	}
	if (p_use_index_buffer && p_index_type == GL_UNSIGNED_INT && !GLES2_CONFIG->support_32_bits_indices) {
		return;
	}
	const uint32_t index_size = (p_index_type == GL_UNSIGNED_INT) ? sizeof(uint32_t) : sizeof(uint16_t);
	const void *index_byte_offset_ptr = reinterpret_cast<const void *>(static_cast<uintptr_t>(p_index_offset) * static_cast<uintptr_t>(index_size));

	GLES2::MaterialStorage *material_storage = GLES2::MaterialStorage::get_singleton();
	const GLint world_xform_loc = material_storage->shaders.scene_shader.version_get_uniform(SceneShaderGLES2::WORLD_TRANSFORM, p_shader_version, p_variant, p_spec_constants);
	const RS::InstanceType base_type = p_surface->owner->data->base_type;
	const bool is_multimesh = (base_type == RS::INSTANCE_MULTIMESH);
	const bool is_particles = (base_type == RS::INSTANCE_PARTICLES);

	if (is_particles) {
		GLES2::ParticlesStorage *particles_storage = GLES2::ParticlesStorage::get_singleton();
		LocalVector<GLES2::ParticlesStorage::ParticleInstanceData3D> particle_data;
		if (!particles_storage || !particles_storage->particles_get_instance_data_3d(p_surface->owner->data->base, particle_data)) {
			return;
		}

		const GLint instance_custom_loc = material_storage->shaders.scene_shader.version_get_uniform(SceneShaderGLES2::INSTANCE_CUSTOM_DATA, p_shader_version, p_variant, p_spec_constants);
		const GLuint color_attrib_slot = p_set_instancing_color ? 15U : static_cast<GLuint>(RS::ARRAY_COLOR);
		const bool color_array_was_enabled = !p_set_instancing_color && (
			(scene_state.enabled_vertex_attrib_mask & (1U << RS::ARRAY_COLOR)) != 0
		);
		if (color_array_was_enabled) {
			glDisableVertexAttribArray(RS::ARRAY_COLOR);
		}

		float mat_buf[16] = {};
		const int count = MIN(p_instances, (int)particle_data.size());
		for (int inst = 0; inst < count; inst++) {
			const GLES2::ParticlesStorage::ParticleInstanceData3D &pd = particle_data[inst];
			// Inactive particles are zero-scaled in particles_copy.glsl.
			if (pd.xform[0] == 0.0f && pd.xform[1] == 0.0f && pd.xform[2] == 0.0f &&
					pd.xform[4] == 0.0f && pd.xform[5] == 0.0f && pd.xform[6] == 0.0f &&
					pd.xform[8] == 0.0f && pd.xform[9] == 0.0f && pd.xform[10] == 0.0f) {
				continue;
			}

			Transform3D xform;
			xform.basis.rows[0] = Vector3(pd.xform[0], pd.xform[1], pd.xform[2]);
			xform.origin.x = pd.xform[3];
			xform.basis.rows[1] = Vector3(pd.xform[4], pd.xform[5], pd.xform[6]);
			xform.origin.y = pd.xform[7];
			xform.basis.rows[2] = Vector3(pd.xform[8], pd.xform[9], pd.xform[10]);
			xform.origin.z = pd.xform[11];

			if (world_xform_loc != -1) {
				const Transform3D write_xform = p_base_transform * xform;
				GLES2::MaterialStorage::store_transform(write_xform, mat_buf);
				glUniformMatrix4fv(world_xform_loc, 1, GL_FALSE, mat_buf);
			}

			if (instance_custom_loc != -1) {
				glUniform4f(instance_custom_loc, pd.custom[0], pd.custom[1], pd.custom[2], pd.custom[3]);
			}

			glVertexAttrib4f(color_attrib_slot, pd.color[0], pd.color[1], pd.color[2], pd.color[3]);

			_batch_util_draw_surface_instances_draw_call(p_use_index_buffer, index_byte_offset_ptr, p_primitive_gl, p_drawn_count, p_index_type);
			_record_draw_call_info(scene_state.current_render_info);
		}

		if (instance_custom_loc != -1) {
			glUniform4f(instance_custom_loc, 0.0f, 0.0f, 0.0f, 0.0f);
		}
		glVertexAttrib4f(color_attrib_slot, 1.0f, 1.0f, 1.0f, 1.0f);
		if (color_array_was_enabled) {
			glEnableVertexAttribArray(RS::ARRAY_COLOR);
		}
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_draw_surface_instances: particles 3d draw");
		return;
	}

	if (!is_multimesh && p_instances == 1) {
		if (world_xform_loc != -1) {
			float mat_buf[16] = {};
			GLES2::MaterialStorage::store_transform(p_base_transform, mat_buf);
			glUniformMatrix4fv(world_xform_loc, 1, GL_FALSE, mat_buf);
		}
		if (p_set_instancing_color) {
			glVertexAttrib4f(15, 1.0f, 1.0f, 1.0f, 1.0f);
		}
		_batch_util_draw_surface_instances_draw_call(p_use_index_buffer, index_byte_offset_ptr, p_primitive_gl, p_drawn_count, p_index_type);
		_record_draw_call_info(scene_state.current_render_info);
		return;
	}

	MultiMeshInstanceData local_mm;
	const MultiMeshInstanceData *mm = p_mm;
	if (is_multimesh && !mm) {
		local_mm = _get_multimesh_data(p_surface);
		mm = &local_mm;
	}

	const bool has_mesh_color_array = !p_surface->color_cache.is_empty();
	const bool apply_inst_color = is_multimesh && mm && mm->uses_colors && (p_set_instancing_color || !has_mesh_color_array);
	const GLuint color_attrib_slot = p_set_instancing_color ? 15U : static_cast<GLuint>(RS::ARRAY_COLOR);

	Color inst_color(1.0f, 1.0f, 1.0f, 1.0f);
	float mat_buf[16] = {};
	for (int inst = 0; inst < p_instances; inst++) {
		Transform3D xform;
		if (is_multimesh && mm && mm->data) {
			_gl_batch_decode_multimesh_instance(mm->data + (inst * mm->stride), mm->format, mm->uses_colors, mm->color_offset, xform, inst_color);
		}

		if (world_xform_loc != -1) {
			const Transform3D write_xform = p_base_transform * xform;
			GLES2::MaterialStorage::store_transform(write_xform, mat_buf);
			glUniformMatrix4fv(world_xform_loc, 1, GL_FALSE, mat_buf);
		}

		if (apply_inst_color) {
			glVertexAttrib4f(color_attrib_slot, inst_color.r, inst_color.g, inst_color.b, inst_color.a);
		}

		_batch_util_draw_surface_instances_draw_call(p_use_index_buffer, index_byte_offset_ptr, p_primitive_gl, p_drawn_count, p_index_type);
		_record_draw_call_info(scene_state.current_render_info);
	}
}

void RasterizerSceneGLES2::_batch_util_draw_item_ref_instances(const BatchType::BItemRef3D &p_ref, RID p_shader_version, SceneShaderGLES2::ShaderVariant p_variant, uint64_t p_spec_constants, bool p_promote_to_instancing, bool p_use_index_buffer, GLenum p_primitive_gl, int p_drawn_count, GLenum p_index_type, uint32_t p_index_offset) {
	const GeometryInstanceSurface *surf = static_cast<const GeometryInstanceSurface *>(p_ref.surface);
	if (!surf || !surf->owner || p_ref.instance_count == 0) {
		return;
	}
	const bool is_multimesh = (surf->owner->data->base_type == RS::INSTANCE_MULTIMESH);
	const int instances = is_multimesh ? static_cast<int>(p_ref.instance_count) : 1;
	MultiMeshInstanceData mm;
	if (is_multimesh) {
		mm = _get_multimesh_data(surf);
		if (mm.data) {
			mm.data += (p_ref.instance_offset * mm.stride);
		}
	}
	_batch_util_draw_surface_instances(surf, p_ref.transform, instances, is_multimesh ? &mm : nullptr, p_shader_version, p_variant, p_spec_constants, is_multimesh && p_promote_to_instancing, p_use_index_buffer, p_primitive_gl, p_drawn_count, p_index_type, p_index_offset);
}

void RasterizerSceneGLES2::_batch_util_batch_draw_bound_buffers(RS::PrimitiveType p_primitive, uint32_t p_offset, uint32_t p_count, const BatchBoundGeometryStateGLES2 &p_state) {
	if (!p_state.valid) {
		return;
	}

	const uint32_t draw_count = (p_count > 0) ? p_count : p_state.default_draw_count;
	if (draw_count == 0) {
		return;
	}
	GLES2::Utilities *utils = GLES2::Utilities::get_singleton();
	const GLenum primitive_gl = _gl_get_primitive_type(p_primitive);

	if (p_state.use_index_buffer) {
		const size_t byte_ofs = p_state.ibo_byte_ofs + (static_cast<size_t>(p_offset) * p_state.index_size);
		glDrawElements(primitive_gl, draw_count, p_state.index_type, (const void *)(uintptr_t)byte_ofs);
		if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
			const uint64_t slab_headroom = static_cast<uint64_t>(bdata.hardware_limits.max_vbo_bytes) + static_cast<uint64_t>(bdata.indices.max_size() * sizeof(uint16_t));
			utils->vram_gov_report_oom(0, slab_headroom);
		}
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_batch_draw_bound_buffers: glDrawElements");
	} else {
		glDrawArrays(primitive_gl, p_offset, draw_count);
		if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
			const uint64_t slab_headroom = static_cast<uint64_t>(bdata.hardware_limits.max_vbo_bytes) + static_cast<uint64_t>(bdata.indices.max_size() * sizeof(uint16_t));
			utils->vram_gov_report_oom(0, slab_headroom);
		}
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_batch_draw_bound_buffers: glDrawArrays");
	}

	_budget_record_geometry(p_primitive, draw_count);
	_record_draw_call_info(scene_state.current_render_info);
}

bool RasterizerSceneGLES2::_batch_util_batch_bind_generic_buffers(bool p_has_color, BatchBoundGeometryStateGLES2 &r_state) {
	r_state = BatchBoundGeometryStateGLES2();

	const bool use_transient = _render_item_state.curr_batch && _render_item_state.curr_batch->use_transient_vbo;
	uint32_t vbo_idx = _render_item_state.curr_batch ? _render_item_state.curr_batch->vbo_index : 0;
	uint32_t gl_vbo = 0;
	uint32_t gl_ibo = 0;

	if (use_transient && vbo_idx < BatchType::BatchData3D::TRANSIENT_RING_SIZE) {
		gl_vbo = bdata.transient_vbo_ring[vbo_idx].gl_vertex_buffer;
		gl_ibo = bdata.transient_vbo_ring[vbo_idx].gl_index_buffer;
	} else if (bdata.vbo_pool.size() > vbo_idx) {
		gl_vbo = bdata.vbo_pool[vbo_idx].gl_vertex_buffer;
		gl_ibo = bdata.vbo_pool[vbo_idx].gl_index_buffer;
	}

	if (gl_vbo == 0 || (gl_ibo == 0 && bdata.indices.size() == 0)) {
		return false;
	}

	const bool is_depth_only = _batch_util_is_depth_only_fvf(bdata.fvf);
	const bool is_depth_alpha = _batch_util_is_depth_alpha_fvf(bdata.fvf);
	const bool is_tier1 = (bdata.fvf == BatcherEnums::FVF_3D_TIER1_BASE);
	const bool is_tier2 = (bdata.fvf == BatcherEnums::FVF_3D_TIER2_COLOR);
	const bool is_tier3 = (bdata.fvf == BatcherEnums::FVF_3D_TIER3_TANGENT);

	uint32_t stride = bdata.unit_vertices.get_unit_size_bytes();

	scene_state.bind_gl_array_buffer(gl_vbo);
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_batch_bind_generic_buffers: glBindBuffer ARRAY_BUFFER");

	const size_t vbo_byte_ofs = _render_item_state.curr_batch ? _render_item_state.curr_batch->vbo_byte_offset : 0;
	const size_t ibo_byte_ofs = _render_item_state.curr_batch ? _render_item_state.curr_batch->ibo_byte_offset : 0;

	size_t pos_ofs = vbo_byte_ofs;
	size_t norm_ofs = vbo_byte_ofs;
	size_t uv_ofs = vbo_byte_ofs;
	size_t uv2_ofs = vbo_byte_ofs;
	size_t col_ofs = vbo_byte_ofs;
	size_t tan_ofs = vbo_byte_ofs;
	size_t m_idx_ofs = vbo_byte_ofs;

	if (is_depth_only) {
		pos_ofs += offsetof(BatchType::BatchVertex3DDepthMinimal, pos);
		m_idx_ofs += offsetof(BatchType::BatchVertex3DDepthMinimal, matrix_index);
	} else if (is_depth_alpha) {
		pos_ofs += offsetof(BatchType::BatchVertex3DDepthAlphaMinimal, pos);
		uv_ofs += offsetof(BatchType::BatchVertex3DDepthAlphaMinimal, uv);
		col_ofs += offsetof(BatchType::BatchVertex3DDepthAlphaMinimal, color);
		m_idx_ofs += offsetof(BatchType::BatchVertex3DDepthAlphaMinimal, matrix_index);
	} else if (is_tier1) {
		pos_ofs += offsetof(BatchType::BatchVertex3DTier1, pos);
		norm_ofs += offsetof(BatchType::BatchVertex3DTier1, normal);
		uv_ofs += offsetof(BatchType::BatchVertex3DTier1, uv);
	} else if (is_tier2) {
		pos_ofs += offsetof(BatchType::BatchVertex3DTier2, pos);
		col_ofs += offsetof(BatchType::BatchVertex3DTier2, color);
		norm_ofs += offsetof(BatchType::BatchVertex3DTier2, normal);
		uv_ofs += offsetof(BatchType::BatchVertex3DTier2, uv);
		uv2_ofs += offsetof(BatchType::BatchVertex3DTier2, uv2);
	} else if (is_tier3) {
		pos_ofs += offsetof(BatchType::BatchVertex3DTier3, pos);
		col_ofs += offsetof(BatchType::BatchVertex3DTier3, color);
		norm_ofs += offsetof(BatchType::BatchVertex3DTier3, normal);
		uv_ofs += offsetof(BatchType::BatchVertex3DTier3, uv);
		uv2_ofs += offsetof(BatchType::BatchVertex3DTier3, uv2);
		tan_ofs += offsetof(BatchType::BatchVertex3DTier3, tangent);
	} else { // tier 4
		pos_ofs += offsetof(BatchType::BatchVertex3DTier4, pos);
		col_ofs += offsetof(BatchType::BatchVertex3DTier4, color);
		norm_ofs += offsetof(BatchType::BatchVertex3DTier4, normal);
		uv_ofs += offsetof(BatchType::BatchVertex3DTier4, uv);
		uv2_ofs += offsetof(BatchType::BatchVertex3DTier4, uv2);
		tan_ofs += offsetof(BatchType::BatchVertex3DTier4, tangent);
		m_idx_ofs += offsetof(BatchType::BatchVertex3DTier4, matrix_index);
	}

	uint32_t desired_mask = (1U << RS::ARRAY_VERTEX);
	glVertexAttribPointer(RS::ARRAY_VERTEX, 3, GL_FLOAT, GL_FALSE, stride, (const void *)pos_ofs);

	if (is_depth_alpha) {
		desired_mask |= (1U << RS::ARRAY_TEX_UV);
		glVertexAttribPointer(RS::ARRAY_TEX_UV, 2, GL_FLOAT, GL_FALSE, stride, (const void *)uv_ofs);
		if (p_has_color) {
			desired_mask |= (1U << RS::ARRAY_COLOR);
			glVertexAttribPointer(RS::ARRAY_COLOR, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, (const void *)col_ofs);
		} else {
			glVertexAttrib4f(RS::ARRAY_COLOR, 1.0f, 1.0f, 1.0f, 1.0f);
		}
	} else if (!is_depth_only) {
		desired_mask |= (1U << RS::ARRAY_NORMAL) | (1U << RS::ARRAY_TEX_UV);
		glVertexAttribPointer(RS::ARRAY_NORMAL, 3, GL_BYTE, GL_TRUE, stride, (const void *)norm_ofs);
		glVertexAttribPointer(RS::ARRAY_TEX_UV, 2, GL_FLOAT, GL_FALSE, stride, (const void *)uv_ofs);

		if (!is_tier1 && p_has_color) {
			desired_mask |= (1U << RS::ARRAY_COLOR);
			glVertexAttribPointer(RS::ARRAY_COLOR, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, (const void *)col_ofs);
		} else {
			glVertexAttrib4f(RS::ARRAY_COLOR, 1.0f, 1.0f, 1.0f, 1.0f);
		}

		if (!is_tier1) {
			desired_mask |= (1U << RS::ARRAY_TEX_UV2);
			glVertexAttribPointer(RS::ARRAY_TEX_UV2, 2, GL_FLOAT, GL_FALSE, stride, (const void *)uv2_ofs);
		} else {
			glVertexAttrib2f(RS::ARRAY_TEX_UV2, 0.0f, 0.0f);
		}

		if (!is_tier1 && !is_tier2) {
			desired_mask |= (1U << RS::ARRAY_TANGENT);
			glVertexAttribPointer(RS::ARRAY_TANGENT, 4, GL_BYTE, GL_TRUE, stride, (const void *)tan_ofs);
		} else {
			glVertexAttrib4f(RS::ARRAY_TANGENT, 1.0f, 0.0f, 0.0f, 1.0f);
		}
	}

	scene_state.set_gl_vertex_attrib_mask(desired_mask);

	// Ensure instancing attribute slots (12-15) are disabled and set to identity defaults
	// so no state leaks occur from immediate MultiMesh draws.
	_gl_reset_instancing_attributes();

	const uint32_t batch_flags = _render_item_state.curr_batch ? _render_item_state.curr_batch->flags : 0U;
	if (_batch_util_promote_to_instancing(bdata.fvf, batch_flags)) {
		glEnableVertexAttribArray(12);
		glVertexAttribPointer(12, 4, GL_UNSIGNED_BYTE, GL_FALSE, stride, (const void *)m_idx_ofs);
		glVertexAttrib4f(15, 1.0f, 1.0f, 1.0f, 1.0f);
		scene_state.instancing_attribs_dirty = true;
	}
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_batch_bind_generic_buffers: glVertexAttribPointers setup");

	scene_state.bind_gl_element_array_buffer(gl_ibo);
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_batch_bind_generic_buffers: glBindBuffer ELEMENT_ARRAY_BUFFER");

	r_state.valid = true;
	r_state.is_single_mesh = false;
	r_state.use_index_buffer = true;
	r_state.index_type = GL_UNSIGNED_SHORT;
	r_state.index_size = sizeof(uint16_t);
	r_state.ibo_byte_ofs = ibo_byte_ofs;
	r_state.default_draw_count = (gl_ibo != 0 && _render_item_state.curr_batch) ? _render_item_state.curr_batch->num_indices : static_cast<uint32_t>(bdata.indices.size());
	return true;
}

void RasterizerSceneGLES2::_batch_util_draw_surface_instances_draw_call(bool &r_use_index_buffer, const void *p_index_client_ptr, GLenum p_primitive_gl, int p_drawn_count, GLenum &r_index_type) {
	if (r_use_index_buffer) {
		glDrawElements(p_primitive_gl, p_drawn_count, r_index_type, p_index_client_ptr);
	} else {
		glDrawArrays(p_primitive_gl, 0, p_drawn_count);
	}
}

template <RasterizerSceneGLES2::BatchLaneGLES2 p_lane>
void RasterizerSceneGLES2::_batch_util_draw_surface_ranges(const LaneDrawContextGLES2 &p_ctx, SceneShaderGLES2::ShaderVariant p_variant, uint64_t p_spec_constants, const uint32_t *p_cull_chunk_ids, uint32_t p_cull_chunk_count, AdditiveLightType p_light_type) {
	if constexpr (p_lane == LANE_BRI_SMDD) {
		if (!p_ctx.bound_state || !p_ctx.bound_state->valid) {
			return;
		}
	} else if constexpr (p_lane == LANE_SMSG) {
		if (!p_ctx.batch || !p_ctx.shader || !p_ctx.surface) {
			return;
		}
	} else if constexpr (p_lane == LANE_RSII) {
		if (!p_ctx.surface || !p_ctx.shader) {
			return;
		}
	}

	GLES2::MeshStorage *mesh_storage = GLES2::MeshStorage::get_singleton();
	uint32_t range_count = 0U;
	if (p_ctx.surface && p_ctx.surface->surface && p_ctx.surface->lod_index == 0) {
		range_count = mesh_storage->mesh_surface_get_draw_range_count(p_ctx.surface->surface);
	}
	const bool use_ranges = (range_count > 1U) && (p_lane != LANE_BRI_SMDD || p_ctx.bound_state->is_single_mesh);
	const uint32_t loop_count = use_ranges ? range_count : 1U;

	for (uint32_t dr = 0; dr < loop_count; dr++) {
		const GLES2::Mesh::Surface::DrawRange *range = nullptr;
		if (use_ranges) {
			range = mesh_storage->mesh_surface_get_draw_range(p_ctx.surface->surface, dr);
			if (!range) {
				continue;
			}
		}

		if constexpr (p_lane == LANE_BRI_SMDD) {
			if (use_ranges) {
				BatchBoundGeometryStateGLES2 range_state = *p_ctx.bound_state;
				if (!_batch_bind_single_mesh_draw_buffers(p_ctx.has_vertex_colors, range_state, range->vertex_offset)) {
					continue;
				}
				const uint32_t draw_cnt = (range->index_count > 0) ? range->index_count : range->vertex_count;
				const uint32_t draw_ofs = range_state.use_index_buffer ? range->index_offset : 0U;
				_batch_util_batch_draw_bound_buffers(p_ctx.primitive, draw_ofs, draw_cnt, range_state);
			} else {
				_batch_util_batch_draw_bound_buffers(p_ctx.primitive, 0, p_ctx.draw_count, *p_ctx.bound_state);
			}
		} else {
			bool use_ibo = p_ctx.use_index_buffer;
			int draw_cnt = p_ctx.drawn_count;
			GLenum idx_type = p_ctx.index_type;
			uint32_t i_offset = 0;

			if (use_ranges) {
				const bool use_wireframe = (p_ctx.primitive_gl == GL_LINES && p_ctx.primitive == RS::PRIMITIVE_TRIANGLES);
				_batch_util_bind_surface_static_arrays_and_ibo(p_ctx.surface, p_ctx.input_mask, p_lane == LANE_RSII, range->vertex_offset, use_wireframe, use_ibo, draw_cnt, idx_type);
				if (use_wireframe) {
					// Wireframe IBO stores 2 line indices per triangle index (or per unindexed vertex).
					i_offset = (range->index_count > 0) ? (range->index_offset * 2U) : (range->vertex_offset * 2U);
					draw_cnt = static_cast<int>((range->index_count > 0 ? range->index_count : range->vertex_count) * 2U);
				} else {
					i_offset = range->index_offset;
					draw_cnt = (range->index_count > 0) ? static_cast<int>(range->index_count) : static_cast<int>(range->vertex_count);
				}
			}

			if constexpr (p_lane == LANE_SMSG) {
				const LightData *cull_lights = (p_light_type == ADDITIVE_LIGHT_OMNI) ? scene_state.omni_lights : scene_state.spot_lights;
				for (uint32_t r = 0; r < p_ctx.batch->num_item_refs; r++) {
					const BatchType::BItemRef3D &ref = bdata.item_refs[p_ctx.batch->first_item_ref + r];
					if (p_cull_chunk_ids && p_cull_chunk_count > 0) {
						const GeometryInstanceSurface *surf = static_cast<const GeometryInstanceSurface *>(ref.surface);
						if (!surf || !surf->owner || ref.instance_count == 0) {
							continue;
						}
						const LocalVector<uint32_t> &light_cache = (p_light_type == ADDITIVE_LIGHT_OMNI) ? surf->owner->omni_light_gl_cache : surf->owner->spot_light_gl_cache;
						if (!_light_cache_has_any_in_chunk(light_cache, p_cull_chunk_ids, p_cull_chunk_count) || _is_aabb_culled_by_positional_light_chunk(surf->owner->transformed_aabb, cull_lights, p_cull_chunk_ids, p_cull_chunk_count, p_light_type == ADDITIVE_LIGHT_SPOT)) {
							continue;
						}
					}
					_batch_util_draw_item_ref_instances(ref, p_ctx.shader->version, p_variant, p_spec_constants, p_ctx.promote_to_instancing, use_ibo, p_ctx.primitive_gl, draw_cnt, idx_type, i_offset);
				}
			} else if constexpr (p_lane == LANE_RSII) {
				_batch_util_draw_surface_instances(p_ctx.surface, p_ctx.world_xform, p_ctx.instances, p_ctx.mm, p_ctx.shader->version, p_variant, p_spec_constants, p_ctx.promote_to_instancing, use_ibo, p_ctx.primitive_gl, draw_cnt, idx_type, i_offset);
			}
		}
	}
}

template <RasterizerSceneGLES2::BatchLaneGLES2 p_lane, RasterizerSceneGLES2::AdditiveLightType p_light_type>
void RasterizerSceneGLES2::_batch_util_dispatch_lane_draw(const LaneDrawContextGLES2 &p_ctx, SceneShaderGLES2::ShaderVariant p_variant, uint64_t p_spec_constants, GLint p_palette_loc, GLint p_color_palette_loc, const uint32_t *p_cull_chunk_ids, uint32_t p_cull_chunk_count) {
	if constexpr (p_lane == LANE_MPI) {
		if (p_ctx.batch && p_ctx.bound_state && p_ctx.bound_state->valid) {
			const LightData *cull_lights = (p_light_type == ADDITIVE_LIGHT_OMNI) ? scene_state.omni_lights : scene_state.spot_lights;
			_batch_dispatch_mpi_chunks(*p_ctx.batch, p_ctx.primitive, *p_ctx.bound_state, p_palette_loc, p_color_palette_loc, cull_lights, p_cull_chunk_ids, p_cull_chunk_count, p_light_type == ADDITIVE_LIGHT_SPOT);
		}
	} else {
		_batch_util_draw_surface_ranges<p_lane>(p_ctx, p_variant, p_spec_constants, p_cull_chunk_ids, p_cull_chunk_count, p_light_type);
	}
}

template <RasterizerSceneGLES2::AdditiveLightType p_light_type>
void RasterizerSceneGLES2::_batch_util_upload_additive_light_chunk_uniforms(const uint32_t *p_light_ids, uint32_t p_count, RID p_version, SceneShaderGLES2::ShaderVariant p_variant, uint64_t p_spec_constants) {
	if constexpr (p_light_type == ADDITIVE_LIGHT_OMNI || p_light_type == ADDITIVE_LIGHT_SPOT) {
		GLES2::MaterialStorage *material_storage = GLES2::MaterialStorage::get_singleton();
		const LightData *lights = (p_light_type == ADDITIVE_LIGHT_OMNI) ? scene_state.omni_lights : scene_state.spot_lights;
		constexpr SceneShaderGLES2::Uniforms count_uniform = (p_light_type == ADDITIVE_LIGHT_OMNI) ? SceneShaderGLES2::OMNI_LIGHT_COUNT : SceneShaderGLES2::SPOT_LIGHT_COUNT;

		material_storage->shaders.scene_shader.version_set_uniform(count_uniform, static_cast<int>(p_count), p_version, p_variant, p_spec_constants);
		// Vertex-stage shadow coordinate is only valid for single-light shadowed draws.
		bool pos_shadow_active = (p_count == 1U && lights[p_light_ids[0]].shadow_opacity > 0.001f);
		if (pos_shadow_active) {
			const uint32_t light_id = p_light_ids[0];
			GLES2::LightInstance *li = (p_light_type == ADDITIVE_LIGHT_OMNI) ? scene_state.omni_light_sort[light_id].instance : scene_state.spot_light_sort[light_id].instance;

			if (li && li->shadow_id >= 0 && scene_state.current_shadow_atlas.is_valid()) {
				const ShadowData &shadow_data = scene_state.positional_shadows[li->shadow_id];
				const Projection shadow_mtx = _gl_array_to_projection(shadow_data.shadow_matrix);
				const Vector3 light_pos(shadow_data.light_position[0], shadow_data.light_position[1], shadow_data.light_position[2]);

				material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::POSITIONAL_SHADOW_MATRIX, shadow_mtx, p_version, p_variant, p_spec_constants);
				material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::POSITIONAL_LIGHT_POSITION, light_pos, p_version, p_variant, p_spec_constants);
				material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::POSITIONAL_SHADOW_NORMAL_BIAS, shadow_data.shadow_normal_bias, p_version, p_variant, p_spec_constants);
				material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::POSITIONAL_SHADOW_ATLAS_PIXEL_SIZE, shadow_data.shadow_atlas_pixel_size, p_version, p_variant, p_spec_constants);

				// Bind positional shadow map to texunit:-3 and immediately restore
				// active texture unit to GL_TEXTURE0.
				const GLuint shadow_tex = GLES2::LightStorage::get_singleton()->light_instance_get_shadow_texture(li->self, scene_state.current_shadow_atlas);
				glActiveTexture(GL_TEXTURE0 + GLES2_CONFIG->max_texture_image_units - 3);
				if constexpr (p_light_type == ADDITIVE_LIGHT_OMNI) {
					glBindTexture(GL_TEXTURE_CUBE_MAP, shadow_tex);
				} else {
					glBindTexture(GL_TEXTURE_2D, shadow_tex);
				}
				glActiveTexture(GL_TEXTURE0);
				GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_upload_additive_light_chunk_uniforms: bind positional shadow texture");
			} else {
				pos_shadow_active = false;
			}
		}
		material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::POSITIONAL_SHADOW_ENABLED, pos_shadow_active, p_version, p_variant, p_spec_constants);

		if constexpr (p_light_type == ADDITIVE_LIGHT_SPOT) {
			bool spot_projector_active = (
				p_count == 1U &&
				scene_state.spot_projectors != nullptr &&
				scene_state.spot_projectors[p_light_ids[0]].active
			);
			if (spot_projector_active) {
				const SpotProjectorData &proj_data = scene_state.spot_projectors[p_light_ids[0]];
				const GLuint proj_tex = GLES2::TextureStorage::get_singleton()->texture_get_texid(proj_data.texture);
				if (proj_tex != 0) {
					const Projection proj_mtx = _gl_array_to_projection(proj_data.matrix);
					material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::SPOT_PROJECTOR_MATRIX, proj_mtx, p_version, p_variant, p_spec_constants);

					// Bind spot projector texture to texunit:-7 and immediately restore GL_TEXTURE0.
					glActiveTexture(GL_TEXTURE0 + GLES2_CONFIG->max_texture_image_units - 7);
					glBindTexture(GL_TEXTURE_2D, proj_tex);
					glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
					glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
					glActiveTexture(GL_TEXTURE0);
					GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_upload_additive_light_chunk_uniforms: bind spot projector texture");
				} else {
					spot_projector_active = false;
				}
			}
			material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::SPOT_PROJECTOR_ENABLED, spot_projector_active, p_version, p_variant, p_spec_constants);
		}

		GLint current_program = 0;
		glGetIntegerv(GL_CURRENT_PROGRAM, &current_program);
		if (unlikely(current_program <= 0)) {
			return;
		}
		const SceneState::ProgramAdditiveLightLocations &locs = scene_state.get_or_query_additive_light_locations(static_cast<GLuint>(current_program));
		const SceneState::AdditiveLightSlotLocations *slots = (p_light_type == ADDITIVE_LIGHT_OMNI) ? locs.omni : locs.spot;

		for (uint32_t slot = 0; slot < p_count; slot++) {
			const LightData &light = lights[p_light_ids[slot]];
			if (slots[slot].position_inv_radius != -1) {
				glUniform4f(slots[slot].position_inv_radius, light.position[0], light.position[1], light.position[2], light.inv_radius);
			}
			if (slots[slot].direction_size != -1) {
				glUniform4f(slots[slot].direction_size, light.direction[0], light.direction[1], light.direction[2], light.size);
			}
			if (slots[slot].color_attenuation != -1) {
				glUniform4f(slots[slot].color_attenuation, light.color[0], light.color[1], light.color[2], light.attenuation);
			}
			if (slots[slot].cone_attenuation_angle_specular_shadow != -1) {
				glUniform4f(slots[slot].cone_attenuation_angle_specular_shadow, light.inv_spot_attenuation, light.cos_spot_angle, light.specular_amount, light.shadow_opacity);
			}
		}
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_upload_additive_light_chunk_uniforms: glUniform4f");
	}
}

template <RasterizerSceneGLES2::BatchLaneGLES2 p_lane, RasterizerSceneGLES2::AdditiveLightType p_light_type>
void RasterizerSceneGLES2::_batch_util_dispatch_positional_light_chunks(const LocalVector<uint32_t> &p_unique_lights, const LaneDrawContextGLES2 &p_ctx, SceneShaderGLES2::ShaderVariant p_additive_variant, uint64_t p_pass_spec, GLint p_palette_loc, GLint p_color_palette_loc) {
	const uint32_t light_count = p_unique_lights.size();
	if (light_count == 0) {
		return;
	}
	const LightData *lights = (p_light_type == ADDITIVE_LIGHT_OMNI) ? scene_state.omni_lights : scene_state.spot_lights;
	const uint32_t max_chunk = MAX(1U, MIN(SceneState::MAX_ADDITIVE_BATCH_LIGHTS, static_cast<uint32_t>(GLES2_CONFIG->max_lights_per_object)));
	const uint32_t *ids_ptr = p_unique_lights.ptr();

	// Pack unshadowed lights into multi-light chunks and dispatch shadowed or projector lights individually
	// so slot 0 shadow coord, texunit:-3 shadow maps, and texunit:-7 spot projectors stay isolated per light.
	uint32_t unshadowed_chunk[SceneState::MAX_ADDITIVE_BATCH_LIGHTS] = {};
	uint32_t unshadowed_count = 0;
	bool bound_shadow_texture = false;
	bool bound_projector_texture = false;

	for (uint32_t i = 0; i < light_count; i++) {
		const uint32_t light_id = ids_ptr[i];
		const bool has_shadow = (lights[light_id].shadow_opacity > 0.001f);
		const bool has_projector = (
			p_light_type == ADDITIVE_LIGHT_SPOT &&
			scene_state.spot_projectors != nullptr &&
			scene_state.spot_projectors[light_id].active
		);
		if (has_shadow || has_projector) {
			_batch_util_upload_additive_light_chunk_uniforms<p_light_type>(&light_id, 1U, p_ctx.shader->version, p_additive_variant, p_pass_spec);
			_batch_util_dispatch_lane_draw<p_lane, p_light_type>(p_ctx, p_additive_variant, p_pass_spec, p_palette_loc, p_color_palette_loc, &light_id, 1U);
			if (has_shadow) {
				bound_shadow_texture = true;
			}
			if (has_projector) {
				bound_projector_texture = true;
			}
		} else {
			unshadowed_chunk[unshadowed_count++] = light_id;
			if (unshadowed_count == max_chunk) {
				_batch_util_upload_additive_light_chunk_uniforms<p_light_type>(unshadowed_chunk, unshadowed_count, p_ctx.shader->version, p_additive_variant, p_pass_spec);
				_batch_util_dispatch_lane_draw<p_lane, p_light_type>(p_ctx, p_additive_variant, p_pass_spec, p_palette_loc, p_color_palette_loc, unshadowed_chunk, unshadowed_count);
				unshadowed_count = 0;
			}
		}
	}

	if (unshadowed_count > 0) {
		_batch_util_upload_additive_light_chunk_uniforms<p_light_type>(unshadowed_chunk, unshadowed_count, p_ctx.shader->version, p_additive_variant, p_pass_spec);
		_batch_util_dispatch_lane_draw<p_lane, p_light_type>(p_ctx, p_additive_variant, p_pass_spec, p_palette_loc, p_color_palette_loc, unshadowed_chunk, unshadowed_count);
	}

	// Unbind positional shadow texture from texunit:-3
	if (bound_shadow_texture) {
		glActiveTexture(GL_TEXTURE0 + GLES2_CONFIG->max_texture_image_units - 3);
		if constexpr (p_light_type == ADDITIVE_LIGHT_OMNI) {
			glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
		} else {
			glBindTexture(GL_TEXTURE_2D, 0);
		}
		glActiveTexture(GL_TEXTURE0);
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_dispatch_positional_light_chunks: unbind positional shadow texture");
	}

	// Unbind spot projector texture from texunit:-7
	if (bound_projector_texture) {
		glActiveTexture(GL_TEXTURE0 + GLES2_CONFIG->max_texture_image_units - 7);
		glBindTexture(GL_TEXTURE_2D, 0);
		glActiveTexture(GL_TEXTURE0);
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_dispatch_positional_light_chunks: unbind spot projector texture");
	}
}

template <RasterizerSceneGLES2::BatchLaneGLES2 p_lane, RasterizerSceneGLES2::AdditiveLightType p_light_type>
void RasterizerSceneGLES2::_batch_util_render_lane_additive_light_type(const LocalVector<uint32_t> &p_unique_lights, const LaneDrawContextGLES2 &p_ctx, SceneShaderGLES2::ShaderVariant p_additive_variant, uint64_t p_additive_base_spec) {
	const uint32_t light_count = p_unique_lights.size();
	if (light_count == 0) {
		return;
	}

	GLES2::MaterialStorage *material_storage = GLES2::MaterialStorage::get_singleton();
	constexpr uint64_t light_spec_flag = (p_light_type == ADDITIVE_LIGHT_OMNI) ? SceneShaderGLES2::ADDITIVE_OMNI : SceneShaderGLES2::ADDITIVE_SPOT;
	const uint64_t pass_spec = p_additive_base_spec | SceneShaderGLES2::USE_ADDITIVE_LIGHTING | light_spec_flag;

	if (!material_storage->shaders.scene_shader.version_bind_shader(p_ctx.shader->version, p_additive_variant, pass_spec)) {
		return;
	}

	p_ctx.material->bind_uniforms();
	_bind_scene_camera_uniforms(p_ctx.shader->version, p_additive_variant, pass_spec);

	GLint palette_loc = -1;
	GLint color_palette_loc = -1;
	if constexpr (p_lane == LANE_BRI_SMDD || p_lane == LANE_MPI) {
		material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::WORLD_TRANSFORM, p_ctx.world_xform, p_ctx.shader->version, p_additive_variant, pass_spec);
	}
	if constexpr (p_lane == LANE_MPI) {
		palette_loc = material_storage->shaders.scene_shader.version_get_uniform(SceneShaderGLES2::MULTIMESH_PALETTE, p_ctx.shader->version, p_additive_variant, pass_spec);
		color_palette_loc = material_storage->shaders.scene_shader.version_get_uniform(SceneShaderGLES2::MULTIMESH_COLOR_PALETTE, p_ctx.shader->version, p_additive_variant, pass_spec);
	}

	_batch_util_dispatch_positional_light_chunks<p_lane, p_light_type>(p_unique_lights, p_ctx, p_additive_variant, pass_spec, palette_loc, color_palette_loc);

	if constexpr (p_light_type == ADDITIVE_LIGHT_OMNI) {
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_render_lane_additive_light_type: OMNI");
	} else {
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_render_lane_additive_light_type: SPOT");
	}
}

template <RasterizerSceneGLES2::BatchLaneGLES2 p_lane>
void RasterizerSceneGLES2::_batch_util_execute_lane_additive_passes(const LaneDrawContextGLES2 &p_ctx, uint64_t p_spec_constants) {
	if (
		_is_any_additive_replay() ||
		bdata.pass_mode != PASS_MODE_COLOR_TRANSPARENT ||
		!p_ctx.material ||
		!p_ctx.shader ||
		p_ctx.shader->unshaded
	) {
		return;
	}
	constexpr bool IS_BATCH_LANE = (p_lane != LANE_RSII);

	LocalVector<uint32_t> &unique_omni = scene_state.group_omni_lights_scratch;
	LocalVector<uint32_t> &unique_spot = scene_state.group_spot_lights_scratch;
	_batch_util_get_unique_light_vector<ADDITIVE_LIGHT_OMNI, IS_BATCH_LANE>(unique_omni, p_ctx.surface);
	_batch_util_get_unique_light_vector<ADDITIVE_LIGHT_SPOT, IS_BATCH_LANE>(unique_spot, p_ctx.surface);

	if (unique_omni.is_empty() && unique_spot.is_empty()) {
		return;
	}

	scene_state.additive_pass_mutated_state = true;
	bool was_blend = false;
	GLES2::SceneShaderData::BlendMode was_blend_mode = GLES2::SceneShaderData::BLEND_MODE_MIX;
	bool was_depth_draw = false;

	// Save state
	_batch_util_begin_additive_light_gl_state(was_blend, was_blend_mode, was_depth_draw);

	const SceneShaderGLES2::ShaderVariant additive_variant = p_ctx.promote_to_instancing ? SceneShaderGLES2::MODE_ADDITIVE_INSTANCING : SceneShaderGLES2::MODE_ADDITIVE;
	const uint64_t additive_base_spec = p_spec_constants & ~SceneShaderGLES2::BASE_PASS;

	// Render lights
	_batch_util_render_lane_additive_light_type<p_lane, ADDITIVE_LIGHT_OMNI>(unique_omni, p_ctx, additive_variant, additive_base_spec);
	_batch_util_render_lane_additive_light_type<p_lane, ADDITIVE_LIGHT_SPOT>(unique_spot, p_ctx, additive_variant, additive_base_spec);

	// Restore state
	_batch_util_end_additive_light_gl_state(was_blend, was_blend_mode, was_depth_draw);
}

template <RasterizerSceneGLES2::BatchLaneGLES2 p_lane>
void RasterizerSceneGLES2::_batch_util_execute_lane_passes(const LaneDrawContextGLES2 &p_ctx, SceneShaderGLES2::ShaderVariant p_base_variant, uint64_t p_spec_constants) {
	// =====================================
	// Base pass (directional, ambient, IBL)
	// =====================================
	GLint base_palette_loc = -1;
	GLint base_color_palette_loc = -1;
	if constexpr (p_lane == LANE_MPI) {
		GLES2::MaterialStorage *material_storage = GLES2::MaterialStorage::get_singleton();

		if (p_ctx.shader) {
			base_palette_loc = material_storage->shaders.scene_shader.version_get_uniform(SceneShaderGLES2::MULTIMESH_PALETTE, p_ctx.shader->version, p_base_variant, p_spec_constants);
			base_color_palette_loc = material_storage->shaders.scene_shader.version_get_uniform(SceneShaderGLES2::MULTIMESH_COLOR_PALETTE, p_ctx.shader->version, p_base_variant, p_spec_constants);
		}
	}
	if (scene_state.is_positional_additive_replay) {
		// Dispatch packed positional light chunks using the already-bound
		// additive program and material state.
		if (scene_state.current_positional_additive_type == ADDITIVE_LIGHT_OMNI) {
			_batch_util_dispatch_positional_light_chunks<p_lane, ADDITIVE_LIGHT_OMNI>(scene_state.group_omni_lights_scratch, p_ctx, p_base_variant, p_spec_constants, base_palette_loc, base_color_palette_loc);
			GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_execute_lane_passes: POSITIONAL_REPLAY_OMNI");
		} else {
			_batch_util_dispatch_positional_light_chunks<p_lane, ADDITIVE_LIGHT_SPOT>(scene_state.group_spot_lights_scratch, p_ctx, p_base_variant, p_spec_constants, base_palette_loc, base_color_palette_loc);
			GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_execute_lane_passes: POSITIONAL_REPLAY_SPOT");
		}
		return;
	}
	_batch_util_dispatch_lane_draw<p_lane>(p_ctx, p_base_variant, p_spec_constants, base_palette_loc, base_color_palette_loc);
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_execute_lane_passes: BASE_PASS");

	// =====================================
	// Additive passes (omni & spot lights)
	// =====================================
	_batch_util_execute_lane_additive_passes<p_lane>(p_ctx, p_spec_constants);
	_invalidate_state_if_additive_mutated();
}

template <RasterizerSceneGLES2::AdditiveLightType p_additive_light_type>
void RasterizerSceneGLES2::_batch_util_collect_surface_unique_lights(const GeometryInstanceGLES2 *p_owner, const AABB &p_cull_aabb, LocalVector<uint32_t> &r_unique_lights) const {
    const LocalVector<uint32_t> &cache = (p_additive_light_type == ADDITIVE_LIGHT_OMNI) ? p_owner->omni_light_gl_cache : p_owner->spot_light_gl_cache;
    const LightData *lights = (p_additive_light_type == ADDITIVE_LIGHT_OMNI) ? scene_state.omni_lights : scene_state.spot_lights;
    const uint32_t max_count = (p_additive_light_type == ADDITIVE_LIGHT_OMNI) ? scene_state.omni_light_count : scene_state.spot_light_count;

    const uint32_t count = cache.size();
    for (uint32_t l = 0; l < count; l++) {
        const uint32_t gl_id = cache[l];
        constexpr bool is_spot = (p_additive_light_type == ADDITIVE_LIGHT_SPOT);
        if (
            gl_id < max_count &&
            !r_unique_lights.has(gl_id) &&
            !_is_aabb_culled_by_positional_light(p_cull_aabb, lights[gl_id], is_spot)
        ) {
            r_unique_lights.push_back(gl_id);
        }
    }
}

template <RasterizerSceneGLES2::AdditiveLightType p_additive_light_type, bool p_is_batch>
void RasterizerSceneGLES2::_batch_util_get_unique_light_vector(LocalVector<uint32_t> &r_unique_lights, const GeometryInstanceSurface *p_surf) {
    r_unique_lights.clear();

    if constexpr (p_is_batch) {
        if (_render_item_state.curr_batch) {
            const BatchType::Batch3D &batch = *_render_item_state.curr_batch;
            for (uint32_t r = 0; r < batch.num_item_refs; r++) {
                const BatchType::BItemRef3D &ref = bdata.item_refs[batch.first_item_ref + r];
                const GeometryInstanceSurface *surf = static_cast<const GeometryInstanceSurface *>(ref.surface);
                if (!surf || !surf->owner || ref.instance_count == 0) {
                    continue;
                }
                _batch_util_collect_surface_unique_lights<p_additive_light_type>(surf->owner, batch.bounding_aabb, r_unique_lights);
            }
        }
    } else if (p_surf && p_surf->owner) {
        _batch_util_collect_surface_unique_lights<p_additive_light_type>(p_surf->owner, p_surf->owner->transformed_aabb, r_unique_lights);
    }
}

// HACK:
// Explicit instantiations for cross-TU calls from the main scene rasteriser
template void RasterizerSceneGLES2::_batch_util_get_unique_light_vector<RasterizerSceneGLES2::ADDITIVE_LIGHT_OMNI, true>(LocalVector<uint32_t> &r_unique_lights, const GeometryInstanceSurface *p_surf);
template void RasterizerSceneGLES2::_batch_util_get_unique_light_vector<RasterizerSceneGLES2::ADDITIVE_LIGHT_SPOT, true>(LocalVector<uint32_t> &r_unique_lights, const GeometryInstanceSurface *p_surf);
template void RasterizerSceneGLES2::_batch_util_get_unique_light_vector<RasterizerSceneGLES2::ADDITIVE_LIGHT_OMNI, false>(LocalVector<uint32_t> &r_unique_lights, const GeometryInstanceSurface *p_surf);
template void RasterizerSceneGLES2::_batch_util_get_unique_light_vector<RasterizerSceneGLES2::ADDITIVE_LIGHT_SPOT, false>(LocalVector<uint32_t> &r_unique_lights, const GeometryInstanceSurface *p_surf);

// Batcher lanes
template void RasterizerSceneGLES2::_batch_util_execute_lane_passes<RasterizerSceneGLES2::LANE_BRI_SMDD>(const LaneDrawContextGLES2 &p_ctx, SceneShaderGLES2::ShaderVariant p_base_variant, uint64_t p_spec_constants);
template void RasterizerSceneGLES2::_batch_util_execute_lane_passes<RasterizerSceneGLES2::LANE_RSII>(const LaneDrawContextGLES2 &p_ctx, SceneShaderGLES2::ShaderVariant p_base_variant, uint64_t p_spec_constants);
template void RasterizerSceneGLES2::_batch_util_execute_lane_passes<RasterizerSceneGLES2::LANE_SMSG>(const LaneDrawContextGLES2 &p_ctx, SceneShaderGLES2::ShaderVariant p_base_variant, uint64_t p_spec_constants);
template void RasterizerSceneGLES2::_batch_util_execute_lane_passes<RasterizerSceneGLES2::LANE_MPI>(const LaneDrawContextGLES2 &p_ctx, SceneShaderGLES2::ShaderVariant p_base_variant, uint64_t p_spec_constants);

#endif // GLES2_ENABLED
