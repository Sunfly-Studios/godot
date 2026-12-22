/**************************************************************************/
/*  rasterizer_scene_batcher_utils_gles1.cpp                              */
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

#include "rasterizer_scene_gles1.h"

#include "core/templates/sort_array.h"
#include "servers/rendering/rendering_server_globals.h"
#include "storage/config.h"
#include "storage/mesh_storage.h"
#include "storage/particles_storage.h"
#include "storage/utilities.h"

#ifdef GLES1_ENABLED

/* BATCH UTILS API */

void RasterizerSceneGLES1::_batch_util_mpi_flush_chunk(uint32_t &r_chunk_count, GLenum p_primitive_gl, uint32_t p_base_indices, bool p_is_strip, GLuint p_gl_ibo, uint32_t p_ibo_byte_offset) {
	if (r_chunk_count == 0) {
		return;
	}

	const uint32_t stitches = (p_is_strip && r_chunk_count > 1) ? ((r_chunk_count - 1) * 2) : 0;
	const uint32_t draw_indices = (r_chunk_count * p_base_indices) + stitches;

	if (p_gl_ibo != 0) {
		glDrawElements(p_primitive_gl, draw_indices, GL_UNSIGNED_SHORT, (void *)(uintptr_t)p_ibo_byte_offset);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_mpi_flush_chunk: glDrawElements VBO");
	} else {
		const uint64_t required_ibo_bytes = static_cast<uint64_t>(p_ibo_byte_offset) + (static_cast<uint64_t>(draw_indices) * sizeof(uint16_t));
		if (unlikely(required_ibo_bytes > static_cast<uint64_t>(bdata.client_ibo_retain.size()))) {
			// Client IBO range is out of bounds.
			r_chunk_count = 0;
			return;
		}
		const uint8_t *ibo_client_ptr = bdata.client_ibo_retain.ptr() + p_ibo_byte_offset;
		glDrawElements(p_primitive_gl, draw_indices, GL_UNSIGNED_SHORT, ibo_client_ptr);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_mpi_flush_chunk: glDrawElements Client");
	}

	_record_draw_call_info(scene_state.current_render_info);
	r_chunk_count = 0;
}

void RasterizerSceneGLES1::_batch_util_mpi_push_transform(const Transform3D &p_world_xform, const Transform3D &p_view_matrix, const GLES1::SceneShaderData *p_active_shader, uint32_t &r_chunk_count, uint32_t p_cap, GLenum p_primitive_gl, uint32_t p_base_indices, bool p_is_strip, GLuint p_gl_ibo, uint32_t p_ibo_byte_offset) {
	Transform3D model_view;
	Transform3D effective_world;
	_batch_util_resolve_surface_transforms(p_world_xform, p_view_matrix, p_active_shader, model_view, effective_world);

	glCurrentPaletteMatrixOES(r_chunk_count);
	GLES1::Router::load_matrix(_gl_load_transform(model_view));
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_mpi_push_transform: glLoadMatrixf");

	r_chunk_count++;
	if (r_chunk_count == p_cap) {
		_batch_util_mpi_flush_chunk(r_chunk_count, p_primitive_gl, p_base_indices, p_is_strip, p_gl_ibo, p_ibo_byte_offset);
	}
}

void RasterizerSceneGLES1::_batch_util_bind_surface_static_arrays_and_ibo(const GeometryInstanceSurface *p_surface, uint64_t p_input_mask, bool p_allow_deformed_instance, uint32_t p_vertex_offset, bool p_use_wireframe, bool &r_has_indices, bool &r_use_index_buffer, int &r_drawn_count, GLenum &r_index_type, const uint8_t *&r_index_client_ptr) {
	GLES1::MeshStorage *mesh_storage = GLES1::MeshStorage::get_singleton();

	bool bind_deformed = false;
	if (p_allow_deformed_instance && p_surface->owner->data->base_type == RS::INSTANCE_MESH && p_surface->owner->mesh_instance.is_valid()) {
		GLES1::MeshInstance *mi = mesh_storage->get_mesh_instance(p_surface->owner->mesh_instance);
		const bool has_skel = mi && mi->skeleton.is_valid();
		const int blend_count = mesh_storage->mesh_get_blend_shape_count(p_surface->owner->data->base);
		bind_deformed = has_skel || blend_count > 0;
	}

	if (bind_deformed) {
		mesh_storage->mesh_instance_surface_bind_arrays_gles1(p_surface->owner->mesh_instance, p_surface->surface_index, p_input_mask);
	} else {
		mesh_storage->mesh_surface_bind_arrays_gles1(p_surface->surface, p_input_mask, p_vertex_offset);
	}
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_bind_surface_static_arrays_and_ibo: bind arrays");

	const uint32_t proj_tu_count = _gl_get_active_projective_tu_count();
	if (proj_tu_count > 0U) {
		_gl_rsii_bind_position_texcoords(p_surface, p_input_mask, bind_deformed, bind_deformed ? 0U : p_vertex_offset, proj_tu_count);
	} else if (GLES1_CONFIG->max_texture_units > 1) {
		// Enforce the secondary texture unit client states clean-ups
		if (bdata.pass_mode == PASS_MODE_SHADOW || bdata.pass_mode == PASS_MODE_DEPTH) {
			glClientActiveTexture(GL_TEXTURE1);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		if (GLES1_CONFIG->max_texture_units > 2) {
			glClientActiveTexture(GL_TEXTURE2);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		if (GLES1_CONFIG->max_texture_units > 3) {
			glClientActiveTexture(GL_TEXTURE3);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		glClientActiveTexture(GL_TEXTURE0);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_bind_surface_static_arrays_and_ibo: secondary texcoord state");
	}

	const uint32_t wf_count = p_use_wireframe ? mesh_storage->mesh_surface_get_index_count_wireframe(p_surface->surface) : 0U;
	if (wf_count > 0U) {
		// Bind wireframe IBO (or client-memory fallback) with its line-expanded count and index type.
		r_has_indices = true;
		const GLuint wf_ibo = GLES1_CONFIG->support_vbo ? mesh_storage->mesh_surface_get_index_buffer_wireframe(p_surface->surface) : 0;
		r_use_index_buffer = wf_ibo != 0;
		if (r_use_index_buffer) {
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, wf_ibo);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_bind_surface_static_arrays_and_ibo: glBindBuffer GL_ELEMENT_ARRAY_BUFFER wireframe");
		} else if (GLES1_CONFIG->support_vbo) {
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		}
		r_drawn_count = static_cast<int>(wf_count);
		r_index_type = mesh_storage->mesh_surface_get_index_type_wireframe(p_surface->surface);
		r_index_client_ptr = r_use_index_buffer ? nullptr : mesh_storage->mesh_surface_get_index_array_wireframe(p_surface->surface);
		return;
	}

	const uint32_t index_count = mesh_storage->mesh_surface_get_index_count(p_surface->surface, p_surface->lod_index);
	r_has_indices = index_count > 0;
	const GLuint index_array_gl = GLES1_CONFIG->support_vbo ? mesh_storage->mesh_surface_get_index_buffer(p_surface->surface, p_surface->lod_index) : 0;
	r_use_index_buffer = index_array_gl != 0;

	if (r_use_index_buffer) {
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, index_array_gl);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_bind_surface_static_arrays_and_ibo: glBindBuffer GL_ELEMENT_ARRAY_BUFFER");
	} else if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	}

	r_drawn_count = r_has_indices ? static_cast<int>(index_count) : mesh_storage->mesh_surface_get_vertices_drawn_count(p_surface->surface);
	r_index_type = r_has_indices ? mesh_storage->mesh_surface_get_index_type(p_surface->surface) : 0;
	r_index_client_ptr = (r_has_indices && !r_use_index_buffer) ? mesh_storage->mesh_surface_get_index_array(p_surface->surface, p_surface->lod_index) : nullptr;
}

bool RasterizerSceneGLES1::_batch_util_draw_surface_ranges(const GeometryInstanceSurface *p_surface, uint64_t p_input_mask, RS::PrimitiveType p_primitive, bool p_allow_deformed_instance, uint32_t p_offset, uint32_t p_count, const GLES1::SceneMaterialData *p_material_data, const BatchType::Batch3D *p_batch, int p_instances, const MultiMeshInstanceData *p_mm, const Transform3D *p_view_matrix) {
	if (!p_surface || !p_surface->surface || !p_surface->owner) {
		return false;
	}

	GLES1::MeshStorage *mesh_storage = GLES1::MeshStorage::get_singleton();
	const uint32_t range_count = (p_surface->lod_index == 0) ? mesh_storage->mesh_surface_get_draw_range_count(p_surface->surface) : 0;
	const bool use_ranges = (range_count > 0 && p_offset == 0);
	const uint32_t loop_count = use_ranges ? range_count : 1U;

	const GLES1::SceneShaderData *active_shader = (p_material_data && p_material_data->shader_data) ? p_material_data->shader_data : p_surface->shader;
	const bool wants_wireframe = (p_primitive == RS::PRIMITIVE_TRIANGLES) && (scene_state.current_force_wireframe || (active_shader && active_shader->wireframe));
	const bool use_wireframe = wants_wireframe && (mesh_storage->mesh_surface_get_index_count_wireframe(p_surface->surface) > 0U);
	const GLenum primitive_gl = use_wireframe ? GL_LINES : _gl_get_primitive_type(p_primitive);

	bool any_used_index_buffer = false;

	for (uint32_t dr = 0; dr < loop_count; dr++) {
		uint32_t v_offset = 0;
		uint32_t i_offset = p_offset;
		int range_draw_count = static_cast<int>(p_count);

		if (use_ranges) {
			const GLES1::Mesh::Surface::DrawRange *range = mesh_storage->mesh_surface_get_draw_range(p_surface->surface, dr);
			if (!range) {
				continue;
			}
			v_offset = range->vertex_offset;
			if (use_wireframe) {
				// Wireframe IBO stores 2 line indices per triangle index (or per unindexed vertex).
				i_offset = (range->index_count > 0) ? (range->index_offset * 2U) : (range->vertex_offset * 2U);
				range_draw_count = static_cast<int>((range->index_count > 0 ? range->index_count : range->vertex_count) * 2U);
			} else {
				i_offset = range->index_offset;
				range_draw_count = (range->index_count > 0) ? static_cast<int>(range->index_count) : static_cast<int>(range->vertex_count);
			}
		}

		bool has_indices = false;
		bool use_index_buffer = false;
		int drawn_count = 0;
		GLenum index_type = 0;
		const uint8_t *index_client_ptr = nullptr;
		_batch_util_bind_surface_static_arrays_and_ibo(p_surface, p_input_mask, p_allow_deformed_instance, v_offset, use_wireframe, has_indices, use_index_buffer, drawn_count, index_type, index_client_ptr);
		any_used_index_buffer = any_used_index_buffer || use_index_buffer;

		const int effective_count = (range_draw_count > 0) ? range_draw_count : drawn_count;
		if (effective_count <= 0) {
			continue;
		}

		if (p_batch != nullptr) {
			// SMSG lane: draw the item references directly
			// Cannot draw if we don't support 32-bit indices.
			if (p_view_matrix && (!has_indices || index_type != GL_UNSIGNED_INT || GLES1_CONFIG->support_32_bits_indices)) {
				GLMatrixScope mod_scope(GL_MODELVIEW);
				for (uint32_t r = 0; r < p_batch->num_item_refs; r++) {
					const BatchType::BItemRef3D &ref = bdata.item_refs[p_batch->first_item_ref + r];
					_batch_util_draw_item_ref_instances(ref, *p_view_matrix, has_indices, use_index_buffer, primitive_gl, effective_count, index_type, index_client_ptr, i_offset);
				}
			}
		} else if (p_instances > 0 && p_view_matrix != nullptr) {
			// RSII lane: draw all instances of the immediate surface for this range.
			GLMatrixScope mod_scope(GL_MODELVIEW);
			_gl_rsii_apply_modulated_vertex_colors(p_surface, p_material_data ? p_material_data : p_surface->material, p_input_mask, v_offset);
			_batch_util_draw_surface_instances(p_surface, p_surface->owner->transform, *p_view_matrix, p_instances, p_mm, has_indices, use_index_buffer, primitive_gl, effective_count, index_type, index_client_ptr, i_offset);
		} else {
			// SMDD lane: single direct draw using the already-loaded MODELVIEW matrix.
			if (has_indices) {
				if (index_type == GL_UNSIGNED_INT && !GLES1_CONFIG->support_32_bits_indices) {
					continue;
				}
				const uint32_t index_size = (index_type == GL_UNSIGNED_INT) ? sizeof(uint32_t) : sizeof(uint16_t);
				_batch_util_draw_surface_instances_draw_call(has_indices, use_index_buffer, index_client_ptr, primitive_gl, effective_count, index_type, i_offset * index_size);
			} else {
				// Vertex pointer is already offset by it * stride when using DrawRanges.
				const GLint first_vertex = use_ranges ? 0 : static_cast<GLint>(p_offset);
				glDrawArrays(primitive_gl, first_vertex, effective_count);
				GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_draw_surface_ranges: glDrawArrays");
			}
			_record_draw_call_info(scene_state.current_render_info);
		}
	}

	return any_used_index_buffer;
}

void RasterizerSceneGLES1::_batch_util_unbind_surface_static_arrays_and_ibo(const GeometryInstanceSurface *p_surface, bool p_use_index_buffer, RS::CullMode p_prev_cull_mode, bool p_prev_depth_draw, bool p_prev_depth_test) {
	GLES1::MeshStorage::get_singleton()->mesh_surface_unbind_arrays_gles1(p_surface->surface);

	if (bdata.pass_mode == PASS_MODE_SHADOW_PROJECTION || bdata.pass_mode == PASS_MODE_LIGHT_PROJECTIVE) {
		if (GLES1_CONFIG->max_texture_units > 1) {
			glClientActiveTexture(GL_TEXTURE1);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		if (GLES1_CONFIG->max_texture_units > 2) {
			glClientActiveTexture(GL_TEXTURE2);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		if (GLES1_CONFIG->max_texture_units > 3) {
			glClientActiveTexture(GL_TEXTURE3);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		if (GLES1_CONFIG->max_texture_units > 1) {
			glClientActiveTexture(GL_TEXTURE0);
		}
	}

	if (p_use_index_buffer && GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	}

	if (
		bdata.pass_mode != PASS_MODE_SHADOW &&
		bdata.pass_mode != PASS_MODE_SHADOW_PROJECTION &&
		bdata.pass_mode != PASS_MODE_LIGHT_PROJECTIVE
	) {
		GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);
		_gl_setup_fog(nullptr);
	}

	scene_state.set_gl_cull_mode(p_prev_cull_mode);
	scene_state.enable_gl_depth_draw(p_prev_depth_draw);
	scene_state.enable_gl_depth_test(p_prev_depth_test);

	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_unbind_surface_static_arrays_and_ibo: teardown");
}

void RasterizerSceneGLES1::_batch_util_dispatch_static_surface(const GeometryInstanceSurface *p_surface, uint64_t p_input_mask, RS::PrimitiveType p_primitive, bool p_allow_deformed_instance, const GLES1::SceneMaterialData *p_material_data, const BatchType::Batch3D *p_batch, int p_instances, const MultiMeshInstanceData *p_mm, RS::CullMode p_prev_cull_mode, bool p_prev_depth_draw, bool p_prev_depth_test) {
	// Reconstruct the camera view matrix so other rendering passes that have
	// mutated it never depend on whatever modelview matrix was left bound
	// by a previous batch.
	Transform3D view_matrix;
	_gl_reconstruct_view_matrix(view_matrix, scene_state.ubo.view_matrix);

	// Dispatch all hardware-safe draw ranges for this surface or grouped run.
	const bool any_used_index_buffer = _batch_util_draw_surface_ranges(
		p_surface,
		p_input_mask,
		p_primitive,
		p_allow_deformed_instance,
		0,
		0,
		p_material_data,
		p_batch,
		p_instances,
		p_mm,
		&view_matrix
	);

	_batch_util_unbind_surface_static_arrays_and_ibo(p_surface, any_used_index_buffer, p_prev_cull_mode, p_prev_depth_draw, p_prev_depth_test);
}

void RasterizerSceneGLES1::_batch_util_setup_secondary_texcoord_states(bool p_is_depth_only, bool p_is_depth_alpha, bool p_allow_projective_texcoords) {
	if (GLES1_CONFIG->max_texture_units <= 1) {
		return;
	}

	if (p_allow_projective_texcoords && bdata.pass_mode == PASS_MODE_LIGHT_PROJECTIVE) {
		const uint32_t max_proj_tu = MIN(scene_state.projective_light.active_tu_count, static_cast<uint32_t>(GLES1_CONFIG->max_texture_units - 1));
		for (uint32_t tu = 1; tu < static_cast<uint32_t>(GLES1_CONFIG->max_texture_units) && tu <= 3U; tu++) {
			glClientActiveTexture(GL_TEXTURE0 + tu);
			if (tu <= max_proj_tu) {
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			} else {
				glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			}
		}
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_setup_secondary_texcoord_states: projective light client texcoord setup");
	} else {
		glClientActiveTexture(GL_TEXTURE1);
		if (p_allow_projective_texcoords && bdata.pass_mode == PASS_MODE_SHADOW_PROJECTION) {
			glEnableClientState(GL_TEXTURE_COORD_ARRAY);
		} else if (
			!p_is_depth_only &&
			!p_is_depth_alpha &&
			bdata.pass_mode != PASS_MODE_SHADOW &&
			bdata.pass_mode != PASS_MODE_SHADOW_PROJECTION &&
			bdata.pass_mode != PASS_MODE_LIGHT_PROJECTIVE
		) {
			glEnableClientState(GL_TEXTURE_COORD_ARRAY);
		} else {
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_setup_secondary_texcoord_states: glClientActiveTexture GL_TEXTURE1 setup");

		if (GLES1_CONFIG->max_texture_units > 2) {
			glClientActiveTexture(GL_TEXTURE2);
			if (p_allow_projective_texcoords && bdata.pass_mode == PASS_MODE_SHADOW_PROJECTION) {
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			} else {
				glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			}
		}
		if (GLES1_CONFIG->max_texture_units > 3) {
			glClientActiveTexture(GL_TEXTURE3);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
	}

	glClientActiveTexture(GL_TEXTURE0);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_setup_secondary_texcoord_states: reset GL_TEXTURE0");
}

void RasterizerSceneGLES1::_batch_util_bind_interleaved_arrays(const uint8_t *p_base_ptr, uint32_t p_stride, bool p_is_depth_only, bool p_is_depth_alpha, bool p_has_color, bool p_allow_projective_texcoords, bool p_use_palette) {
	const bool is_tier1 = (bdata.fvf == BatcherEnums::FVF_3D_TIER1_BASE);

	// Keep GL_COLOR_ARRAY active during PASS_MODE_SHADOW_PROJECTION so colored-tier BRI
	// and MPI batches preserve per-item baked albedo when GL_COLOR_MATERIAL is enabled.
	const bool use_color = (
		p_has_color &&
		!is_tier1 &&
		!p_is_depth_only &&
		bdata.pass_mode != PASS_MODE_LIGHT_PROJECTIVE &&
		(p_is_depth_alpha || bdata.pass_mode != PASS_MODE_SHADOW)
	);

	uint32_t client_flags = GL_CLIENT_STATE_VERTEX;
	if (p_is_depth_alpha) {
		// Alpha-scissor depth passes only need positions and primary UVs.
		client_flags |= GL_CLIENT_STATE_TEXCOORD;
		if (use_color) {
			client_flags |= GL_CLIENT_STATE_COLOR;
		}
	} else if (!p_is_depth_only) {
		client_flags |= GL_CLIENT_STATE_TEXCOORD | GL_CLIENT_STATE_NORMAL;
		if (use_color) {
			client_flags |= GL_CLIENT_STATE_COLOR;
		}
	}

	_gl_set_client_states(client_flags);

	// Configure secondary texture unit client states
	// (TU1 for multi-texture/shadow map, TU2 for Z-bound gradient, TU1..TU3 for projective lighting).
	_batch_util_setup_secondary_texcoord_states(p_is_depth_only, p_is_depth_alpha, p_allow_projective_texcoords);

	BatchFVFOffsetsGLES1 ofs = _batch_util_get_fvf_offsets(bdata.fvf);
	const bool is_quantized = _render_item_state.curr_batch && _render_item_state.curr_batch->use_quantized_pos;
	if (is_quantized) {
		// Quantised positions occupy must be offset by the delta
		ofs.norm -= BatchType::QUANT_POS_BYTE_DELTA;
		ofs.uv -= BatchType::QUANT_POS_BYTE_DELTA;
		ofs.uv2 -= BatchType::QUANT_POS_BYTE_DELTA;
		ofs.col -= BatchType::QUANT_POS_BYTE_DELTA;
		ofs.m_idx -= BatchType::QUANT_POS_BYTE_DELTA;
		ofs.weight -= BatchType::QUANT_POS_BYTE_DELTA;
	}
	const GLenum coord_type = _gl_is_fixed_coord_type();
	const GLenum pos_type = is_quantized ? GL_SHORT : coord_type;

	// Bind interleaved attribute pointers for position, quantized SNORM8 normal, UV, and RGBA8 color.
	glVertexPointer(3, pos_type, p_stride, p_base_ptr + ofs.pos);

	if (p_is_depth_alpha) {
		glTexCoordPointer(2, coord_type, p_stride, p_base_ptr + ofs.uv);
		if (use_color) {
			glColorPointer(4, GL_UNSIGNED_BYTE, p_stride, p_base_ptr + ofs.col);
		}
	} else if (!p_is_depth_only) {
		glNormalPointer(GL_BYTE, p_stride, p_base_ptr + ofs.norm);
		glTexCoordPointer(2, coord_type, p_stride, p_base_ptr + ofs.uv);
		if (use_color) {
			glColorPointer(4, GL_UNSIGNED_BYTE, p_stride, p_base_ptr + ofs.col);
		}
	}

	// Route 3D vertex positions into TU1 and TU2 texture coordinates during shadow projection passes,
	// or TU1..TU3 during projective light passes so hardware texture matrices project vertices into light space.
	// Otherwise, bind primary UVs to TU1 for multi-texture combine passes.
	if (GLES1_CONFIG->max_texture_units > 1) {
		if (p_allow_projective_texcoords && bdata.pass_mode == PASS_MODE_LIGHT_PROJECTIVE) {
			const uint32_t max_proj_tu = MIN(scene_state.projective_light.active_tu_count, static_cast<uint32_t>(GLES1_CONFIG->max_texture_units - 1));
			for (uint32_t tu = 1; tu <= max_proj_tu && tu <= 3U; tu++) {
				glClientActiveTexture(GL_TEXTURE0 + tu);
				glTexCoordPointer(3, pos_type, p_stride, p_base_ptr + ofs.pos);
			}
			glClientActiveTexture(GL_TEXTURE0);
		} else if (p_allow_projective_texcoords && bdata.pass_mode == PASS_MODE_SHADOW_PROJECTION) {
			glClientActiveTexture(GL_TEXTURE1);
			glTexCoordPointer(3, pos_type, p_stride, p_base_ptr + ofs.pos);
			if (GLES1_CONFIG->max_texture_units > 2) {
				glClientActiveTexture(GL_TEXTURE2);
				glTexCoordPointer(3, pos_type, p_stride, p_base_ptr + ofs.pos);
			}
			glClientActiveTexture(GL_TEXTURE0);
		} else if (
			!p_is_depth_only &&
			!p_is_depth_alpha &&
			bdata.pass_mode != PASS_MODE_SHADOW &&
			bdata.pass_mode != PASS_MODE_SHADOW_PROJECTION &&
			bdata.pass_mode != PASS_MODE_LIGHT_PROJECTIVE
		) {
			glClientActiveTexture(GL_TEXTURE1);
			const size_t tu1_uv_ofs = (scene_state.current_lightmap_active && ofs.has_uv2) ? ofs.uv2 : ofs.uv;
			glTexCoordPointer(2, coord_type, p_stride, p_base_ptr + tu1_uv_ofs);
			glClientActiveTexture(GL_TEXTURE0);
		}
	}

	if (p_use_palette && GLES1_CONFIG->support_matrix_palette) {
		glMatrixIndexPointerOES(1, GL_UNSIGNED_BYTE, p_stride, p_base_ptr + ofs.m_idx);
		if (!p_is_depth_only) {
			glWeightPointerOES(1, coord_type, p_stride, p_base_ptr + ofs.weight);
		} else {
			glDisableClientState(GL_WEIGHT_ARRAY_OES);
		}
	}

	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_bind_interleaved_arrays: vertex attribute pointers");
}

void RasterizerSceneGLES1::_batch_util_draw_surface_instances(const GeometryInstanceSurface *p_surface, const Transform3D &p_base_transform, const Transform3D &p_view_matrix, int p_instances, const MultiMeshInstanceData *p_mm, bool p_has_indices, bool p_use_index_buffer, GLenum p_primitive_gl, int p_drawn_count, GLenum p_index_type, const uint8_t *p_index_client_ptr, uint32_t p_index_offset) {
	if (!p_surface || !p_surface->owner || p_instances <= 0 || p_drawn_count <= 0) {
		return;
	}
	if (p_has_indices && p_index_type == GL_UNSIGNED_INT && !GLES1_CONFIG->support_32_bits_indices) {
		return;
	}
	const uint32_t index_size = (p_index_type == GL_UNSIGNED_INT) ? sizeof(uint32_t) : sizeof(uint16_t);
	const size_t index_byte_offset = static_cast<size_t>(p_index_offset) * static_cast<size_t>(index_size);

	const RS::InstanceType base_type = p_surface->owner->data->base_type;
	const bool is_multimesh = (base_type == RS::INSTANCE_MULTIMESH);
	const bool is_particles = (base_type == RS::INSTANCE_PARTICLES);

	// Select the shadow shader variant during shadow map generation if available.
	GLES1::SceneShaderData *active_shader = (
		bdata.pass_mode == PASS_MODE_SHADOW &&
		p_surface->shader_shadow
	) ? p_surface->shader_shadow : p_surface->shader;

	// Delegate the particle instances to the draw helper.
	if (is_particles) {
		_batch_util_draw_particle_instances(p_surface, p_base_transform, p_view_matrix, p_instances, active_shader, p_has_indices, p_use_index_buffer, p_primitive_gl, p_drawn_count, p_index_type, p_index_client_ptr, index_byte_offset);
		return;
	}

	// Fast-path for single, non-MultiMesh geometry instances.
	// The surface's static VBO/IBO (or client arrays) and material are already bound by the caller.
	if (!is_multimesh && p_instances == 1) {
		GLMatrixScope proj_scope(GL_PROJECTION, bdata.pass_mode == PASS_MODE_MATERIAL);
		Transform3D model_view;
		Transform3D effective_world = p_base_transform;

		if (bdata.pass_mode == PASS_MODE_MATERIAL) {
			// Map [0, 1] UV2 coordinates (bound as vertex positions) to [-1, 1] NDC with sub-texel offset.
			_gl_setup_uv2_projection(scene_state.current_uv_offset);
		} else {
			_batch_util_resolve_surface_transforms(p_base_transform, p_view_matrix, active_shader, model_view, effective_world);
			GLES1::Router::load_matrix(_gl_load_transform(model_view));
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_draw_surface_instances: glLoadMatrixf");
		}

		// During shadow projection or projective light passes, multiply onto active
		// GL_TEXTURE matrices so local vertex positions project into light clip-space.
		_gl_push_projective_texture_matrices(effective_world);

		// Issue the draw call, record, and pop
		_batch_util_draw_surface_instances_draw_call(p_has_indices, p_use_index_buffer, p_index_client_ptr, p_primitive_gl, p_drawn_count, p_index_type, index_byte_offset);
		_record_draw_call_info(scene_state.current_render_info);
		_gl_pop_projective_texture_matrices();
		return;
	}

	// Multi-instance / MultiMesh loop.
	// The mesh's static buffers remain bound once while we iterate over each instance,
	// updating only the hardware modelview matrix and per-instance color before drawing.
	MultiMeshInstanceData local_mm;
	const MultiMeshInstanceData *mm = p_mm;
	if (is_multimesh && !mm) {
		local_mm = _get_multimesh_data(p_surface);
		mm = &local_mm;
	}

	const bool apply_inst_color = (mm &&
		mm->uses_colors &&
		bdata.pass_mode != PASS_MODE_SHADOW &&
		bdata.pass_mode != PASS_MODE_SHADOW_PROJECTION &&
		bdata.pass_mode != PASS_MODE_LIGHT_PROJECTIVE &&
		bdata.pass_mode != PASS_MODE_MATERIAL
	);

	for (int inst = 0; inst < p_instances; inst++) {
		Transform3D xform;
		Color inst_color(1.0f, 1.0f, 1.0f, 1.0f);
		if (is_multimesh && mm && mm->data) {
			_gl_batch_decode_multimesh_instance(mm->data + (inst * mm->stride), mm->format, mm->uses_colors, mm->color_offset, xform, inst_color);
		}

		// Combine the node's base world transform with the per-instance local transform.
		Transform3D final_xform = p_base_transform * xform;
		Transform3D model_view;
		Transform3D effective_world = final_xform;
		GLMatrixScope proj_scope(GL_PROJECTION, bdata.pass_mode == PASS_MODE_MATERIAL);

		if (bdata.pass_mode == PASS_MODE_MATERIAL) {
			_gl_setup_uv2_projection(scene_state.current_uv_offset);
		} else {
			_batch_util_resolve_surface_transforms(final_xform, p_view_matrix, active_shader, model_view, effective_world);
			GLES1::Router::load_matrix(_gl_load_transform(model_view));
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_draw_surface_instances: glLoadMatrixf multimesh");
		}

		_gl_push_projective_texture_matrices(effective_world);

		if (apply_inst_color) {
			GLES1::Router::color4(inst_color.r, inst_color.g, inst_color.b, inst_color.a);
		}

		_batch_util_draw_surface_instances_draw_call(p_has_indices, p_use_index_buffer, p_index_client_ptr, p_primitive_gl, p_drawn_count, p_index_type, index_byte_offset);
		_record_draw_call_info(scene_state.current_render_info);
		_gl_pop_projective_texture_matrices();
	}
}

void RasterizerSceneGLES1::_batch_util_draw_particle_instances(const GeometryInstanceSurface *p_surface, const Transform3D &p_base_transform, const Transform3D &p_view_matrix, int p_instances, const GLES1::SceneShaderData *p_active_shader, bool p_has_indices, bool p_use_index_buffer, GLenum p_primitive_gl, int p_drawn_count, GLenum p_index_type, const uint8_t *p_index_client_ptr, size_t p_index_byte_offset) {
	LocalVector<GLES1::ParticlesStorage::ParticleInstanceData3D> particle_data;
	if (!GLES1::ParticlesStorage::get_singleton()->particles_get_instance_data_3d(p_surface->owner->data->base, particle_data) || particle_data.is_empty()) {
		return;
	}

	const bool apply_particle_color = (
		bdata.pass_mode != PASS_MODE_SHADOW &&
		bdata.pass_mode != PASS_MODE_SHADOW_PROJECTION &&
		bdata.pass_mode != PASS_MODE_LIGHT_PROJECTIVE &&
		bdata.pass_mode != PASS_MODE_MATERIAL
	);

	// Preserve GL_COLOR_MATERIAL state when enabling it for vertex colour materials.
	bool prev_color_material = false;
	bool toggled_color_material = false;
	Color mat_albedo(1.0f, 1.0f, 1.0f, 1.0f);

	if (apply_particle_color) {
		if (
			p_surface->material &&
			p_surface->material->approx_type != GLES1::SceneMaterialData::APPROX_NONE &&
			p_surface->material->approx_data
		) {
			const GLES1::StandardMaterialState *st = static_cast<const GLES1::StandardMaterialState *>(p_surface->material->approx_data);
			mat_albedo = Color(st->albedo[0], st->albedo[1], st->albedo[2], st->albedo[3]);
		}

		if (p_active_shader && p_active_shader->uses_color) {
			if (GLES1_CONFIG->support_state_queries) {
				prev_color_material = glIsEnabled(GL_COLOR_MATERIAL) != GL_FALSE;
			}
			if (!prev_color_material) {
				glEnable(GL_COLOR_MATERIAL);
				toggled_color_material = true;
				GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_draw_particle_instances: glEnable GL_COLOR_MATERIAL");
			}
		}
	}

	const uint32_t particle_count = MIN(static_cast<uint32_t>(p_instances), particle_data.size());
	for (uint32_t inst = 0; inst < particle_count; inst++) {
		const GLES1::ParticlesStorage::ParticleInstanceData3D &pd = particle_data[inst];

		// Decode row-major 3x4 affine transform.
		Transform3D xform;
		xform.basis.rows[0] = Vector3(pd.xform[0], pd.xform[1], pd.xform[2]);
		xform.origin.x = pd.xform[3];
		xform.basis.rows[1] = Vector3(pd.xform[4], pd.xform[5], pd.xform[6]);
		xform.origin.y = pd.xform[7];
		xform.basis.rows[2] = Vector3(pd.xform[8], pd.xform[9], pd.xform[10]);
		xform.origin.z = pd.xform[11];

		// Skip inactive particles (zeroed basis).
		if (
			xform.basis.rows[0].length_squared() == 0.0f &&
			xform.basis.rows[1].length_squared() == 0.0f &&
			xform.basis.rows[2].length_squared() == 0.0f
		) {
			continue;
		}

		// Combine emitter base transform with per-particle transform
		// and resolve billboard/fixed-size.
		Transform3D final_xform = p_base_transform * xform;
		Transform3D model_view;
		Transform3D effective_world = final_xform;
		GLMatrixScope proj_scope(GL_PROJECTION, bdata.pass_mode == PASS_MODE_MATERIAL);

		if (bdata.pass_mode == PASS_MODE_MATERIAL) {
			_gl_setup_uv2_projection(scene_state.current_uv_offset);
		} else {
			_batch_util_resolve_surface_transforms(final_xform, p_view_matrix, p_active_shader, model_view, effective_world);
			GLES1::Router::load_matrix(_gl_load_transform(model_view));
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_draw_particle_instances: glLoadMatrixf");
		}

		_gl_push_projective_texture_matrices(effective_world);

		if (apply_particle_color) {
			GLES1::Router::color4(
				pd.color[0] * mat_albedo.r,
				pd.color[1] * mat_albedo.g,
				pd.color[2] * mat_albedo.b,
				pd.color[3] * mat_albedo.a
			);
		}

		_batch_util_draw_surface_instances_draw_call(p_has_indices, p_use_index_buffer, p_index_client_ptr, p_primitive_gl, p_drawn_count, p_index_type, p_index_byte_offset);
		_record_draw_call_info(scene_state.current_render_info);
		_gl_pop_projective_texture_matrices();
	}

	// Restore color and GL_COLOR_MATERIAL state
	if (apply_particle_color) {
		GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);
		if (toggled_color_material) {
			glDisable(GL_COLOR_MATERIAL);
		}
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_draw_particle_instances: state restore");
	}
}

void RasterizerSceneGLES1::_batch_util_draw_item_ref_instances(const BatchType::BItemRef3D &p_ref, const Transform3D &p_view_matrix, bool p_has_indices, bool p_use_index_buffer, GLenum p_primitive_gl, int p_drawn_count, GLenum p_index_type, const uint8_t *p_index_client_ptr, uint32_t p_index_offset) {
	const GeometryInstanceSurface *surf = static_cast<const GeometryInstanceSurface *>(p_ref.surface);
	if (!surf || !surf->owner || p_ref.instance_count == 0) {
		return;
	}
	if (!_apply_active_light_mask_for_aabb(surf->owner->transformed_aabb, surf->owner->lightmap_instance.is_valid())) {
		return;
	}
	const bool is_multimesh = (surf->owner->data->base_type == RS::INSTANCE_MULTIMESH);
	const int instances = is_multimesh ? static_cast<int>(p_ref.instance_count) : 1;
	MultiMeshInstanceData mm;
	if (is_multimesh) {
		mm = _get_multimesh_data(surf);
		if (mm.data) {
			// Offset
			mm.data += (p_ref.instance_offset * mm.stride);
		}
	}
	_batch_util_draw_surface_instances(surf, p_ref.transform, p_view_matrix, instances, is_multimesh ? &mm : nullptr, p_has_indices, p_use_index_buffer, p_primitive_gl, p_drawn_count, p_index_type, p_index_client_ptr, p_index_offset);
}

Transform3D RasterizerSceneGLES1::_batch_util_compute_billboard_modelview(const Transform3D &p_model_matrix, const Transform3D &p_view_matrix, const Transform3D &p_main_cam_inv_view_matrix, const Projection &p_projection, const GLES1::SceneShaderData *p_shader) const {
	Transform3D model_view = p_view_matrix * p_model_matrix;
	if (!p_shader) {
		// We need the shader to tell us what it wants.
		return model_view;
	}

	// Evaluate CPU-side billboard orientation to replicate Godot's spatial shader MODELVIEW_MATRIX
	// construction before loading onto GL_MODELVIEW. Uses the main
	// viewport camera's world transform rather than its inverse so billboards
	// rendered during shadow passes still face the main camera and cast matching silhouettes.
	if (
		p_shader->billboard_mode == GLES1::SceneShaderData::BILLBOARD_ENABLED ||
		p_shader->billboard_mode == GLES1::SceneShaderData::BILLBOARD_PARTICLES
	) {
		// Full spherical billboard: replace the instance's rotation/scale basis with the main
		// camera's world basis while retaining the instance's world-space origin.
		Transform3D mat_world(p_main_cam_inv_view_matrix.basis, p_model_matrix.origin);
		model_view = p_view_matrix * mat_world;
	} else if (p_shader->billboard_mode == GLES1::SceneShaderData::BILLBOARD_FIXED_Y) {
		// Y-billboard: lock the local Y axis to world up (0, 1, 0) and construct an orthonormal
		// XZ basis facing the main camera's forward/right vectors, guarding against degenerate cross products
		// when the camera looks straight up or down.
		Vector3 up(0.0f, 1.0f, 0.0f);
		Vector3 cam_forward = p_main_cam_inv_view_matrix.basis.get_column(2);
		Vector3 cam_right = p_main_cam_inv_view_matrix.basis.get_column(0);

		Vector3 col0 = up.cross(cam_forward);
		if (col0.length_squared() > 1e-8f) {
			col0.normalize();
		} else {
			col0 = Vector3(1.0f, 0.0f, 0.0f);
		}

		Vector3 col2 = cam_right.cross(up);
		if (col2.length_squared() > 1e-8f) {
			col2.normalize();
		} else {
			col2 = Vector3(0.0f, 0.0f, 1.0f);
		}

		Basis bb_basis;
		bb_basis.set_column(0, col0);
		bb_basis.set_column(1, up);
		bb_basis.set_column(2, col2);

		Transform3D mat_world(bb_basis, p_model_matrix.origin);
		model_view = p_view_matrix * mat_world;
	}

	// Re-apply the original model matrix's per-axis scale if billboard_keep_scale is enabled,
	// since replacing the basis with the orthonormal camera basis stripped the instance scale.
	if (p_shader->billboard_mode != GLES1::SceneShaderData::BILLBOARD_DISABLED && p_shader->billboard_keep_scale) {
		Vector3 scale(
			p_model_matrix.basis.get_column(0).length(),
			p_model_matrix.basis.get_column(1).length(),
			p_model_matrix.basis.get_column(2).length()
		);
		model_view.basis.scale_local(scale);
	}

	// Fixed-size scaling: scale the local basis proportionally to camera distance (perspective)
	// or frustum height (orthogonal) so the mesh maintains constant screen size.
	if (p_shader->uses_fixed_size) {
		float scale_factor = 1.0f;
		if (p_projection.columns[3][3] != 0.0f) {
			float denom = 2.0f * p_projection.columns[1][1];
			float h = Math::abs(denom) > 1e-8f ? Math::abs(1.0f / denom) : 1.0f;
			scale_factor = h * 2.0f;
		} else {
			scale_factor = -model_view.origin.z;
		}
		model_view.basis.scale_local(Vector3(scale_factor, scale_factor, scale_factor));
	}

	return model_view;
}

void RasterizerSceneGLES1::_batch_util_resolve_surface_transforms(const Transform3D &p_model_matrix, const Transform3D &p_view_matrix, const GLES1::SceneShaderData *p_shader, Transform3D &r_model_view, Transform3D &r_world_matrix) const {
	// For standard meshes we just compute the eye-space modelview (V * M) and pass through
	if (!p_shader || !p_shader->uses_billboard_or_fixed_size()) {
		r_model_view = p_view_matrix * p_model_matrix;
		r_world_matrix = p_model_matrix;
		return;
	}

	// Unpack the main camera's world transform and active projection matrix.
	Transform3D main_cam_inv_view;
	_gl_reconstruct_view_matrix(main_cam_inv_view, scene_state.ubo.main_cam_inv_view_matrix);
	Projection proj = _gl_array_to_projection(scene_state.ubo.projection_matrix);

	// Compute the billboard/fixed-size adjusted eye-space modelview matrix (for GL_MODELVIEW)
	// and back-solve the effective world matrix (V^-1 * MV) so projective shadow texture matrices
	// match the billboarded geometry.
	r_model_view = _batch_util_compute_billboard_modelview(p_model_matrix, p_view_matrix, main_cam_inv_view, proj, p_shader);
	r_world_matrix = p_view_matrix.affine_inverse() * r_model_view;
}

RasterizerSceneGLES1::PassSurfaceState RasterizerSceneGLES1::_batch_resolve_pass_surface_state(const GeometryInstanceSurface *p_surface) const {
	PassSurfaceState state;
	if (!p_surface) {
		return state;
	}

	const bool use_shadow_override = (bdata.pass_mode == PASS_MODE_SHADOW);
	const bool is_color_pass = (
		bdata.pass_mode == PASS_MODE_COLOR ||
		bdata.pass_mode == PASS_MODE_COLOR_TRANSPARENT ||
		bdata.pass_mode == PASS_MODE_SHADOW_PROJECTION ||
		bdata.pass_mode == PASS_MODE_LIGHT_PROJECTIVE
	);

	if (use_shadow_override) {
		state.material = p_surface->material_shadow ? p_surface->material_shadow : p_surface->material;
		state.shader = p_surface->shader_shadow ? p_surface->shader_shadow : p_surface->shader;
	} else if (is_color_pass && unlikely(get_debug_draw_mode() == RS::VIEWPORT_DEBUG_DRAW_OVERDRAW) && overdraw_material_data_ptr) {
		// Override all color surfaces with the additive unshaded overdraw material.
		state.material = overdraw_material_data_ptr;
		state.shader = overdraw_material_data_ptr->shader_data;
	} else if (is_color_pass && unlikely(get_debug_draw_mode() == RS::VIEWPORT_DEBUG_DRAW_LIGHTING) && default_material_data_ptr) {
		// Override all color surfaces with the neutral default lighting material.
		state.material = default_material_data_ptr;
		state.shader = default_material_data_ptr->shader_data;
	} else {
		state.material = p_surface->material;
		state.shader = p_surface->shader;
	}

	if (use_shadow_override && (p_surface->flags & GeometryInstanceSurface::FLAG_USES_DOUBLE_SIDED_SHADOWS)) {
		state.cull_mode = RS::CULL_MODE_DISABLED;
	} else if (state.shader) {
		state.cull_mode = state.shader->cull_mode;
	} else if (p_surface->shader) {
		state.cull_mode = p_surface->shader->cull_mode;
	}

	return state;
}

RS::CullMode RasterizerSceneGLES1::_batch_resolve_active_cull_mode(const GLES1::SceneMaterialData *p_material_data) const {
	RS::CullMode resolved_cull = (p_material_data && p_material_data->shader_data)
			? p_material_data->shader_data->cull_mode
			: RS::CULL_MODE_BACK;

	if (_render_item_state.curr_batch && _render_item_state.curr_batch->first_item_ref < (uint32_t)bdata.item_refs.size()) {
		const GeometryInstanceSurface *first_surf = static_cast<const GeometryInstanceSurface *>(bdata.item_refs[_render_item_state.curr_batch->first_item_ref].surface);
		if (first_surf) {
			resolved_cull = _batch_resolve_pass_surface_state(first_surf).cull_mode;
		}
	}
	return resolved_cull;
}

float RasterizerSceneGLES1::_batch_resolve_active_alpha_fade() const {
	float alpha_fade = scene_state.immediate_distance_fade_alpha;
	if (_render_item_state.curr_batch && _render_item_state.curr_batch->first_item_ref < (uint32_t)bdata.item_refs.size()) {
		const GeometryInstanceSurface *first_surf = static_cast<const GeometryInstanceSurface *>(bdata.item_refs[_render_item_state.curr_batch->first_item_ref].surface);
		if (first_surf) {
			alpha_fade = first_surf->distance_fade_alpha;
		}
	}
	return alpha_fade;
}

bool RasterizerSceneGLES1::_batch_util_allocate_vbo_pool(BatchType::VBOPool &r_pool, uint32_t p_vbo_bytes, uint32_t p_ibo_bytes, VRAMDomain p_domain) {
	if (!GLES1_CONFIG->support_vbo) {
		return false;
	}

	const uint64_t slab_bytes = static_cast<uint64_t>(p_vbo_bytes) + static_cast<uint64_t>(p_ibo_bytes);
	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();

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
		glBindBuffer(GL_ARRAY_BUFFER, r_pool.gl_vertex_buffer);
		glBufferData(GL_ARRAY_BUFFER, p_vbo_bytes, nullptr, GL_DYNAMIC_DRAW);
		if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
			alloc_ok = false;
			hit_oom = true;
		}
	}
	if (alloc_ok) {
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, r_pool.gl_index_buffer);
		glBufferData(GL_ELEMENT_ARRAY_BUFFER, p_ibo_bytes, nullptr, GL_DYNAMIC_DRAW);
		if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
			alloc_ok = false;
			hit_oom = true;
		}
	}

	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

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
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_allocate_vbo_pool: oom_cleanup");
		return false;
	}

	r_pool.vbo_capacity_bytes = p_vbo_bytes;
	r_pool.ibo_capacity_bytes = p_ibo_bytes;
	utils->vram_gov_record_alloc(p_domain, slab_bytes);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_allocate_vbo_pool: pool_allocation");
	return true;
}

bool RasterizerSceneGLES1::_batch_util_grow_transient_pool(BatchType::VBOPool &r_pool, uint32_t p_new_vbo_bytes, uint32_t p_new_ibo_bytes) {
	if (!GLES1_CONFIG->support_vbo || r_pool.gl_vertex_buffer == 0 || r_pool.gl_index_buffer == 0) {
		return false;
	}

	const uint32_t target_vbo = MAX(r_pool.vbo_capacity_bytes, p_new_vbo_bytes);
	const uint32_t target_ibo = MAX(r_pool.ibo_capacity_bytes, p_new_ibo_bytes);
	const uint64_t old_bytes = static_cast<uint64_t>(r_pool.vbo_capacity_bytes) + static_cast<uint64_t>(r_pool.ibo_capacity_bytes);
	const uint64_t new_bytes = static_cast<uint64_t>(target_vbo) + static_cast<uint64_t>(target_ibo);
	if (new_bytes <= old_bytes) {
		return true;
	}

	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
	const uint64_t delta_bytes = new_bytes - old_bytes;
	if (!utils->vram_gov_can_allocate(VRAM_DOMAIN_SCENE_TRANSIENT, delta_bytes)) {
		return false;
	}

	if (target_vbo > r_pool.vbo_capacity_bytes) {
		glBindBuffer(GL_ARRAY_BUFFER, r_pool.gl_vertex_buffer);
		glBufferData(GL_ARRAY_BUFFER, target_vbo, nullptr, GL_DYNAMIC_DRAW);
		if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
			glBindBuffer(GL_ARRAY_BUFFER, 0);
			utils->vram_gov_report_oom(target_vbo, delta_bytes);
			return false;
		}
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		utils->vram_gov_record_resize(VRAM_DOMAIN_SCENE_TRANSIENT, r_pool.vbo_capacity_bytes, target_vbo);
		r_pool.vbo_capacity_bytes = target_vbo;
	}

	if (target_ibo > r_pool.ibo_capacity_bytes) {
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, r_pool.gl_index_buffer);
		glBufferData(GL_ELEMENT_ARRAY_BUFFER, target_ibo, nullptr, GL_DYNAMIC_DRAW);
		if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
			utils->vram_gov_report_oom(target_ibo, delta_bytes);
			return false;
		}
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		utils->vram_gov_record_resize(VRAM_DOMAIN_SCENE_TRANSIENT, r_pool.ibo_capacity_bytes, target_ibo);
		r_pool.ibo_capacity_bytes = target_ibo;
	}

	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_grow_transient_pool: grow transient slab");
	return true;
}

bool RasterizerSceneGLES1::_batch_util_resolve_batch_buffers(const BatchType::Batch3D *p_batch, GLuint &r_gl_vbo, GLuint &r_gl_ibo) {
	const bool use_transient = (p_batch != nullptr && p_batch->use_transient_vbo);
	const uint32_t vbo_idx = (p_batch != nullptr) ? p_batch->vbo_index : 0;
	r_gl_vbo = 0;
	r_gl_ibo = 0;

	if (GLES1_CONFIG->support_vbo) {
		if (use_transient && vbo_idx < BatchType::BatchData3D::TRANSIENT_RING_SIZE) {
			r_gl_vbo = bdata.transient_vbo_ring[vbo_idx].gl_vertex_buffer;
			r_gl_ibo = bdata.transient_vbo_ring[vbo_idx].gl_index_buffer;
		} else if (bdata.vbo_pool.size() > vbo_idx) {
			r_gl_vbo = bdata.vbo_pool[vbo_idx].gl_vertex_buffer;
			r_gl_ibo = bdata.vbo_pool[vbo_idx].gl_index_buffer;
		}
	}

	if (r_gl_vbo == 0 || r_gl_ibo == 0) {
		const uint64_t vbo_byte_ofs = (p_batch != nullptr) ? static_cast<uint64_t>(p_batch->vbo_byte_offset) : 0ULL;
		const uint64_t ibo_byte_ofs = (p_batch != nullptr) ? static_cast<uint64_t>(p_batch->ibo_byte_offset) : 0ULL;
		const uint64_t vert_count = (p_batch != nullptr) ? static_cast<uint64_t>(p_batch->num_verts) : 0ULL;
		const uint64_t idx_count = (p_batch != nullptr) ? static_cast<uint64_t>(p_batch->num_indices) : 0ULL;

		const uint64_t required_vbo_bytes = vbo_byte_ofs + (vert_count * static_cast<uint64_t>(bdata.unit_vertices.get_unit_size_bytes()));
		const uint64_t required_ibo_bytes = ibo_byte_ofs + (idx_count * sizeof(uint16_t));

		if (r_gl_vbo == 0 && (bdata.client_vbo_retain.is_empty() || required_vbo_bytes > static_cast<uint64_t>(bdata.client_vbo_retain.size()))) {
			return false;
		}
		if (r_gl_ibo == 0 && (bdata.client_ibo_retain.is_empty() || required_ibo_bytes > static_cast<uint64_t>(bdata.client_ibo_retain.size()))) {
			return false;
		}
	}
	return true;
}

const uint8_t* RasterizerSceneGLES1::_batch_util_resolve_base_ptr(GLuint &r_gl_vbo, const uint32_t &r_offset) {
	const uint8_t *ptr = nullptr;
	if (r_gl_vbo != 0) {
		glBindBuffer(GL_ARRAY_BUFFER, r_gl_vbo);
		ptr = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(r_offset));
	} else {
		if (GLES1_CONFIG->support_vbo) {
			glBindBuffer(GL_ARRAY_BUFFER, 0);
		}
		ptr = bdata.client_vbo_retain.ptr() + r_offset;
	}
	return ptr;
}

void RasterizerSceneGLES1::_batch_util_reset_vbo_pools() {
	// Reset VBO index and sub-allocation cursors. We require this to
	// preserve full-scene VBO caching for our multi-pass lighting replays
	// while retaining cached_slots for frame N+1.
	if (GLES1_CONFIG->support_vbo && bdata.vbo_pool.size() > BatchType::BatchData3D::SOFT_PERSISTENT_VBO_POOLS) {
		GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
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
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_reset_vbo_pools: stale_pool_shrink");
	}

	bdata.advance_persistent_admission_frame();
	bdata.advance_transient_ring();
	bdata.current_vbo_index = 0;
	bdata.current_vbo_byte_offset = 0;
	bdata.current_ibo_byte_offset = 0;
	bdata.current_vbo_slot_index = 0;
}

bool RasterizerSceneGLES1::_batch_util_is_depth_pass() const {
	return bdata.pass_mode == PASS_MODE_SHADOW || bdata.pass_mode == PASS_MODE_DEPTH;
}

bool RasterizerSceneGLES1::_batch_util_is_depth_only_flags(uint32_t p_flags) const {
	return _batch_util_is_depth_pass() && !(p_flags & BatcherEnums::BTF_3D_USES_ALPHA_CLIP);
}

bool RasterizerSceneGLES1::_batch_util_is_depth_alpha_flags(uint32_t p_flags) const {
	return _batch_util_is_depth_pass() && (p_flags & BatcherEnums::BTF_3D_USES_ALPHA_CLIP) != 0;
}

bool RasterizerSceneGLES1::_batch_util_is_depth_only_fvf(BatcherEnums::FVF p_fvf) {
	return p_fvf == BatcherEnums::FVF_3D_DEPTH_MINIMAL || p_fvf == BatcherEnums::FVF_DEPTH_ONLY;
}

bool RasterizerSceneGLES1::_batch_util_is_depth_alpha_fvf(BatcherEnums::FVF p_fvf) {
	return p_fvf == BatcherEnums::FVF_3D_DEPTH_ALPHA_MINIMAL || p_fvf == BatcherEnums::FVF_DEPTH_ALPHA;
}

bool RasterizerSceneGLES1::_batch_util_is_colored_tier_fvf(BatcherEnums::FVF p_fvf) {
	return (
		p_fvf == BatcherEnums::FVF_3D_TIER2_COLOR ||
		p_fvf == BatcherEnums::FVF_3D_TIER3_TANGENT ||
		p_fvf == BatcherEnums::FVF_3D_TIER4_PALETTE ||
		p_fvf == BatcherEnums::FVF_3D_PALETTE_INSTANCED ||
		p_fvf == BatcherEnums::FVF_REGULAR ||
		p_fvf == BatcherEnums::FVF_INSTANCED
	);
}

RasterizerSceneGLES1::BatchFVFOffsetsGLES1 RasterizerSceneGLES1::_batch_util_get_fvf_offsets(BatcherEnums::FVF p_fvf) {
	BatchFVFOffsetsGLES1 ofs{};
	if (_batch_util_is_depth_only_fvf(p_fvf)) {
		ofs.pos = offsetof(BatchType::BatchVertex3DDepthMinimal, pos);
		ofs.m_idx = offsetof(BatchType::BatchVertex3DDepthMinimal, matrix_index);
	} else if (_batch_util_is_depth_alpha_fvf(p_fvf)) {
		ofs.pos = offsetof(BatchType::BatchVertex3DDepthAlphaMinimal, pos);
		ofs.uv = offsetof(BatchType::BatchVertex3DDepthAlphaMinimal, uv);
		ofs.col = offsetof(BatchType::BatchVertex3DDepthAlphaMinimal, color);
		ofs.m_idx = offsetof(BatchType::BatchVertex3DDepthAlphaMinimal, matrix_index);
		ofs.weight = offsetof(BatchType::BatchVertex3DDepthAlphaMinimal, weight);
	} else if (p_fvf == BatcherEnums::FVF_3D_TIER1_BASE) {
		ofs.pos = offsetof(BatchType::BatchVertex3DTier1, pos);
		ofs.norm = offsetof(BatchType::BatchVertex3DTier1, normal);
		ofs.uv = offsetof(BatchType::BatchVertex3DTier1, uv);
	} else if (p_fvf == BatcherEnums::FVF_3D_TIER2_COLOR) {
		ofs.pos = offsetof(BatchType::BatchVertex3DTier2, pos);
		ofs.col = offsetof(BatchType::BatchVertex3DTier2, color);
		ofs.norm = offsetof(BatchType::BatchVertex3DTier2, normal);
		ofs.uv = offsetof(BatchType::BatchVertex3DTier2, uv);
		ofs.uv2 = offsetof(BatchType::BatchVertex3DTier2, uv2);
		ofs.has_uv2 = true;
	} else if (p_fvf == BatcherEnums::FVF_3D_TIER3_TANGENT) {
		ofs.pos = offsetof(BatchType::BatchVertex3DTier3, pos);
		ofs.col = offsetof(BatchType::BatchVertex3DTier3, color);
		ofs.norm = offsetof(BatchType::BatchVertex3DTier3, normal);
		ofs.uv = offsetof(BatchType::BatchVertex3DTier3, uv);
		ofs.uv2 = offsetof(BatchType::BatchVertex3DTier3, uv2);
		ofs.has_uv2 = true;
	} else {
		ofs.pos = offsetof(BatchType::BatchVertex3DTier4, pos);
		ofs.col = offsetof(BatchType::BatchVertex3DTier4, color);
		ofs.norm = offsetof(BatchType::BatchVertex3DTier4, normal);
		ofs.m_idx = offsetof(BatchType::BatchVertex3DTier4, matrix_index);
		ofs.uv = offsetof(BatchType::BatchVertex3DTier4, uv);
		ofs.uv2 = offsetof(BatchType::BatchVertex3DTier4, uv2);
		ofs.weight = offsetof(BatchType::BatchVertex3DTier4, weights);
		ofs.has_uv2 = true;
	}
	return ofs;
}

void RasterizerSceneGLES1::_batch_util_draw_surface_instances_draw_call(bool &r_has_indices, bool &r_use_index_buffer, const uint8_t *p_index_client_ptr, GLenum p_primitive_gl, int p_drawn_count, GLenum &r_index_type, const size_t &r_index_byte_offset) {
	if (r_has_indices) {
		if (r_use_index_buffer && GLES1_CONFIG->support_vbo) {
			glDrawElements(p_primitive_gl, p_drawn_count, r_index_type, reinterpret_cast<const void *>(static_cast<uintptr_t>(r_index_byte_offset)));
		} else if (p_index_client_ptr) {
			glDrawElements(p_primitive_gl, p_drawn_count, r_index_type, p_index_client_ptr + r_index_byte_offset);
		}
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_draw_surface_instances_draw_call: glDrawElements");
	} else {
		glDrawArrays(p_primitive_gl, 0, p_drawn_count);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_util_draw_surface_instances_draw_call: glDrawArrays");
	}
}

#endif // GLES1_ENABLED
