/**************************************************************************/
/*  mesh_storage.cpp                                                      */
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

#include "mesh_storage.h"
#include "config.h"
#include "texture_storage.h"
#include "utilities.h"

using namespace GLES1;

MeshStorage *MeshStorage::singleton = nullptr;

MeshStorage *MeshStorage::get_singleton() {
	return singleton;
}

MeshStorage::MeshStorage() {
	singleton = this;

	{
		skeleton_shader.shader.initialize();
		skeleton_shader.shader_version = skeleton_shader.shader.version_create();
	}
}

MeshStorage::~MeshStorage() {
	singleton = nullptr;
	skeleton_shader.shader.version_free(skeleton_shader.shader_version);
}

/* MESH API */

RID MeshStorage::mesh_allocate() {
	return mesh_owner.allocate_rid();
}

void MeshStorage::mesh_initialize(RID p_rid) {
	mesh_owner.initialize_rid(p_rid, Mesh());
}

void MeshStorage::mesh_free(RID p_rid) {
	mesh_clear(p_rid);
	mesh_set_shadow_mesh(p_rid, RID());
	Mesh *mesh = mesh_owner.get_or_null(p_rid);
	ERR_FAIL_NULL(mesh);

	mesh->dependency.deleted_notify(p_rid);
	if (mesh->instances.size()) {
		ERR_PRINT("deleting mesh with active instances");
		for (MeshInstance *mi : mesh->instances) {
			_mesh_instance_clear(mi);
			mi->mesh = nullptr;
		}
		mesh->instances.clear();
	}
	if (mesh->shadow_owners.size()) {
		for (Mesh *E : mesh->shadow_owners) {
			Mesh *shadow_owner = E;
			shadow_owner->shadow_mesh = RID();
			shadow_owner->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);
		}
	}
	mesh_owner.free(p_rid);
}

void MeshStorage::mesh_set_blend_shape_count(RID p_mesh, int p_blend_shape_count) {
	ERR_FAIL_COND(p_blend_shape_count < 0);

	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);

	ERR_FAIL_COND(mesh->surface_count > 0); //surfaces already exist
	mesh->blend_shape_count = p_blend_shape_count;
}

bool MeshStorage::mesh_needs_instance(RID p_mesh, bool p_has_skeleton) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, false);

	return mesh->blend_shape_count > 0 || (mesh->has_bone_weights && p_has_skeleton);
}

void MeshStorage::mesh_add_surface(RID p_mesh, const RS::SurfaceData &p_surface) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);

	Mesh::Surface *s = memnew(Mesh::Surface);
	ERR_FAIL_NULL(s);

	// Layout Setup
	s->uncompressed_stride = 0;
	if (p_surface.format & RS::ARRAY_FORMAT_VERTEX) {
		s->uncompressed_stride += (p_surface.format & RS::ARRAY_FLAG_USE_2D_VERTICES) ? (sizeof(float) * 2) : (sizeof(float) * 3);
	}
	if (p_surface.format & RS::ARRAY_FORMAT_NORMAL) {
		s->uncompressed_stride += (p_surface.format & RS::ARRAY_FLAG_USE_2D_VERTICES) ? (sizeof(float) * 4) : (sizeof(float) * 3);
	}
	if (!(p_surface.format & RS::ARRAY_FLAG_USE_2D_VERTICES) && (p_surface.format & RS::ARRAY_FORMAT_TANGENT)) {
		s->uncompressed_stride += sizeof(float) * 4;
	}

	if (p_surface.vertex_count > 0 && s->uncompressed_stride > 0) {
		s->uncompressed_buffer.resize(p_surface.vertex_count * s->uncompressed_stride);

		// We must be absolutely certain that data the size is equal
		// to our uncompressed size and that the resize matches.
		ERR_FAIL_COND(s->uncompressed_buffer.size() != static_cast<int>(p_surface.vertex_count * s->uncompressed_stride));
	}

	// Store the data how it came in
	s->original_format = p_surface.format;
	s->original_vertex_count = p_surface.vertex_count;
	s->original_vertex_data = p_surface.vertex_data;
	s->original_attribute_data = p_surface.attribute_data;
	s->original_blend_shape_data = p_surface.blend_shape_data;
	s->original_skin_data = p_surface.skin_data;

	RS::SurfaceData surface_data = p_surface;
	_decompress_surface_data(surface_data, s);
	s->uncompressed_blend_shape_buffer = surface_data.blend_shape_data;

	s->format = surface_data.format;
	s->primitive = surface_data.primitive;

	// Partition oversized static surfaces into hardware-safe contiguous sub-ranges
	// before uploading the single VBO/ABO/IBO.
	_mesh_surface_partition_draw_ranges(mesh, s, surface_data);

	s->vertex_buffer = 0;
	s->attribute_buffer = 0;
	s->index_buffer = 0;
	s->skin_buffer = 0;

	GLint prev_array_buffer = 0;
	GLint prev_element_buffer = 0;

	// Bind our buffers
	if (GLES1_CONFIG->support_vbo && GLES1_CONFIG->support_state_queries) {
		glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_array_buffer);
		GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: glGetIntegerv GL_ARRAY_BUFFER_BINDING");
		glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &prev_element_buffer);
		GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: glGetIntegerv GL_ELEMENT_ARRAY_BUFFER_BINDING");
	}

	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();

	// Vertex buffer
	if (surface_data.vertex_data.size()) {
		if (GLES1_CONFIG->support_vbo && !utils->vram_gov_is_oom_locked()) {
			glGenBuffers(1, &s->vertex_buffer);
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: glGenBuffers (vertex buffer)");
		}

		if (s->vertex_buffer != 0) {
			glBindBuffer(GL_ARRAY_BUFFER, s->vertex_buffer);
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: glBindBuffer (vertex buffer)");
			if (!utils->buffer_allocate_data(
					GL_ARRAY_BUFFER,
					s->vertex_buffer,
					surface_data.vertex_data.size(),
					surface_data.vertex_data.ptr(),
					(s->format & RS::ARRAY_FLAG_USE_DYNAMIC_UPDATE) ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW,
					"Mesh vertex buffer",
					VRAM_DOMAIN_SCENE_PERSISTENT)
			) {
				// If we couldn't allocate, then use the fallback data
				// from CPU memory. That at least gets meshes rendering.
				glBindBuffer(GL_ARRAY_BUFFER, 0);
				glDeleteBuffers(1, &s->vertex_buffer);
				s->vertex_buffer = 0;
				s->vertex_buffer_fallback = surface_data.vertex_data;
			}
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: buffer_allocate_data (vertex buffer)");
		} else {
#if defined(DEBUG_ENABLED) || defined(TOOLS_ENABLED)
			WARN_PRINT_ONCE("GLES1: Failed to generate vertex buffer. Using client memory fallback.");
#endif
			s->vertex_buffer_fallback = surface_data.vertex_data;
		}

		s->vertex_buffer_size = surface_data.vertex_data.size();
	}

	// Attribute buffer
	if (surface_data.attribute_data.size()) {
		if (GLES1_CONFIG->support_vbo && !utils->vram_gov_is_oom_locked()) {
			glGenBuffers(1, &s->attribute_buffer);
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: glGenBuffers (attributes buffer)");
		}

		if (s->attribute_buffer != 0) {
			glBindBuffer(GL_ARRAY_BUFFER, s->attribute_buffer);
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: glBindBuffer (attributes buffer)");
			if (!utils->buffer_allocate_data(
					GL_ARRAY_BUFFER,
					s->attribute_buffer,
					surface_data.attribute_data.size(),
					surface_data.attribute_data.ptr(),
					(s->format & RS::ARRAY_FLAG_USE_DYNAMIC_UPDATE) ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW,
					"Mesh attribute buffer",
					VRAM_DOMAIN_SCENE_PERSISTENT)
			) {
				glBindBuffer(GL_ARRAY_BUFFER, 0);
				glDeleteBuffers(1, &s->attribute_buffer);
				s->attribute_buffer = 0;
				s->attribute_buffer_fallback = surface_data.attribute_data;
			}
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: buffer_allocate_data (attributes buffer)");
		} else {
#if defined(DEBUG_ENABLED) || defined(TOOLS_ENABLED)
			WARN_PRINT_ONCE("GLES1: Failed to generate attribute buffer. Using client memory fallback.");
#endif
			s->attribute_buffer_fallback = surface_data.attribute_data;
		}

		s->attribute_buffer_size = surface_data.attribute_data.size();
	}

	// Index buffer
	if (surface_data.index_count) {
		if (GLES1_CONFIG->support_vbo && !utils->vram_gov_is_oom_locked()) {
			glGenBuffers(1, &s->index_buffer);
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: glGenBuffers (indices buffer)");
		}

		if (s->index_buffer != 0) {
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->index_buffer);
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: glBindBuffer (indices buffer)");
			if (!utils->buffer_allocate_data(
					GL_ELEMENT_ARRAY_BUFFER,
					s->index_buffer,
					surface_data.index_data.size(),
					surface_data.index_data.ptr(),
					GL_STATIC_DRAW,
					"Mesh index buffer",
					VRAM_DOMAIN_SCENE_PERSISTENT)
			) {
				glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
				glDeleteBuffers(1, &s->index_buffer);
				s->index_buffer = 0;
				s->index_buffer_fallback = surface_data.index_data;
			}
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: buffer_allocate_data (indices buffer)");
		} else {
#if defined(DEBUG_ENABLED) || defined(TOOLS_ENABLED)
			WARN_PRINT_ONCE("GLES1: Failed to generate index buffer. Using client memory fallback.");
#endif
			s->index_buffer_fallback = surface_data.index_data;
		}

		s->index_count = surface_data.index_count;
		s->index_buffer_size = surface_data.index_data.size();
	}

	// Skin buffer
	if (surface_data.skin_data.size()) {
		if (GLES1_CONFIG->support_vbo && !utils->vram_gov_is_oom_locked()) {
			glGenBuffers(1, &s->skin_buffer);
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: glGenBuffers (skin buffer)");
		}

		if (s->skin_buffer != 0) {
			glBindBuffer(GL_ARRAY_BUFFER, s->skin_buffer);
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: glBindBuffer (skin buffer)");
			if (!utils->buffer_allocate_data(
					GL_ARRAY_BUFFER,
					s->skin_buffer,
					surface_data.skin_data.size(),
					surface_data.skin_data.ptr(),
					(s->format & RS::ARRAY_FLAG_USE_DYNAMIC_UPDATE) ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW,
					"Mesh skin buffer",
					VRAM_DOMAIN_SCENE_PERSISTENT)
			) {
				glBindBuffer(GL_ARRAY_BUFFER, 0);
				glDeleteBuffers(1, &s->skin_buffer);
				s->skin_buffer = 0;
				s->skin_buffer_fallback = surface_data.skin_data;
			}
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: buffer_allocate_data (skin buffer)");
		} else {
#if defined(DEBUG_ENABLED) || defined(TOOLS_ENABLED)
			WARN_PRINT_ONCE("GLES1: Failed to generate skin buffer. Using client memory fallback.");
#endif
			s->skin_buffer_fallback = surface_data.skin_data;
		}
		s->skin_buffer_size = surface_data.skin_data.size();
	}

	// Generate wireframe index buffer for triangle surfaces when requested by config.
	if (GLES1_CONFIG->generate_wireframes && s->primitive == RS::PRIMITIVE_TRIANGLES && (surface_data.index_count > 0 || surface_data.vertex_count > 0)) {
		s->wireframe = memnew(Mesh::Surface::Wireframe);
		const bool use_16_bit = (surface_data.index_count > 0)
				? (s->index_type == GL_UNSIGNED_SHORT)
				: (surface_data.vertex_count <= 65536U || !GLES1_CONFIG->support_32_bits_indices || s->draw_ranges.size() > 1);
		s->wireframe->index_type = use_16_bit ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;

		const uint32_t wf_index_count = (surface_data.index_count > 0 ? surface_data.index_count : surface_data.vertex_count) * 2U;
		s->wireframe->index_count = wf_index_count;

		Vector<uint8_t> wf_bytes;
		if (use_16_bit) {
			s->wireframe->index_buffer_size = wf_index_count * sizeof(uint16_t);
			wf_bytes.resize(s->wireframe->index_buffer_size);
			uint8_t *wr = wf_bytes.ptrw();

			if (surface_data.index_count > 0) {
				const uint8_t *src_idx = surface_data.index_data.ptr();
				const uint32_t src_bytes = static_cast<uint32_t>(surface_data.index_data.size());
				for (uint32_t i = 0; i + 5 < wf_index_count; i += 6) {
					const uint32_t base = i / 2U;
					const uint32_t byte_ofs = base * sizeof(uint16_t);
					if (unlikely(byte_ofs + (3U * sizeof(uint16_t)) > src_bytes)) {
						break;
					}
					const uint16_t i0 = unaligned_read<uint16_t>(src_idx + byte_ofs + (0U * sizeof(uint16_t)));
					const uint16_t i1 = unaligned_read<uint16_t>(src_idx + byte_ofs + (1U * sizeof(uint16_t)));
					const uint16_t i2 = unaligned_read<uint16_t>(src_idx + byte_ofs + (2U * sizeof(uint16_t)));
					unaligned_write<uint16_t>(wr + ((i + 0) * sizeof(uint16_t)), i0);
					unaligned_write<uint16_t>(wr + ((i + 1) * sizeof(uint16_t)), i1);
					unaligned_write<uint16_t>(wr + ((i + 2) * sizeof(uint16_t)), i1);
					unaligned_write<uint16_t>(wr + ((i + 3) * sizeof(uint16_t)), i2);
					unaligned_write<uint16_t>(wr + ((i + 4) * sizeof(uint16_t)), i2);
					unaligned_write<uint16_t>(wr + ((i + 5) * sizeof(uint16_t)), i0);
				}
			} else if (s->draw_ranges.size() > 1) {
				// Generate range-local 0-based line indices to match vertex_offset partitioning.
				uint32_t write_ofs = 0;
				for (uint32_t r = 0; r < s->draw_ranges.size(); r++) {
					const uint32_t r_verts = s->draw_ranges[r].vertex_count;
					for (uint32_t v = 0; v + 2 < r_verts && write_ofs + 5 < wf_index_count; v += 3) {
						unaligned_write<uint16_t>(wr + ((write_ofs + 0) * sizeof(uint16_t)), static_cast<uint16_t>(v + 0));
						unaligned_write<uint16_t>(wr + ((write_ofs + 1) * sizeof(uint16_t)), static_cast<uint16_t>(v + 1));
						unaligned_write<uint16_t>(wr + ((write_ofs + 2) * sizeof(uint16_t)), static_cast<uint16_t>(v + 1));
						unaligned_write<uint16_t>(wr + ((write_ofs + 3) * sizeof(uint16_t)), static_cast<uint16_t>(v + 2));
						unaligned_write<uint16_t>(wr + ((write_ofs + 4) * sizeof(uint16_t)), static_cast<uint16_t>(v + 2));
						unaligned_write<uint16_t>(wr + ((write_ofs + 5) * sizeof(uint16_t)), static_cast<uint16_t>(v + 0));
						write_ofs += 6;
					}
				}
			} else {
				for (uint32_t i = 0; i + 5 < wf_index_count; i += 6) {
					const uint32_t base = i / 2U;
					unaligned_write<uint16_t>(wr + ((i + 0) * sizeof(uint16_t)), static_cast<uint16_t>(base + 0));
					unaligned_write<uint16_t>(wr + ((i + 1) * sizeof(uint16_t)), static_cast<uint16_t>(base + 1));
					unaligned_write<uint16_t>(wr + ((i + 2) * sizeof(uint16_t)), static_cast<uint16_t>(base + 1));
					unaligned_write<uint16_t>(wr + ((i + 3) * sizeof(uint16_t)), static_cast<uint16_t>(base + 2));
					unaligned_write<uint16_t>(wr + ((i + 4) * sizeof(uint16_t)), static_cast<uint16_t>(base + 2));
					unaligned_write<uint16_t>(wr + ((i + 5) * sizeof(uint16_t)), static_cast<uint16_t>(base + 0));
				}
			}
		} else {
			s->wireframe->index_buffer_size = wf_index_count * sizeof(uint32_t);
			wf_bytes.resize(s->wireframe->index_buffer_size);
			uint8_t *wr = wf_bytes.ptrw();

			if (surface_data.index_count > 0) {
				const uint8_t *src_idx = surface_data.index_data.ptr();
				const uint32_t src_bytes = static_cast<uint32_t>(surface_data.index_data.size());
				for (uint32_t i = 0; i + 5 < wf_index_count; i += 6) {
					const uint32_t base = i / 2U;
					const uint32_t byte_ofs = base * sizeof(uint32_t);
					if (unlikely(byte_ofs + (3U * sizeof(uint32_t)) > src_bytes)) {
						break;
					}
					const uint32_t i0 = unaligned_read<uint32_t>(src_idx + byte_ofs + (0U * sizeof(uint32_t)));
					const uint32_t i1 = unaligned_read<uint32_t>(src_idx + byte_ofs + (1U * sizeof(uint32_t)));
					const uint32_t i2 = unaligned_read<uint32_t>(src_idx + byte_ofs + (2U * sizeof(uint32_t)));
					unaligned_write<uint32_t>(wr + ((i + 0) * sizeof(uint32_t)), i0);
					unaligned_write<uint32_t>(wr + ((i + 1) * sizeof(uint32_t)), i1);
					unaligned_write<uint32_t>(wr + ((i + 2) * sizeof(uint32_t)), i1);
					unaligned_write<uint32_t>(wr + ((i + 3) * sizeof(uint32_t)), i2);
					unaligned_write<uint32_t>(wr + ((i + 4) * sizeof(uint32_t)), i2);
					unaligned_write<uint32_t>(wr + ((i + 5) * sizeof(uint32_t)), i0);
				}
			} else {
				for (uint32_t i = 0; i + 5 < wf_index_count; i += 6) {
					const uint32_t base = i / 2U;
					unaligned_write<uint32_t>(wr + ((i + 0) * sizeof(uint32_t)), base + 0);
					unaligned_write<uint32_t>(wr + ((i + 1) * sizeof(uint32_t)), base + 1);
					unaligned_write<uint32_t>(wr + ((i + 2) * sizeof(uint32_t)), base + 1);
					unaligned_write<uint32_t>(wr + ((i + 3) * sizeof(uint32_t)), base + 2);
					unaligned_write<uint32_t>(wr + ((i + 4) * sizeof(uint32_t)), base + 2);
					unaligned_write<uint32_t>(wr + ((i + 5) * sizeof(uint32_t)), base + 0);
				}
			}
		}

		if (GLES1_CONFIG->support_vbo && !utils->vram_gov_is_oom_locked()) {
			glGenBuffers(1, &s->wireframe->index_buffer);
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: glGenBuffers (wireframe index buffer)");
		}

		if (s->wireframe->index_buffer != 0) {
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->wireframe->index_buffer);
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: glBindBuffer (wireframe index buffer)");
			if (!utils->buffer_allocate_data(
					GL_ELEMENT_ARRAY_BUFFER,
					s->wireframe->index_buffer,
					s->wireframe->index_buffer_size,
					wf_bytes.ptr(),
					GL_STATIC_DRAW,
					"Mesh wireframe index buffer",
					VRAM_DOMAIN_SCENE_PERSISTENT)
			) {
				// Fallback to client memory if VRAM allocation fails.
				glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
				glDeleteBuffers(1, &s->wireframe->index_buffer);
				s->wireframe->index_buffer = 0;
				s->wireframe->index_buffer_fallback = wf_bytes;
			}
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: buffer_allocate_data (wireframe index buffer)");
		} else {
			s->wireframe->index_buffer_fallback = wf_bytes;
		}
	}

	// Restore bindings
	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, prev_array_buffer);
		GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: restore prev GL_ARRAY_BUFFER");
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, prev_element_buffer);
		GL_CHECK_ERROR("GLES1::MeshStorage::mesh_add_surface: restore prev GL_ELEMENT_ARRAY_BUFFER");
	}

	// Skeleton / transform properties
	s->bone_aabbs = surface_data.bone_aabbs;
	s->mesh_to_skeleton_xform = surface_data.mesh_to_skeleton_xform;
	s->uv_scale = surface_data.uv_scale;

	if (surface_data.format & RS::ARRAY_FORMAT_BONES) {
		mesh->has_bone_weights = true;
	}

	// Parse format bitfield into OpenGL attributes
	const uint64_t base_input_mask = s->format & ((1ULL << RS::ARRAY_INDEX) - 1ULL);
	s->version_count = 1;
	s->versions = (Mesh::Surface::Version *)memalloc(sizeof(Mesh::Surface::Version));
	ERR_FAIL_NULL(s->versions);

	::new (&s->versions[0]) Mesh::Surface::Version();
	_mesh_surface_generate_version_for_input_mask(s->versions[0], s, base_input_mask);
	s->version_index_map.insert(base_input_mask, 0U);

	s->vertex_count = surface_data.vertex_count;
	s->aabb = surface_data.aabb;

	if (mesh->surface_count == 0) {
		mesh->aabb = surface_data.aabb;
	} else {
		mesh->aabb.merge_with(surface_data.aabb);
	}
	mesh->skeleton_aabb_version = 0;

	s->material = surface_data.material;

	mesh->surfaces = (Mesh::Surface **)memrealloc(mesh->surfaces, sizeof(Mesh::Surface *) * (mesh->surface_count + 1));
	ERR_FAIL_NULL(mesh->surfaces);

	mesh->surfaces[mesh->surface_count] = s;
	mesh->surface_count++;

	for (MeshInstance *mi : mesh->instances) {
		_mesh_instance_add_surface(mi, mesh, mesh->surface_count - 1);
	}

	mesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);
}

void MeshStorage::_mesh_surface_partition_draw_ranges(const Mesh *p_mesh, Mesh::Surface *s, RS::SurfaceData &r_surface_data) {
	ERR_FAIL_NULL(s);
	s->draw_ranges.clear();

	const uint32_t orig_verts = r_surface_data.vertex_count;
	const uint32_t orig_inds = r_surface_data.index_count;
	s->index_type = (orig_verts <= 65536 && orig_verts > 0) ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;

	if (orig_verts == 0) {
		return;
	}

	const uint32_t cfg_max_verts = (GLES1_CONFIG->max_elements_vertices > 0) ? static_cast<uint32_t>(GLES1_CONFIG->max_elements_vertices) : 65535U;
	const uint32_t cfg_max_inds = (GLES1_CONFIG->max_elements_indices > 0) ? static_cast<uint32_t>(GLES1_CONFIG->max_elements_indices) : 131072U;

	// Only trigger partitioning when the surface actually exceeds the driver's reported element limits,
	// or when 32-bit indices are unsupported and vertex count exceeds 16-bit index range.
	const bool needs_16bit_split = (orig_inds > 0 && !GLES1_CONFIG->support_32_bits_indices && orig_verts > 65536U);
	const bool exceeds_hw_limits = (orig_verts > cfg_max_verts) || (orig_inds > cfg_max_inds);

	// When partitioning does run, clamp each indexed chunk to 65535 vertices so chunk-local indices fit in uint16_t.
	const uint32_t max_verts = (orig_inds > 0) ? MIN(cfg_max_verts, 65535U) : cfg_max_verts;
	const uint32_t max_inds = cfg_max_inds;

	// Dynamic, skinned, and blend-shape surfaces update their vertex buffers in-place
	// with 1:1 vertex indices, so they remain a single DrawRange.
	const bool is_deformable_or_dynamic = (
		(p_mesh && p_mesh->blend_shape_count > 0) ||
		((s->format & (RS::ARRAY_FORMAT_BONES | RS::ARRAY_FLAG_USE_DYNAMIC_UPDATE)) != 0)
	);

	uint32_t prim_step = 0;
	switch (s->primitive) {
		case RS::PRIMITIVE_TRIANGLES:
			prim_step = 3;
			break;
		case RS::PRIMITIVE_LINES:
			prim_step = 2;
			break;
		case RS::PRIMITIVE_POINTS:
			prim_step = 1;
			break;
		default:
			prim_step = 0;
			break;
	}

	if (
		(!exceeds_hw_limits && !needs_16bit_split) ||
		is_deformable_or_dynamic ||
		prim_step == 0 ||
		max_verts < prim_step ||
		(orig_inds > 0 && max_inds < prim_step)
	) {
		Mesh::Surface::DrawRange single_range;
		single_range.vertex_offset = 0;
		single_range.index_offset = 0;
		single_range.index_count = orig_inds;
		single_range.vertex_count = orig_verts;
		s->draw_ranges.push_back(single_range);
		return;
	}

	// Unindexed surface: split directly into aligned vertex sub-ranges without rewriting buffers.
	if (orig_inds == 0) {
		const uint32_t aligned_step = (max_verts / prim_step) * prim_step;
		uint32_t v_ofs = 0;
		while (v_ofs < orig_verts) {
			uint32_t v_cnt = MIN(aligned_step, orig_verts - v_ofs);
			v_cnt = (v_cnt / prim_step) * prim_step;
			if (v_cnt == 0) {
				break;
			}
			Mesh::Surface::DrawRange range;
			range.vertex_offset = v_ofs;
			range.index_offset = 0;
			range.index_count = 0;
			range.vertex_count = v_cnt;
			s->draw_ranges.push_back(range);
			v_ofs += v_cnt;
		}
		return;
	}

	// Indexed surface: partition and pack vertices contiguously per chunk into the single
	// primary VBO/ABO/IBO with 0-based uint16_t indices relative to each range's vertex_offset.
	const uint32_t v_stride = s->uncompressed_stride;
	const uint32_t a_stride = (!r_surface_data.attribute_data.is_empty() && orig_verts > 0) ? (static_cast<uint32_t>(r_surface_data.attribute_data.size()) / orig_verts) : 0;
	if (v_stride == 0 || r_surface_data.vertex_data.is_empty() || r_surface_data.index_data.is_empty()) {
		Mesh::Surface::DrawRange single_range;
		single_range.vertex_offset = 0;
		single_range.index_offset = 0;
		single_range.index_count = orig_inds;
		single_range.vertex_count = orig_verts;
		s->draw_ranges.push_back(single_range);
		return;
	}

	// Preserve original unpartitioned index buffer for mesh_get_surface readback.
	s->original_index_data = r_surface_data.index_data;

	const uint8_t *src_v = r_surface_data.vertex_data.ptr();
	const uint8_t *src_a = (a_stride > 0) ? r_surface_data.attribute_data.ptr() : nullptr;
	const uint8_t *src_i = r_surface_data.index_data.ptr();
	const bool src_use_16 = (orig_verts <= 65536U);

	LocalVector<int32_t> remap;
	remap.resize(orig_verts);
	memset(remap.ptr(), -1, remap.size() * sizeof(int32_t));

	LocalVector<uint32_t> used_verts;
	used_verts.reserve(max_verts);

	LocalVector<uint16_t> chunk_indices;
	chunk_indices.reserve(max_inds);

	LocalVector<uint8_t> out_v;
	out_v.reserve(r_surface_data.vertex_data.size());

	LocalVector<uint8_t> out_a;
	if (src_a) {
		out_a.reserve(r_surface_data.attribute_data.size());
	}

	LocalVector<uint16_t> out_i;
	out_i.reserve(orig_inds);

	uint32_t current_vertex_offset = 0;
	uint32_t current_index_offset = 0;

	const uint32_t prim_count = orig_inds / prim_step;
	for (uint32_t p = 0; p < prim_count; p++) {
		uint32_t p_idx[3] = { 0, 0, 0 };
		uint32_t new_verts = 0;

		for (uint32_t k = 0; k < prim_step; k++) {
			const uint32_t ii = (p * prim_step) + k;
			const uint32_t vi = src_use_16
					? static_cast<uint32_t>(unaligned_read<uint16_t>(src_i + ii * sizeof(uint16_t)))
					: unaligned_read<uint32_t>(src_i + ii * sizeof(uint32_t));
			p_idx[k] = (vi < orig_verts) ? vi : 0U;

			if (remap[p_idx[k]] < 0) {
				bool dup = false;
				for (uint32_t prev = 0; prev < k; prev++) {
					if (p_idx[prev] == p_idx[k]) {
						dup = true;
						break;
					}
				}
				if (!dup) {
					new_verts++;
				}
			}
		}

		if (
			(used_verts.size() + new_verts) > max_verts ||
			(chunk_indices.size() + prim_step) > max_inds
		) {
			// Flush current range into the unified output buffers.
			const uint32_t c_verts = used_verts.size();
			const uint32_t c_inds = chunk_indices.size();
			if (c_verts > 0 && c_inds > 0) {
				const uint32_t v_write_ofs = out_v.size();
				out_v.resize(v_write_ofs + (c_verts * v_stride));
				uint8_t *dst_v = out_v.ptr() + v_write_ofs;
				for (uint32_t k = 0; k < c_verts; k++) {
					memcpy(dst_v + (k * v_stride), src_v + (used_verts[k] * v_stride), v_stride);
				}

				if (src_a) {
					const uint32_t a_write_ofs = out_a.size();
					out_a.resize(a_write_ofs + (c_verts * a_stride));
					uint8_t *dst_a = out_a.ptr() + a_write_ofs;
					for (uint32_t k = 0; k < c_verts; k++) {
						memcpy(dst_a + (k * a_stride), src_a + (used_verts[k] * a_stride), a_stride);
					}
				}

				const uint32_t i_write_ofs = out_i.size();
				out_i.resize(i_write_ofs + c_inds);
				memcpy(out_i.ptr() + i_write_ofs, chunk_indices.ptr(), c_inds * sizeof(uint16_t));

				Mesh::Surface::DrawRange range;
				range.vertex_offset = current_vertex_offset;
				range.index_offset = current_index_offset;
				range.index_count = c_inds;
				range.vertex_count = c_verts;
				s->draw_ranges.push_back(range);

				current_vertex_offset += c_verts;
				current_index_offset += c_inds;

				for (uint32_t k = 0; k < c_verts; k++) {
					remap[used_verts[k]] = -1;
				}
				used_verts.clear();
				chunk_indices.clear();
			}
		}

		for (uint32_t k = 0; k < prim_step; k++) {
			const uint32_t vi = p_idx[k];
			if (remap[vi] < 0) {
				remap[vi] = static_cast<int32_t>(used_verts.size());
				used_verts.push_back(vi);
			}
			chunk_indices.push_back(static_cast<uint16_t>(remap[vi]));
		}
	}

	// Flush final range.
	if (!used_verts.is_empty() && !chunk_indices.is_empty()) {
		const uint32_t c_verts = used_verts.size();
		const uint32_t c_inds = chunk_indices.size();

		const uint32_t v_write_ofs = out_v.size();
		out_v.resize(v_write_ofs + (c_verts * v_stride));
		uint8_t *dst_v = out_v.ptr() + v_write_ofs;
		for (uint32_t k = 0; k < c_verts; k++) {
			memcpy(dst_v + (k * v_stride), src_v + (used_verts[k] * v_stride), v_stride);
		}

		if (src_a) {
			const uint32_t a_write_ofs = out_a.size();
			out_a.resize(a_write_ofs + (c_verts * a_stride));
			uint8_t *dst_a = out_a.ptr() + a_write_ofs;
			for (uint32_t k = 0; k < c_verts; k++) {
				memcpy(dst_a + (k * a_stride), src_a + (used_verts[k] * a_stride), a_stride);
			}
		}

		const uint32_t i_write_ofs = out_i.size();
		out_i.resize(i_write_ofs + c_inds);
		memcpy(out_i.ptr() + i_write_ofs, chunk_indices.ptr(), c_inds * sizeof(uint16_t));

		Mesh::Surface::DrawRange range;
		range.vertex_offset = current_vertex_offset;
		range.index_offset = current_index_offset;
		range.index_count = c_inds;
		range.vertex_count = c_verts;
		s->draw_ranges.push_back(range);

		current_vertex_offset += c_verts;
		current_index_offset += c_inds;
	}

	// Replace surface_data payloads with the partitioned single-buffer layout.
	r_surface_data.vertex_data.resize(out_v.size());
	memcpy(r_surface_data.vertex_data.ptrw(), out_v.ptr(), out_v.size());

	if (src_a) {
		r_surface_data.attribute_data.resize(out_a.size());
		memcpy(r_surface_data.attribute_data.ptrw(), out_a.ptr(), out_a.size());
	}

	r_surface_data.index_data.resize(out_i.size() * sizeof(uint16_t));
	memcpy(r_surface_data.index_data.ptrw(), out_i.ptr(), out_i.size() * sizeof(uint16_t));

	r_surface_data.vertex_count = current_vertex_offset;
	r_surface_data.index_count = current_index_offset;
	s->index_type = GL_UNSIGNED_SHORT;
}

void MeshStorage::_mesh_surface_clear(Mesh *mesh, int p_surface) {
	Mesh::Surface *s = mesh->surfaces[p_surface];
	ERR_FAIL_NULL(s);

	if (s->vertex_buffer != 0) {
		GLES1::Utilities::get_singleton()->buffer_free_data(s->vertex_buffer);
		s->vertex_buffer = 0;
	}
	s->vertex_buffer_fallback.clear();

	if (s->attribute_buffer != 0) {
		GLES1::Utilities::get_singleton()->buffer_free_data(s->attribute_buffer);
		s->attribute_buffer = 0;
	}
	s->attribute_buffer_fallback.clear();

	if (s->index_buffer != 0) {
		GLES1::Utilities::get_singleton()->buffer_free_data(s->index_buffer);
		s->index_buffer = 0;
	}
	s->index_buffer_fallback.clear();

	if (s->wireframe) {
		if (s->wireframe->index_buffer != 0) {
			GLES1::Utilities::get_singleton()->buffer_free_data(s->wireframe->index_buffer);
			s->wireframe->index_buffer = 0;
			GL_CHECK_ERROR("GLES1::MeshStorage::_mesh_surface_clear: buffer_free_data (wireframe index buffer)");
		}
		s->wireframe->index_buffer_fallback.clear();
		memdelete(s->wireframe);
		s->wireframe = nullptr;
	}

	if (s->skin_buffer != 0) {
		GLES1::Utilities::get_singleton()->buffer_free_data(s->skin_buffer);
		s->skin_buffer = 0;
	}
	s->skin_buffer_fallback.clear();

	s->uncompressed_buffer.clear();
	s->uncompressed_blend_shape_buffer.clear();
	s->uncompressed_stride = 0;

	if (s->versions) {
		memfree(s->versions);
	}

	memdelete(s);
}

int MeshStorage::mesh_get_blend_shape_count(RID p_mesh) const {
	const Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, -1);
	return mesh->blend_shape_count;
}

void MeshStorage::mesh_set_blend_shape_mode(RID p_mesh, RS::BlendShapeMode p_mode) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);
	ERR_FAIL_INDEX((int)p_mode, 2);

	mesh->blend_shape_mode = p_mode;
}

RS::BlendShapeMode MeshStorage::mesh_get_blend_shape_mode(RID p_mesh) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, RS::BLEND_SHAPE_MODE_NORMALIZED);
	return mesh->blend_shape_mode;
}

void MeshStorage::mesh_surface_update_vertex_region(RID p_mesh, int p_surface, int p_offset, const Vector<uint8_t> &p_data) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);
	ERR_FAIL_UNSIGNED_INDEX((uint32_t)p_surface, mesh->surface_count);
	ERR_FAIL_COND(p_data.is_empty());

	Mesh::Surface *s = mesh->surfaces[p_surface];
	uint64_t data_size = p_data.size();
	const uint8_t *r = p_data.ptr();
	ERR_FAIL_NULL(r);

	Vector<uint8_t> cl_vertex_scratch;
	uint64_t upload_offset = p_offset;
	uint64_t upload_size = data_size;
	const uint8_t *upload_ptr = r;

	if (p_offset + data_size <= (uint64_t)s->original_vertex_data.size()) {
		memcpy(s->original_vertex_data.ptrw() + p_offset, r, data_size);
	}

	const bool is_cl = GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl;
	const bool needs_decompression = (
		s->vertex_count > 0 &&
		s->uncompressed_stride > 0 &&
		(is_cl ||
			s->original_vertex_data.size() != (int64_t)s->vertex_buffer_size ||
			(s->original_format & (RS::ARRAY_FLAG_COMPRESS_ATTRIBUTES | RS::ARRAY_FORMAT_NORMAL | RS::ARRAY_FORMAT_TANGENT)) != 0)
	);

	if (needs_decompression && p_offset + data_size <= (uint64_t)s->original_vertex_data.size()) {
		RS::SurfaceData sd;
		sd.format = s->original_format;
		sd.vertex_data = s->original_vertex_data;
		sd.vertex_count = s->vertex_count;
		sd.aabb = (mesh->custom_aabb != AABB()) ? mesh->custom_aabb : s->aabb;

		if (sd.format & RS::ARRAY_FLAG_USE_2D_VERTICES) {
			_decompress_surface_data_2d(sd, s);
		} else {
			_decompress_surface_data_3d(sd, s);
		}

		upload_offset = 0;
		upload_size = s->uncompressed_buffer.size();
		upload_ptr = s->uncompressed_buffer.ptr();
	} else {
		ERR_FAIL_COND(p_offset + data_size > s->vertex_buffer_size);
		if (p_offset + data_size <= (uint64_t)s->uncompressed_buffer.size()) {
			memcpy(s->uncompressed_buffer.ptrw() + p_offset, r, data_size);
		}
	}

	ERR_FAIL_COND(upload_offset + upload_size > s->vertex_buffer_size);

	// Convert the data to Fixed when in a CL context
	if (
		GLES1_CONFIG->is_common_lite &&
		!GLES1_CONFIG->is_desktop_gl &&
		upload_size > 0 &&
		upload_ptr != nullptr
	) {
		cl_vertex_scratch.resize(upload_size);
		memcpy(cl_vertex_scratch.ptrw(), upload_ptr, upload_size);
		_convert_floats_to_fixed_inplace(cl_vertex_scratch.ptrw(), upload_size / sizeof(float));
		upload_ptr = cl_vertex_scratch.ptr();
	}

	_invalidate_surface_cpu_array_caches(s);

	if (GLES1_CONFIG->support_vbo && likely(s->vertex_buffer != 0)) {
		// Capture
		GLint prev_array_buffer = 0;
		if (GLES1_CONFIG->support_state_queries) {
			glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_array_buffer);
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_surface_update_vertex_region: glGetIntegerv");
		}

		glBindBuffer(GL_ARRAY_BUFFER, s->vertex_buffer);
		GLES1::Utilities::get_singleton()->buffer_update_data(
			GL_ARRAY_BUFFER,
			s->vertex_buffer,
			upload_offset,
			upload_size,
			upload_ptr
		);
		GL_CHECK_ERROR("GLES1::MeshStorage::mesh_surface_update_vertex_region: buffer_update_data");

		// Restore
		glBindBuffer(GL_ARRAY_BUFFER, prev_array_buffer);
		GL_CHECK_ERROR("GLES1::MeshStorage::mesh_surface_update_vertex_region: glBindBuffer restore");
	} else {
		uint8_t *dst = s->vertex_buffer_fallback.ptrw();
		ERR_FAIL_NULL(dst);
		memcpy(dst + upload_offset, upload_ptr, upload_size);
	}

	mesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);
}

void MeshStorage::mesh_surface_update_attribute_region(RID p_mesh, int p_surface, int p_offset, const Vector<uint8_t> &p_data) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);
	ERR_FAIL_UNSIGNED_INDEX((uint32_t)p_surface, mesh->surface_count);
	ERR_FAIL_COND(p_data.is_empty());

	Mesh::Surface *s = mesh->surfaces[p_surface];
	uint64_t data_size = p_data.size();
	const uint8_t *r = p_data.ptr();
	ERR_FAIL_NULL(r);

	if (p_offset + data_size <= (uint64_t)s->original_attribute_data.size()) {
		memcpy(s->original_attribute_data.ptrw() + p_offset, r, data_size);
	}

	Vector<uint8_t> cl_attrib_scratch;
	uint64_t upload_offset = p_offset;
	uint64_t upload_size = data_size;
	const uint8_t *upload_ptr = r;
	RS::SurfaceData sd;

	const bool needs_decompression = (s->vertex_count > 0 &&
		(s->original_attribute_data.size() != (int64_t)s->attribute_buffer_size ||
			(s->original_format & RS::ARRAY_FLAG_COMPRESS_ATTRIBUTES) != 0)
	);

	if (needs_decompression && p_offset + data_size <= (uint64_t)s->original_attribute_data.size()) {
		sd.format = s->original_format;
		sd.attribute_data = s->original_attribute_data;
		sd.vertex_count = s->vertex_count;
		sd.uv_scale = s->uv_scale;

		_decompress_attribute_buffer_3d(sd, s->vertex_count);

		upload_offset = 0;
		upload_size = sd.attribute_data.size();
		upload_ptr = sd.attribute_data.ptr();
	}

	ERR_FAIL_COND(upload_offset + upload_size > s->attribute_buffer_size);

	// Convert the data to Fixed when in a CL context
	if (
		GLES1_CONFIG->is_common_lite &&
		!GLES1_CONFIG->is_desktop_gl &&
		upload_offset == 0 &&
		upload_size == s->attribute_buffer_size &&
		upload_ptr != nullptr
	) {
		cl_attrib_scratch.resize(upload_size);
		memcpy(cl_attrib_scratch.ptrw(), upload_ptr, upload_size);
		_convert_attribute_buffer_to_fixed(cl_attrib_scratch.ptrw(), s->vertex_count, s->format, upload_size);
		upload_ptr = cl_attrib_scratch.ptr();
	}

	_invalidate_surface_cpu_array_caches(s);

	if (GLES1_CONFIG->support_vbo && likely(s->attribute_buffer != 0)) {
		// Capture
		GLint prev_array_buffer = 0;
		if (GLES1_CONFIG->support_state_queries) {
			glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_array_buffer);
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_surface_update_attribute_region: glGetIntegerv");
		}

		glBindBuffer(GL_ARRAY_BUFFER, s->attribute_buffer);
		GLES1::Utilities::get_singleton()->buffer_update_data(
			GL_ARRAY_BUFFER,
			s->attribute_buffer,
			upload_offset,
			upload_size,
			upload_ptr
		);
		GL_CHECK_ERROR("GLES1::MeshStorage::mesh_surface_update_attribute_region: buffer_update_data");

		// Restore
		glBindBuffer(GL_ARRAY_BUFFER, prev_array_buffer);
		GL_CHECK_ERROR("GLES1::MeshStorage::mesh_surface_update_attribute_region: glBindBuffer restore");
	} else {
		uint8_t *dst = s->attribute_buffer_fallback.ptrw();
		ERR_FAIL_NULL(dst);
		memcpy(dst + upload_offset, upload_ptr, upload_size);
	}

	mesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);
}

void MeshStorage::mesh_surface_update_skin_region(RID p_mesh, int p_surface, int p_offset, const Vector<uint8_t> &p_data) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);
	ERR_FAIL_UNSIGNED_INDEX((uint32_t)p_surface, mesh->surface_count);
	ERR_FAIL_COND(p_data.is_empty());

	Mesh::Surface *s = mesh->surfaces[p_surface];
	uint64_t data_size = p_data.size();
	ERR_FAIL_COND(p_offset + data_size > s->skin_buffer_size);
	const uint8_t *r = p_data.ptr();

	if (p_offset + data_size <= (uint64_t)s->skin_data_cache.size()) {
		memcpy(s->skin_data_cache.ptrw() + p_offset, r, data_size);
	}
	if (p_offset + data_size <= (uint64_t)s->original_skin_data.size()) {
		memcpy(s->original_skin_data.ptrw() + p_offset, r, data_size);
	}

	if (GLES1_CONFIG->support_vbo && likely(s->skin_buffer != 0)) {
		// Capture
		GLint prev_buffer = 0;
		if (GLES1_CONFIG->support_state_queries) {
			glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_buffer);
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_surface_update_skin_region: glGetIntegerv");
		}

		glBindBuffer(GL_ARRAY_BUFFER, s->skin_buffer);
		GLES1::Utilities::get_singleton()->buffer_update_data(
			GL_ARRAY_BUFFER,
			s->skin_buffer,
			p_offset,
			data_size,
			r
		);
		GL_CHECK_ERROR("GLES1::MeshStorage::mesh_surface_update_skin_region: buffer_update_data");

		// Restore state
		glBindBuffer(GL_ARRAY_BUFFER, prev_buffer);
		GL_CHECK_ERROR("GLES1::MeshStorage::mesh_surface_update_skin_region: glBindBuffer restore");
	} else {
		uint8_t *dst = s->skin_buffer_fallback.ptrw();
		ERR_FAIL_NULL(dst);
		memcpy(dst + p_offset, r, data_size);
	}
}

void MeshStorage::mesh_surface_set_material(RID p_mesh, int p_surface, RID p_material) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);
	ERR_FAIL_UNSIGNED_INDEX((uint32_t)p_surface, mesh->surface_count);

	mesh->surfaces[p_surface]->material = p_material;
	mesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MATERIAL);
	mesh->material_cache.clear();
}

RID MeshStorage::mesh_surface_get_material(RID p_mesh, int p_surface) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, RID());
	ERR_FAIL_UNSIGNED_INDEX_V((uint32_t)p_surface, mesh->surface_count, RID());

	return mesh->surfaces[p_surface]->material;
}

RS::SurfaceData MeshStorage::mesh_get_surface(RID p_mesh, int p_surface) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, RS::SurfaceData());
	ERR_FAIL_UNSIGNED_INDEX_V((uint32_t)p_surface, mesh->surface_count, RS::SurfaceData());

	Mesh::Surface &s = *mesh->surfaces[p_surface];

	RS::SurfaceData sd;
	sd.format = s.original_format;
	sd.vertex_data = s.original_vertex_data;
	sd.attribute_data = s.original_attribute_data;

	if (!s.original_skin_data.is_empty()) {
		sd.skin_data = s.original_skin_data;
	} else if (!s.skin_data_cache.is_empty()) {
		sd.skin_data = s.skin_data_cache;
	} else if (s.skin_buffer != 0) {
		sd.skin_data = GLES1::Utilities::get_singleton()->buffer_get_data(GL_ARRAY_BUFFER, s.skin_buffer, s.skin_buffer_size);
	} else {
		sd.skin_data = s.skin_buffer_fallback;
	}

	// Return original vertex count and index data if the surface was partitioned.
	sd.vertex_count = (s.original_vertex_count > 0) ? s.original_vertex_count : s.vertex_count;
	sd.index_count = s.index_count;
	sd.primitive = s.primitive;

	if (sd.index_count) {
		if (!s.original_index_data.is_empty()) {
			sd.index_data = s.original_index_data;
		} else if (s.index_buffer != 0) {
			sd.index_data = GLES1::Utilities::get_singleton()->buffer_get_data(GL_ELEMENT_ARRAY_BUFFER, s.index_buffer, s.index_buffer_size);
		} else {
			sd.index_data = s.index_buffer_fallback;
		}
	}

	sd.aabb = s.aabb;
	for (uint32_t i = 0; i < s.lod_count; i++) {
		RS::SurfaceData::LOD lod;
		lod.edge_length = s.lods[i].edge_length;
		if (s.lods[i].index_buffer != 0) {
			lod.index_data = GLES1::Utilities::get_singleton()->buffer_get_data(GL_ELEMENT_ARRAY_BUFFER, s.lods[i].index_buffer, s.lods[i].index_buffer_size);
		} else {
			lod.index_data = s.lods[i].index_buffer_fallback;
		}
		sd.lods.push_back(lod);
	}

	sd.bone_aabbs = s.bone_aabbs;
	sd.mesh_to_skeleton_xform = s.mesh_to_skeleton_xform;
	sd.blend_shape_data = s.original_blend_shape_data;
	sd.uv_scale = s.uv_scale;

	return sd;
}

Array MeshStorage::mesh_surface_get_arrays(RID p_mesh, int p_surface) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, Array());
	ERR_FAIL_UNSIGNED_INDEX_V((uint32_t)p_surface, mesh->surface_count, Array());

	Mesh::Surface *s = mesh->surfaces[p_surface];

	Array arrays;
	arrays.resize(RS::ARRAY_MAX);

	if (s->vertex_count == 0) {
		return arrays;
	}

	if (!s->vertex_cache.is_empty()) {
		arrays[RS::ARRAY_VERTEX] = s->vertex_cache;
		if (!s->normal_cache.is_empty()) {
			arrays[RS::ARRAY_NORMAL] = s->normal_cache;
		}
		if (!s->tangent_cache.is_empty()) {
			arrays[RS::ARRAY_TANGENT] = s->tangent_cache;
		}
		if (!s->color_cache.is_empty()) {
			arrays[RS::ARRAY_COLOR] = s->color_cache;
		}
		if (!s->uv_cache.is_empty()) {
			arrays[RS::ARRAY_TEX_UV] = s->uv_cache;
		}
		if (!s->uv2_cache.is_empty()) {
			arrays[RS::ARRAY_TEX_UV2] = s->uv2_cache;
		}
		if (!s->index_cache.is_empty()) {
			arrays[RS::ARRAY_INDEX] = s->index_cache;
		}
		return arrays;
	}

	Mesh::Surface::Version v;
	const_cast<MeshStorage *>(this)->_mesh_surface_generate_version_for_input_mask(v, s, 0xFFFFFFFF);

	Vector<uint8_t> v_buf;
	if (s->vertex_buffer != 0) {
		v_buf = GLES1::Utilities::get_singleton()->buffer_get_data(GL_ARRAY_BUFFER, s->vertex_buffer, s->vertex_buffer_size);
	} else {
		v_buf = s->vertex_buffer_fallback;
	}

	Vector<uint8_t> a_buf;
	if (s->attribute_buffer != 0) {
		a_buf = GLES1::Utilities::get_singleton()->buffer_get_data(GL_ARRAY_BUFFER, s->attribute_buffer, s->attribute_buffer_size);
	} else {
		a_buf = s->attribute_buffer_fallback;
	}

	Vector<uint8_t> i_buf;
	if (s->index_count > 0) {
		if (s->index_buffer != 0) {
			i_buf = GLES1::Utilities::get_singleton()->buffer_get_data(GL_ELEMENT_ARRAY_BUFFER, s->index_buffer, s->index_buffer_size);
		} else {
			i_buf = s->index_buffer_fallback;
		}
	}

	const uint8_t *v_data = v_buf.is_empty() ? nullptr : v_buf.ptr();
	const uint8_t *a_data = a_buf.is_empty() ? nullptr : a_buf.ptr();

	constexpr float INV_FIXED16 = 1.0f / 65536.0f;

	// Vertex
	if (v.attribs[RS::ARRAY_VERTEX].enabled && v_data) {
		PackedVector3Array vertices;
		vertices.resize(s->vertex_count);
		Vector3 *dst = vertices.ptrw();
		const int stride = v.attribs[RS::ARRAY_VERTEX].stride;
		const int offset = v.attribs[RS::ARRAY_VERTEX].offset;
		const bool is_2d = (s->format & RS::ARRAY_FLAG_USE_2D_VERTICES) != 0;
		const bool is_fixed = (v.attribs[RS::ARRAY_VERTEX].type == GL_FIXED);

		for (uint32_t i = 0; i < s->vertex_count; i++) {
			const uint8_t *src = v_data + i * stride + offset;
			if (is_fixed) {
				const float x0 = unaligned_read<GLES1::GLfixed_t>(src + 0) * INV_FIXED16;
				const float x1 = unaligned_read<GLES1::GLfixed_t>(src + 4) * INV_FIXED16;
				if (is_2d) {
					dst[i] = Vector3(x0, x1, 0.0f);
				} else {
					const float x2 = unaligned_read<GLES1::GLfixed_t>(src + 8) * INV_FIXED16;
					dst[i] = Vector3(x0, x1, x2);
				}
			} else {
				const float f0 = unaligned_read<float>(src + 0);
				const float f1 = unaligned_read<float>(src + 4);
				if (is_2d) {
					dst[i] = Vector3(f0, f1, 0.0f);
				} else {
					const float f2 = unaligned_read<float>(src + 8);
					dst[i] = Vector3(f0, f1, f2);
				}
			}
		}
		s->vertex_cache = vertices;
		arrays[RS::ARRAY_VERTEX] = vertices;
	}

	// Normal
	if (v.attribs[RS::ARRAY_NORMAL].enabled && v_data) {
		PackedVector3Array normals;
		normals.resize(s->vertex_count);
		Vector3 *dst = normals.ptrw();
		const int stride = v.attribs[RS::ARRAY_NORMAL].stride;
		const int offset = v.attribs[RS::ARRAY_NORMAL].offset;
		const bool is_fixed = (v.attribs[RS::ARRAY_NORMAL].type == GL_FIXED);
		const uint32_t elem_bytes = is_fixed ? (sizeof(GLES1::GLfixed_t) * 3) : (sizeof(float) * 3);

		for (uint32_t i = 0; i < s->vertex_count; i++) {
			const uint32_t read_offset = i * stride + offset;

			if ((read_offset + elem_bytes) > (uint32_t)(v_buf.size())) {
				dst[i] = Vector3(0.0f, 1.0f, 0.0f);
				continue;
			}

			const uint8_t *src = v_data + read_offset;
			if (is_fixed) {
				dst[i] = Vector3(
					unaligned_read<GLES1::GLfixed_t>(src + 0) * INV_FIXED16,
					unaligned_read<GLES1::GLfixed_t>(src + 4) * INV_FIXED16,
					unaligned_read<GLES1::GLfixed_t>(src + 8) * INV_FIXED16
				);
			} else {
				dst[i] = Vector3(
					unaligned_read<float>(src + 0),
					unaligned_read<float>(src + 4),
					unaligned_read<float>(src + 8)
				);
			}
		}
		s->normal_cache = normals;
		arrays[RS::ARRAY_NORMAL] = normals;
	}

	// Tangent
	if (v.attribs[RS::ARRAY_TANGENT].enabled && v_data) {
		PackedFloat32Array tangents;
		tangents.resize(s->vertex_count * 4);
		float *dst = tangents.ptrw();
		const int stride = v.attribs[RS::ARRAY_TANGENT].stride;
		const int offset = v.attribs[RS::ARRAY_TANGENT].offset;
		const bool is_fixed = (v.attribs[RS::ARRAY_TANGENT].type == GL_FIXED);
		const uint32_t elem_bytes = is_fixed ? (sizeof(GLES1::GLfixed_t) * 4) : (sizeof(float) * 4);

		for (uint32_t i = 0; i < s->vertex_count; i++) {
			const uint32_t read_offset = i * stride + offset;

			if ((read_offset + elem_bytes) > (uint32_t)(v_buf.size())) {
				dst[i * 4 + 0] = 1.0f;
				dst[i * 4 + 1] = 0.0f;
				dst[i * 4 + 2] = 0.0f;
				dst[i * 4 + 3] = 1.0f;
				continue;
			}

			const uint8_t *src = v_data + read_offset;
			if (is_fixed) {
				dst[i * 4 + 0] = unaligned_read<GLES1::GLfixed_t>(src + 0) * INV_FIXED16;
				dst[i * 4 + 1] = unaligned_read<GLES1::GLfixed_t>(src + 4) * INV_FIXED16;
				dst[i * 4 + 2] = unaligned_read<GLES1::GLfixed_t>(src + 8) * INV_FIXED16;
				dst[i * 4 + 3] = unaligned_read<GLES1::GLfixed_t>(src + 12) * INV_FIXED16;
			} else {
				dst[i * 4 + 0] = unaligned_read<float>(src + 0);
				dst[i * 4 + 1] = unaligned_read<float>(src + 4);
				dst[i * 4 + 2] = unaligned_read<float>(src + 8);
				dst[i * 4 + 3] = unaligned_read<float>(src + 12);
			}
		}
		s->tangent_cache = tangents;
		arrays[RS::ARRAY_TANGENT] = tangents;
	}

	// Color
	if (v.attribs[RS::ARRAY_COLOR].enabled && a_data) {
		PackedColorArray colors;
		colors.resize(s->vertex_count);
		Color *dst = colors.ptrw();
		const int stride = v.attribs[RS::ARRAY_COLOR].stride;
		const int offset = v.attribs[RS::ARRAY_COLOR].offset;
		const GLenum color_type = v.attribs[RS::ARRAY_COLOR].type;

		for (uint32_t i = 0; i < s->vertex_count; i++) {
			const uint8_t *src = a_data + i * stride + offset;
			if (color_type == GL_FLOAT) {
				dst[i] = Color(
					unaligned_read<float>(src + 0),
					unaligned_read<float>(src + 4),
					unaligned_read<float>(src + 8),
					unaligned_read<float>(src + 12)
				);
			} else if (color_type == GL_FIXED) {
				dst[i] = Color(
					unaligned_read<GLES1::GLfixed_t>(src + 0) * INV_FIXED16,
					unaligned_read<GLES1::GLfixed_t>(src + 4) * INV_FIXED16,
					unaligned_read<GLES1::GLfixed_t>(src + 8) * INV_FIXED16,
					unaligned_read<GLES1::GLfixed_t>(src + 12) * INV_FIXED16
				);
			} else {
				dst[i] = Color(src[0] / 255.0f, src[1] / 255.0f, src[2] / 255.0f, src[3] / 255.0f);
			}
		}
		s->color_cache = colors;
		arrays[RS::ARRAY_COLOR] = colors;
	}

	// tex_uv
	if (v.attribs[RS::ARRAY_TEX_UV].enabled && a_data) {
		PackedVector2Array uvs;
		uvs.resize(s->vertex_count);
		Vector2 *dst = uvs.ptrw();
		const int stride = v.attribs[RS::ARRAY_TEX_UV].stride;
		const int offset = v.attribs[RS::ARRAY_TEX_UV].offset;
		const bool is_fixed = (v.attribs[RS::ARRAY_TEX_UV].type == GL_FIXED);

		for (uint32_t i = 0; i < s->vertex_count; i++) {
			const uint8_t *src = a_data + i * stride + offset;
			if (is_fixed) {
				dst[i] = Vector2(
					unaligned_read<GLES1::GLfixed_t>(src + 0) * INV_FIXED16,
					unaligned_read<GLES1::GLfixed_t>(src + 4) * INV_FIXED16
				);
			} else {
				dst[i] = Vector2(
					unaligned_read<float>(src + 0),
					unaligned_read<float>(src + 4)
				);
			}
		}
		s->uv_cache = uvs;
		arrays[RS::ARRAY_TEX_UV] = uvs;
	}

	// tex_uv2
	if (v.attribs[RS::ARRAY_TEX_UV2].enabled && a_data) {
		PackedVector2Array uvs2;
		uvs2.resize(s->vertex_count);
		Vector2 *dst = uvs2.ptrw();
		const int stride = v.attribs[RS::ARRAY_TEX_UV2].stride;
		const int offset = v.attribs[RS::ARRAY_TEX_UV2].offset;
		const bool is_fixed = (v.attribs[RS::ARRAY_TEX_UV2].type == GL_FIXED);

		for (uint32_t i = 0; i < s->vertex_count; i++) {
			const uint8_t *src = a_data + i * stride + offset;
			if (is_fixed) {
				dst[i] = Vector2(
					unaligned_read<GLES1::GLfixed_t>(src + 0) * INV_FIXED16,
					unaligned_read<GLES1::GLfixed_t>(src + 4) * INV_FIXED16
				);
			} else {
				dst[i] = Vector2(
					unaligned_read<float>(src + 0),
					unaligned_read<float>(src + 4)
				);
			}
		}
		s->uv2_cache = uvs2;
		arrays[RS::ARRAY_TEX_UV2] = uvs2;
	}

	// Index
	if (s->index_count > 0 && !i_buf.is_empty()) {
		PackedInt32Array indices;
		indices.resize(s->index_count);
		int32_t *dst = indices.ptrw();
		const uint8_t *i_data = i_buf.ptr();

		const bool use_16 = (s->index_type == GL_UNSIGNED_SHORT);
		if (s->draw_ranges.size() > 1) {
			// Reconstruct global vertex indices from 0-based per-range indices.
			for (uint32_t r = 0; r < s->draw_ranges.size(); r++) {
				const Mesh::Surface::DrawRange &range = s->draw_ranges[r];
				const uint32_t end_i = MIN(range.index_offset + range.index_count, s->index_count);
				for (uint32_t i = range.index_offset; i < end_i; i++) {
					const uint32_t local_idx = use_16
							? static_cast<uint32_t>(unaligned_read<uint16_t>(i_data + i * sizeof(uint16_t)))
							: unaligned_read<uint32_t>(i_data + i * sizeof(uint32_t));
					dst[i] = static_cast<int32_t>(local_idx + range.vertex_offset);
				}
			}
		} else {
			for (uint32_t i = 0; i < s->index_count; i++) {
				if (use_16) {
					dst[i] = static_cast<int32_t>(unaligned_read<uint16_t>(i_data + i * sizeof(uint16_t)));
				} else {
					dst[i] = static_cast<int32_t>(unaligned_read<uint32_t>(i_data + i * sizeof(uint32_t)));
				}
			}
		}
		s->index_cache = indices;
		arrays[RS::ARRAY_INDEX] = indices;
	}

	return arrays;
}

void MeshStorage::mesh_surface_bind_arrays_gles1(void *p_surface, uint64_t p_input_mask, uint32_t p_vertex_offset) {
	Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(p_surface);
	ERR_FAIL_NULL(s);

	const uint64_t effective_mask = p_input_mask & ((1ULL << RS::ARRAY_INDEX) - 1ULL);

	s->version_lock.lock();

	Mesh::Surface::Version *version = nullptr;
	if (const uint32_t *found_idx = s->version_index_map.find(effective_mask)) {
		version = &s->versions[*found_idx];
	} else {
		// Generate the version if it doesn't exist yet for this input mask
		// or we haven't cached it.
		uint32_t v_idx = s->version_count;
		s->version_count++;
		s->versions = (Mesh::Surface::Version *)memrealloc(s->versions, sizeof(Mesh::Surface::Version) * s->version_count);
		if (unlikely(!s->versions)) {
			s->version_lock.unlock();
			ERR_FAIL_NULL(s->versions);
		}

		::new (&s->versions[v_idx]) Mesh::Surface::Version();
		_mesh_surface_generate_version_for_input_mask(s->versions[v_idx], s, effective_mask);
		s->version_index_map.insert(effective_mask, v_idx);
		version = &s->versions[v_idx];
	}

	s->version_lock.unlock();

	bool support_vbo = GLES1_CONFIG->support_vbo;

	// Vertex data (positions, normals)
	bool use_vbo_vertex = support_vbo && s->vertex_buffer != 0;
	if (use_vbo_vertex) {
		glBindBuffer(GL_ARRAY_BUFFER, s->vertex_buffer);
		GL_CHECK_ERROR("GLES1::MeshStorage::mesh_surface_bind_arrays_gles1: glBindBuffer vertex");
	} else if (support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
	}

	// If VBOs are not supported or the buffer failed to generate, we fall back to client memory
	const uint8_t *base_ptr_vertex = use_vbo_vertex ? nullptr : s->vertex_buffer_fallback.ptr();

	// Macro helper to make things more readable
#define GL_OFFSET_PTR_VERTEX(offset, stride) (use_vbo_vertex ? (const void *)(size_t)((offset) + (static_cast<size_t>(p_vertex_offset) * static_cast<size_t>(stride))) : (const void *)(base_ptr_vertex + (offset) + (static_cast<size_t>(p_vertex_offset) * static_cast<size_t>(stride))))
#define GL_OFFSET_PTR_ATTRIB(offset, stride) (use_vbo_attrib ? (const void *)(size_t)((offset) + (static_cast<size_t>(p_vertex_offset) * static_cast<size_t>(stride))) : (const void *)(base_ptr_attrib + (offset) + (static_cast<size_t>(p_vertex_offset) * static_cast<size_t>(stride))))

	// Vertex
	if (version->attribs[RS::ARRAY_VERTEX].enabled && (use_vbo_vertex || base_ptr_vertex)) {
		glEnableClientState(GL_VERTEX_ARRAY);
		glVertexPointer(
			version->attribs[RS::ARRAY_VERTEX].size,
			version->attribs[RS::ARRAY_VERTEX].type,
			version->attribs[RS::ARRAY_VERTEX].stride,
			GL_OFFSET_PTR_VERTEX(version->attribs[RS::ARRAY_VERTEX].offset, version->attribs[RS::ARRAY_VERTEX].stride)
		);
	} else {
		glDisableClientState(GL_VERTEX_ARRAY);
	}

	// Normal
	if (version->attribs[RS::ARRAY_NORMAL].enabled && (use_vbo_vertex || base_ptr_vertex)) {
		glEnableClientState(GL_NORMAL_ARRAY);
		glNormalPointer(
			version->attribs[RS::ARRAY_NORMAL].type,
			version->attribs[RS::ARRAY_NORMAL].stride,
			GL_OFFSET_PTR_VERTEX(version->attribs[RS::ARRAY_NORMAL].offset, version->attribs[RS::ARRAY_NORMAL].stride)
		);
	} else {
		glDisableClientState(GL_NORMAL_ARRAY);
		GLES1::Router::normal3(0.0f, 1.0f, 0.0f);
	}

	// --- Attribute buffer (colors, UVs) ---
	bool use_vbo_attrib = support_vbo && s->attribute_buffer != 0;
	if (use_vbo_attrib) {
		glBindBuffer(GL_ARRAY_BUFFER, s->attribute_buffer);
		GL_CHECK_ERROR("GLES1::MeshStorage::mesh_surface_bind_arrays_gles1: glBindBuffer attribute");
	} else if (support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
	}

	const uint8_t *base_ptr_attrib = use_vbo_attrib ? nullptr : s->attribute_buffer_fallback.ptr();

	// Color
	if (version->attribs[RS::ARRAY_COLOR].enabled && (use_vbo_attrib || base_ptr_attrib)) {
		glEnableClientState(GL_COLOR_ARRAY);
		glColorPointer(
			4,
			GL_UNSIGNED_BYTE,
			version->attribs[RS::ARRAY_COLOR].stride,
			GL_OFFSET_PTR_ATTRIB(version->attribs[RS::ARRAY_COLOR].offset, version->attribs[RS::ARRAY_COLOR].stride)
		);
	} else {
		glDisableClientState(GL_COLOR_ARRAY);
	}

	if (GLES1_CONFIG->max_texture_units > 1) {
		glClientActiveTexture(GL_TEXTURE0);
	}

	// tex_uv
	if (version->attribs[RS::ARRAY_TEX_UV].enabled && (use_vbo_attrib || base_ptr_attrib)) {
		glEnableClientState(GL_TEXTURE_COORD_ARRAY);
		glTexCoordPointer(
			version->attribs[RS::ARRAY_TEX_UV].size,
			version->attribs[RS::ARRAY_TEX_UV].type,
			version->attribs[RS::ARRAY_TEX_UV].stride,
			GL_OFFSET_PTR_ATTRIB(version->attribs[RS::ARRAY_TEX_UV].offset, version->attribs[RS::ARRAY_TEX_UV].stride)
		);
	} else {
		glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		GLES1::Router::multi_tex_coord4(GL_TEXTURE0, 0.0f, 0.0f, 0.0f, 1.0f);
	}

	// tex_uv2
	if (GLES1_CONFIG->max_texture_units > 1) {
		glClientActiveTexture(GL_TEXTURE1);

		// Bind tex_uv2 on GL_TEXTURE1 when enabled, otherwise fallback to tangent stream
		if (version->attribs[RS::ARRAY_TEX_UV2].enabled && (use_vbo_attrib || base_ptr_attrib)) {
			glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			glTexCoordPointer(
				version->attribs[RS::ARRAY_TEX_UV2].size,
				version->attribs[RS::ARRAY_TEX_UV2].type,
				version->attribs[RS::ARRAY_TEX_UV2].stride,
				GL_OFFSET_PTR_ATTRIB(version->attribs[RS::ARRAY_TEX_UV2].offset, version->attribs[RS::ARRAY_TEX_UV2].stride)
			);
		} else if (version->attribs[RS::ARRAY_TEX_UV].enabled && (use_vbo_attrib || base_ptr_attrib)) {
			// Restore the attribute buffer binding before evaluating the uv pointer
			if (use_vbo_attrib) {
				glBindBuffer(GL_ARRAY_BUFFER, s->attribute_buffer);
			} else if (support_vbo) {
				glBindBuffer(GL_ARRAY_BUFFER, 0);
			}

			glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			glTexCoordPointer(
				version->attribs[RS::ARRAY_TEX_UV].size,
				version->attribs[RS::ARRAY_TEX_UV].type,
				version->attribs[RS::ARRAY_TEX_UV].stride,
				GL_OFFSET_PTR_ATTRIB(version->attribs[RS::ARRAY_TEX_UV].offset, version->attribs[RS::ARRAY_TEX_UV].stride)
			);
		} else {
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			GLES1::Router::multi_tex_coord4(GL_TEXTURE1, 0.0f, 0.0f, 0.0f, 1.0f);
		}

		if (GLES1_CONFIG->max_texture_units > 2) {
			// Use TU2 for uv and UV2
			glClientActiveTexture(GL_TEXTURE2);

			if (
				version->attribs[RS::ARRAY_TEX_UV2].enabled &&
				version->attribs[RS::ARRAY_TEX_UV].enabled && (use_vbo_attrib || base_ptr_attrib)
			) {
				if (use_vbo_attrib) {
					glBindBuffer(GL_ARRAY_BUFFER, s->attribute_buffer);
				} else if (support_vbo) {
					glBindBuffer(GL_ARRAY_BUFFER, 0);
				}

				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(
					version->attribs[RS::ARRAY_TEX_UV].size,
					version->attribs[RS::ARRAY_TEX_UV].type,
					version->attribs[RS::ARRAY_TEX_UV].stride,
					GL_OFFSET_PTR_ATTRIB(version->attribs[RS::ARRAY_TEX_UV].offset, version->attribs[RS::ARRAY_TEX_UV].stride)
				);
			} else {
				glDisableClientState(GL_TEXTURE_COORD_ARRAY);
				GLES1::Router::multi_tex_coord4(GL_TEXTURE2, 0.0f, 0.0f, 0.0f, 1.0f);
			}
		}

		// Reset active client texture state for subsequent operations
		glClientActiveTexture(GL_TEXTURE0);
	}

#undef GL_OFFSET_PTR_ATTRIB
#undef GL_OFFSET_PTR_VERTEX

	GL_CHECK_ERROR("GLES1::MeshStorage::mesh_surface_bind_arrays_gles1: pointers bound");
}

void MeshStorage::mesh_instance_surface_bind_arrays_gles1(RID p_mesh_instance, uint32_t p_surface_index, uint64_t p_input_mask) {
	MeshInstance *mi = mesh_instance_owner.get_or_null(p_mesh_instance);
	ERR_FAIL_NULL(mi);
	ERR_FAIL_NULL(mi->mesh);
	ERR_FAIL_UNSIGNED_INDEX(p_surface_index, mi->surfaces.size());
	ERR_FAIL_UNSIGNED_INDEX(p_surface_index, mi->mesh->surface_count);

	MeshInstance::Surface &mis = mi->surfaces[p_surface_index];
	Mesh::Surface *s = mi->mesh->surfaces[p_surface_index];

	// If this specific surface has no instance deformation buffer, fallback to base surface
	if (mis.vertex_buffer == 0 && mis.vertex_buffer_fallback.is_empty()) {
		mesh_surface_bind_arrays_gles1(s, p_input_mask);
		return;
	}

	GLuint vertex_array_gl = 0;
	Mesh::Surface::Version *version = mesh_instance_surface_get_vertex_arrays_and_format(p_mesh_instance, p_surface_index, p_input_mask, vertex_array_gl);
	ERR_FAIL_NULL(version);

	bool support_vbo = GLES1_CONFIG->support_vbo;

	// Vertex data (positions, normals, tangents from MeshInstance::Surface)
	bool use_vbo_vertex = support_vbo && mis.vertex_buffer != 0;
	if (use_vbo_vertex) {
		glBindBuffer(GL_ARRAY_BUFFER, mis.vertex_buffer);
		GL_CHECK_ERROR("GLES1::MeshStorage::mesh_instance_surface_bind_arrays_gles1: glBindBuffer vertex");
	} else if (support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
	}

	const uint8_t *base_ptr_vertex = use_vbo_vertex ? nullptr : mis.vertex_buffer_fallback.ptr();

#define GL_OFFSET_PTR_VERTEX(offset) (use_vbo_vertex ? (const void *)(size_t)(offset) : (const void *)(base_ptr_vertex + (offset)))
#define GL_OFFSET_PTR_ATTRIB(offset) (use_vbo_attrib ? (const void *)(size_t)(offset) : (const void *)(base_ptr_attrib + (offset)))

	// Vertex
	if (version->attribs[RS::ARRAY_VERTEX].enabled && (use_vbo_vertex || base_ptr_vertex)) {
		glEnableClientState(GL_VERTEX_ARRAY);
		glVertexPointer(
			version->attribs[RS::ARRAY_VERTEX].size,
			version->attribs[RS::ARRAY_VERTEX].type,
			version->attribs[RS::ARRAY_VERTEX].stride,
			GL_OFFSET_PTR_VERTEX(version->attribs[RS::ARRAY_VERTEX].offset)
		);
	} else {
		glDisableClientState(GL_VERTEX_ARRAY);
	}

	// Normal
	if (version->attribs[RS::ARRAY_NORMAL].enabled && (use_vbo_vertex || base_ptr_vertex)) {
		glEnableClientState(GL_NORMAL_ARRAY);
		glNormalPointer(
			version->attribs[RS::ARRAY_NORMAL].type,
			version->attribs[RS::ARRAY_NORMAL].stride,
			GL_OFFSET_PTR_VERTEX(version->attribs[RS::ARRAY_NORMAL].offset)
		);
	} else {
		glDisableClientState(GL_NORMAL_ARRAY);
		GLES1::Router::normal3(0.0f, 1.0f, 0.0f);
	}

	// --- Attribute buffer (colors, UVs from base Mesh::Surface) ---
	bool use_vbo_attrib = support_vbo && s->attribute_buffer != 0;
	if (use_vbo_attrib) {
		glBindBuffer(GL_ARRAY_BUFFER, s->attribute_buffer);
		GL_CHECK_ERROR("GLES1::MeshStorage::mesh_instance_surface_bind_arrays_gles1: glBindBuffer attribute");
	} else if (support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
	}

	const uint8_t *base_ptr_attrib = use_vbo_attrib ? nullptr : s->attribute_buffer_fallback.ptr();

	// Color
	if (version->attribs[RS::ARRAY_COLOR].enabled && (use_vbo_attrib || base_ptr_attrib)) {
		glEnableClientState(GL_COLOR_ARRAY);
		glColorPointer(
			4,
			GL_UNSIGNED_BYTE,
			version->attribs[RS::ARRAY_COLOR].stride,
			GL_OFFSET_PTR_ATTRIB(version->attribs[RS::ARRAY_COLOR].offset)
		);
	} else {
		glDisableClientState(GL_COLOR_ARRAY);
	}

	if (GLES1_CONFIG->max_texture_units > 1) {
		glClientActiveTexture(GL_TEXTURE0);
	}

	// tex_uv
	if (version->attribs[RS::ARRAY_TEX_UV].enabled && (use_vbo_attrib || base_ptr_attrib)) {
		glEnableClientState(GL_TEXTURE_COORD_ARRAY);
		glTexCoordPointer(
			version->attribs[RS::ARRAY_TEX_UV].size,
			version->attribs[RS::ARRAY_TEX_UV].type,
			version->attribs[RS::ARRAY_TEX_UV].stride,
			GL_OFFSET_PTR_ATTRIB(version->attribs[RS::ARRAY_TEX_UV].offset)
		);
	} else {
		glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		GLES1::Router::multi_tex_coord4(GL_TEXTURE0, 0.0f, 0.0f, 0.0f, 1.0f);
	}

	// tex_uv2 & tangent
	if (GLES1_CONFIG->max_texture_units > 1) {
		glClientActiveTexture(GL_TEXTURE1);

		if (version->attribs[RS::ARRAY_TEX_UV2].enabled && (use_vbo_attrib || base_ptr_attrib)) {
			glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			glTexCoordPointer(
				version->attribs[RS::ARRAY_TEX_UV2].size,
				version->attribs[RS::ARRAY_TEX_UV2].type,
				version->attribs[RS::ARRAY_TEX_UV2].stride,
				GL_OFFSET_PTR_ATTRIB(version->attribs[RS::ARRAY_TEX_UV2].offset)
			);
		} else if (version->attribs[RS::ARRAY_TEX_UV].enabled && (use_vbo_attrib || base_ptr_attrib)) {
			if (use_vbo_attrib) {
				glBindBuffer(GL_ARRAY_BUFFER, s->attribute_buffer);
			} else if (support_vbo) {
				glBindBuffer(GL_ARRAY_BUFFER, 0);
			}

			glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			glTexCoordPointer(
				version->attribs[RS::ARRAY_TEX_UV].size,
				version->attribs[RS::ARRAY_TEX_UV].type,
				version->attribs[RS::ARRAY_TEX_UV].stride,
				GL_OFFSET_PTR_ATTRIB(version->attribs[RS::ARRAY_TEX_UV].offset)
			);
		} else {
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			GLES1::Router::multi_tex_coord4(GL_TEXTURE1, 0.0f, 0.0f, 0.0f, 1.0f);
		}

		if (GLES1_CONFIG->max_texture_units > 2) {
			glClientActiveTexture(GL_TEXTURE2);

			if (
				version->attribs[RS::ARRAY_TEX_UV2].enabled &&
				version->attribs[RS::ARRAY_TEX_UV].enabled && (use_vbo_attrib || base_ptr_attrib)
			) {
				if (use_vbo_attrib) {
					glBindBuffer(GL_ARRAY_BUFFER, s->attribute_buffer);
				} else if (support_vbo) {
					glBindBuffer(GL_ARRAY_BUFFER, 0);
				}

				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(
					version->attribs[RS::ARRAY_TEX_UV].size,
					version->attribs[RS::ARRAY_TEX_UV].type,
					version->attribs[RS::ARRAY_TEX_UV].stride,
					GL_OFFSET_PTR_ATTRIB(version->attribs[RS::ARRAY_TEX_UV].offset)
				);
			} else {
				glDisableClientState(GL_TEXTURE_COORD_ARRAY);
				GLES1::Router::multi_tex_coord4(GL_TEXTURE2, 0.0f, 0.0f, 0.0f, 1.0f);
			}
		}

		glClientActiveTexture(GL_TEXTURE0);
	}

#undef GL_OFFSET_PTR_ATTRIB
#undef GL_OFFSET_PTR_VERTEX

	GL_CHECK_ERROR("GLES1::MeshStorage::mesh_instance_surface_bind_arrays_gles1: pointers bound");
}

void MeshStorage::mesh_surface_unbind_arrays_gles1(void *p_surface) {
	glDisableClientState(GL_VERTEX_ARRAY);
	glDisableClientState(GL_NORMAL_ARRAY);
	glDisableClientState(GL_COLOR_ARRAY);

	if (GLES1_CONFIG->max_texture_units > 1) {
		if (GLES1_CONFIG->max_texture_units > 2) {
			glClientActiveTexture(GL_TEXTURE2);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}

		glClientActiveTexture(GL_TEXTURE1);
		glDisableClientState(GL_TEXTURE_COORD_ARRAY);

		glClientActiveTexture(GL_TEXTURE0);
	}
	glDisableClientState(GL_TEXTURE_COORD_ARRAY);

	if (GLES1_CONFIG->support_matrix_palette) {
		glDisableClientState(GL_MATRIX_INDEX_ARRAY_OES);
		glDisableClientState(GL_WEIGHT_ARRAY_OES);
	}

	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
	}
	GL_CHECK_ERROR("GLES1::MeshStorage::mesh_surface_unbind_arrays_gles1: pointers unbound");
}

int MeshStorage::mesh_get_surface_count(RID p_mesh) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, 0);
	return mesh->surface_count;
}

void MeshStorage::mesh_set_custom_aabb(RID p_mesh, const AABB &p_aabb) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);
	mesh->custom_aabb = p_aabb;

	mesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_AABB);
}

AABB MeshStorage::mesh_get_custom_aabb(RID p_mesh) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, AABB());
	return mesh->custom_aabb;
}

AABB MeshStorage::mesh_get_aabb(RID p_mesh, RID p_skeleton) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	if (!mesh) {
		return AABB();
	}

	if (mesh->custom_aabb != AABB()) {
		return mesh->custom_aabb;
	}

	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);

	if (!skeleton || skeleton->size == 0 || mesh->skeleton_aabb_version == skeleton->version) {
		return mesh->aabb;
	}

	// Calculate AABB based on Skeleton

	AABB aabb;

	for (uint32_t i = 0; i < mesh->surface_count; i++) {
		AABB laabb;
		const Mesh::Surface &surface = *mesh->surfaces[i];
		if ((surface.format & RS::ARRAY_FORMAT_BONES) && surface.bone_aabbs.size()) {
			int bs = surface.bone_aabbs.size();
			const AABB *skbones = surface.bone_aabbs.ptr();

			int sbs = skeleton->size;
			ERR_CONTINUE(bs > sbs);
			const float *baseptr = skeleton->data.ptr();

			bool found_bone_aabb = false;

			if (skeleton->use_2d) {
				for (int j = 0; j < bs; j++) {
					if (skbones[j].size == Vector3(-1, -1, -1)) {
						continue; //bone is unused
					}

					const float *dataptr = baseptr + j * 8;

					if (!dataptr) {
						continue;
					}

					Transform3D mtx;

					mtx.basis.rows[0][0] = dataptr[0];
					mtx.basis.rows[0][1] = dataptr[1];
					mtx.origin.x = dataptr[3];

					mtx.basis.rows[1][0] = dataptr[4];
					mtx.basis.rows[1][1] = dataptr[5];
					mtx.origin.y = dataptr[7];

					// Transform bounds to skeleton's space before applying animation data.
					AABB baabb = surface.mesh_to_skeleton_xform.xform(skbones[j]);
					baabb = mtx.xform(baabb);

					if (!found_bone_aabb) {
						laabb = baabb;
						found_bone_aabb = true;
					} else {
						laabb.merge_with(baabb);
					}
				}
			} else {
				for (int j = 0; j < bs; j++) {
					if (skbones[j].size == Vector3(-1, -1, -1)) {
						continue; //bone is unused
					}

					const float *dataptr = baseptr + j * 12;

					if (!dataptr) {
						continue;
					}

					Transform3D mtx;

					mtx.basis.rows[0][0] = dataptr[0];
					mtx.basis.rows[0][1] = dataptr[1];
					mtx.basis.rows[0][2] = dataptr[2];
					mtx.origin.x = dataptr[3];
					mtx.basis.rows[1][0] = dataptr[4];
					mtx.basis.rows[1][1] = dataptr[5];
					mtx.basis.rows[1][2] = dataptr[6];
					mtx.origin.y = dataptr[7];
					mtx.basis.rows[2][0] = dataptr[8];
					mtx.basis.rows[2][1] = dataptr[9];
					mtx.basis.rows[2][2] = dataptr[10];
					mtx.origin.z = dataptr[11];

					// Transform bounds to skeleton's space before applying animation data.
					AABB baabb = surface.mesh_to_skeleton_xform.xform(skbones[j]);
					baabb = mtx.xform(baabb);

					if (!found_bone_aabb) {
						laabb = baabb;
						found_bone_aabb = true;
					} else {
						laabb.merge_with(baabb);
					}
				}
			}

			if (found_bone_aabb) {
				// Transform skeleton bounds back to mesh's space if any animated AABB applied.
				laabb = surface.mesh_to_skeleton_xform.affine_inverse().xform(laabb);
			}

			if (laabb.size == Vector3()) {
				laabb = surface.aabb;
			}
		} else {
			laabb = surface.aabb;
		}

		if (i == 0) {
			aabb = laabb;
		} else {
			aabb.merge_with(laabb);
		}
	}

	mesh->aabb = aabb;
	mesh->skeleton_aabb_version = skeleton->version;
	return aabb;
}

void MeshStorage::mesh_set_path(RID p_mesh, const String &p_path) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);

	mesh->path = p_path;
}

String MeshStorage::mesh_get_path(RID p_mesh) const {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL_V(mesh, String());

	return mesh->path;
}

void MeshStorage::mesh_set_shadow_mesh(RID p_mesh, RID p_shadow_mesh) {
	ERR_FAIL_COND_MSG(p_mesh == p_shadow_mesh, "Cannot set a mesh as its own shadow mesh.");
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);

	Mesh *shadow_mesh = mesh_owner.get_or_null(mesh->shadow_mesh);
	if (shadow_mesh) {
		shadow_mesh->shadow_owners.erase(mesh);
	}
	mesh->shadow_mesh = p_shadow_mesh;

	shadow_mesh = mesh_owner.get_or_null(mesh->shadow_mesh);

	if (shadow_mesh) {
		shadow_mesh->shadow_owners.insert(mesh);
	}

	mesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);
}

void MeshStorage::mesh_clear(RID p_mesh) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);

	for (MeshInstance *mi : mesh->instances) {
		_mesh_instance_clear(mi);
	}

	for (uint32_t i = 0; i < mesh->surface_count; i++) {
		Mesh::Surface *s = mesh->surfaces[i];

		if (s->vertex_buffer != 0) {
			GLES1::Utilities::get_singleton()->buffer_free_data(s->vertex_buffer);
			s->vertex_buffer = 0;
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_clear: buffer_free_data (vertex buffer)");
		}
		s->vertex_buffer_fallback.clear();

		if (s->attribute_buffer != 0) {
			GLES1::Utilities::get_singleton()->buffer_free_data(s->attribute_buffer);
			s->attribute_buffer = 0;
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_clear: buffer_free_data (attributes buffer)");
		}
		s->attribute_buffer_fallback.clear();

		if (s->skin_buffer != 0) {
			GLES1::Utilities::get_singleton()->buffer_free_data(s->skin_buffer);
			s->skin_buffer = 0;
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_clear: buffer_free_data (skin buffer)");
		}
		s->skin_buffer_fallback.clear();

		if (s->index_buffer != 0) {
			GLES1::Utilities::get_singleton()->buffer_free_data(s->index_buffer);
			s->index_buffer = 0;
			GL_CHECK_ERROR("GLES1::MeshStorage::mesh_clear: buffer_free_data (indices buffer)");
		}
		s->index_buffer_fallback.clear();

		if (s->wireframe) {
			if (s->wireframe->index_buffer != 0) {
				GLES1::Utilities::get_singleton()->buffer_free_data(s->wireframe->index_buffer);
				s->wireframe->index_buffer = 0;
				GL_CHECK_ERROR("GLES1::MeshStorage::mesh_clear: buffer_free_data (wireframe index buffer)");
			}
			s->wireframe->index_buffer_fallback.clear();
			memdelete(s->wireframe);
			s->wireframe = nullptr;
		}

		if (s->versions) {
			memfree(s->versions);
		}

		memdelete(s);
	}

	if (mesh->surfaces) {
		memfree(mesh->surfaces);
	}

	mesh->surfaces = nullptr;
	mesh->surface_count = 0;
	mesh->material_cache.clear();
	mesh->has_bone_weights = false;
	mesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);
}

void MeshStorage::_mesh_surface_generate_version_for_input_mask(Mesh::Surface::Version &v, Mesh::Surface *s, uint64_t p_input_mask, MeshInstance::Surface *mis) {
	if (s->format & RS::ARRAY_FLAG_USE_2D_VERTICES) {
		_mesh_surface_generate_version_for_input_mask_2d(v, s, p_input_mask, mis);
	} else {
		_mesh_surface_generate_version_for_input_mask_3d(v, s, p_input_mask, mis);
	}
}

void MeshStorage::_mesh_surface_generate_version_for_input_mask_2d(Mesh::Surface::Version &v, Mesh::Surface *s, uint64_t p_input_mask, MeshInstance::Surface *mis) {
	int attributes_stride = 0;
	int skin_stride = 0;
	int interleaved_offset = 0;

	for (int i = 0; i < RS::ARRAY_INDEX; i++) {
		v.attribs[i].enabled = false;
		v.attribs[i].integer = false; // GLES1 does not utilize integer attrib pointers
		if (!(s->format & (1ULL << i))) {
			continue;
		}

		if ((p_input_mask & (1ULL << i))) {
			v.attribs[i].enabled = true;
		}

		const GLenum coord_type = (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) ? GL_FIXED : GL_FLOAT;
		switch (i) {
			case RS::ARRAY_VERTEX: {
				v.attribs[i].offset = interleaved_offset;
				v.attribs[i].type = coord_type;
				v.attribs[i].normalized = GL_FALSE;
				v.attribs[i].size = 2;
				v.attribs[i].stride = s->uncompressed_stride;
				interleaved_offset += 2 * sizeof(float);
			} break;
			case RS::ARRAY_NORMAL: {
				v.attribs[i].offset = interleaved_offset;
				v.attribs[i].type = coord_type;
				v.attribs[i].normalized = GL_FALSE;
				v.attribs[i].size = 4;
				v.attribs[i].stride = s->uncompressed_stride;
				interleaved_offset += 4 * sizeof(float);
			} break;
			case RS::ARRAY_TANGENT: {
				v.attribs[i].enabled = false;
				v.attribs[i].integer = false;
			} break;
			case RS::ARRAY_COLOR: {
				v.attribs[i].offset = attributes_stride;
				v.attribs[i].size = 4;
				v.attribs[i].type = GL_UNSIGNED_BYTE;
				v.attribs[i].normalized = GL_TRUE;
				attributes_stride += 4;
			} break;
			case RS::ARRAY_TEX_UV:
			case RS::ARRAY_TEX_UV2: {
				v.attribs[i].offset = attributes_stride;
				v.attribs[i].size = 2;
				v.attribs[i].type = coord_type;
				v.attribs[i].normalized = GL_FALSE;
				attributes_stride += 2 * sizeof(float);
			} break;
			case RS::ARRAY_CUSTOM0:
			case RS::ARRAY_CUSTOM1:
			case RS::ARRAY_CUSTOM2:
			case RS::ARRAY_CUSTOM3: {
				const uint32_t fmt_shift[RS::ARRAY_CUSTOM_COUNT] = { RS::ARRAY_FORMAT_CUSTOM0_SHIFT, RS::ARRAY_FORMAT_CUSTOM1_SHIFT, RS::ARRAY_FORMAT_CUSTOM2_SHIFT, RS::ARRAY_FORMAT_CUSTOM3_SHIFT };
				const uint32_t dst_fmtsize[RS::ARRAY_CUSTOM_MAX] = { 4, 4, 8, 16, 4, 8, 12, 16 };
				const GLenum gl_type[RS::ARRAY_CUSTOM_MAX] = { GL_UNSIGNED_BYTE, GL_BYTE, GL_FLOAT, GL_FLOAT, GL_FLOAT, GL_FLOAT, GL_FLOAT, GL_FLOAT };
				const GLboolean norm[RS::ARRAY_CUSTOM_MAX] = { GL_TRUE, GL_TRUE, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE };
				const GLint comp_count[RS::ARRAY_CUSTOM_MAX] = { 4, 4, 2, 4, 1, 2, 3, 4 };

				v.attribs[i].offset = attributes_stride;
				int idx = i - RS::ARRAY_CUSTOM0;
				uint32_t fmt = (s->format >> fmt_shift[idx]) & RS::ARRAY_FORMAT_CUSTOM_MASK;

				v.attribs[i].type = gl_type[fmt];
				v.attribs[i].size = comp_count[fmt];
				v.attribs[i].normalized = norm[fmt];
				attributes_stride += dst_fmtsize[fmt];
			} break;
			case RS::ARRAY_BONES:
			case RS::ARRAY_WEIGHTS: {
				v.attribs[i].offset = skin_stride;
				v.attribs[i].size = (s->format & RS::ARRAY_FLAG_USE_8_BONE_WEIGHTS) ? 8 : 4;
				v.attribs[i].type = GL_FLOAT;
				v.attribs[i].normalized = GL_FALSE;
				v.attribs[i].integer = false;
				skin_stride += v.attribs[i].size * sizeof(float);
			} break;
		}
	}

	for (int i = RS::ARRAY_COLOR; i < RS::ARRAY_INDEX; i++) {
		if (!(s->format & (1ULL << i))) {
			continue;
		}
		if (i >= RS::ARRAY_BONES && i <= RS::ARRAY_WEIGHTS) {
			v.attribs[i].stride = skin_stride;
		} else {
			v.attribs[i].stride = attributes_stride;
		}
	}

	v.input_mask = p_input_mask;
}

void MeshStorage::_mesh_surface_generate_version_for_input_mask_3d(Mesh::Surface::Version &v, Mesh::Surface *s, uint64_t p_input_mask, MeshInstance::Surface *mis) {
	int attribute_stride = 0;
	int skin_stride = 0;
	int interleaved_offset = 0;

	for (int i = 0; i < RS::ARRAY_INDEX; i++) {
		v.attribs[i].enabled = false;
		v.attribs[i].integer = false;

		if (!(s->format & (1ULL << i))) {
			continue;
		}

		if ((p_input_mask & (1ULL << i))) {
			v.attribs[i].enabled = true;
		}

		const GLenum coord_type = (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) ? GL_FIXED : GL_FLOAT;
		switch (i) {
			case RS::ARRAY_VERTEX: {
				v.attribs[i].type = coord_type;
				v.attribs[i].size = 3;
				v.attribs[i].normalized = GL_FALSE;
				v.attribs[i].offset = interleaved_offset;
				v.attribs[i].stride = s->uncompressed_stride;
				interleaved_offset += 3 * sizeof(float);
			} break;
			case RS::ARRAY_NORMAL: {
				v.attribs[i].type = coord_type;
				v.attribs[i].size = 3;
				v.attribs[i].normalized = GL_FALSE;
				v.attribs[i].offset = interleaved_offset;
				v.attribs[i].stride = s->uncompressed_stride; // Always Interleaved
				interleaved_offset += 3 * sizeof(float);
			} break;
			case RS::ARRAY_TANGENT: {
				v.attribs[i].type = coord_type;
				v.attribs[i].size = 4;
				v.attribs[i].normalized = GL_FALSE;
				v.attribs[i].offset = interleaved_offset;
				v.attribs[i].stride = s->uncompressed_stride; // Always Interleaved
				interleaved_offset += 4 * sizeof(float);
			} break;
			case RS::ARRAY_COLOR: {
				v.attribs[i].offset = attribute_stride;
				v.attribs[i].type = GL_UNSIGNED_BYTE;
				v.attribs[i].size = 4;
				v.attribs[i].normalized = GL_TRUE;
				attribute_stride += 4;
			} break;
			case RS::ARRAY_TEX_UV:
			case RS::ARRAY_TEX_UV2: {
				v.attribs[i].offset = attribute_stride;
				v.attribs[i].type = coord_type;
				v.attribs[i].size = 2;
				v.attribs[i].normalized = GL_FALSE;
				attribute_stride += 2 * sizeof(float);
			} break;
			case RS::ARRAY_CUSTOM0:
			case RS::ARRAY_CUSTOM1:
			case RS::ARRAY_CUSTOM2:
			case RS::ARRAY_CUSTOM3: {
				const uint32_t fmt_shift[RS::ARRAY_CUSTOM_COUNT] = { RS::ARRAY_FORMAT_CUSTOM0_SHIFT, RS::ARRAY_FORMAT_CUSTOM1_SHIFT, RS::ARRAY_FORMAT_CUSTOM2_SHIFT, RS::ARRAY_FORMAT_CUSTOM3_SHIFT };
				const uint32_t dst_fmtsize[RS::ARRAY_CUSTOM_MAX] = { 4, 4, 8, 16, 4, 8, 12, 16 };
				const GLenum gl_type[RS::ARRAY_CUSTOM_MAX] = { GL_UNSIGNED_BYTE, GL_BYTE, GL_FLOAT, GL_FLOAT, GL_FLOAT, GL_FLOAT, GL_FLOAT, GL_FLOAT };
				const GLboolean norm[RS::ARRAY_CUSTOM_MAX] = { GL_TRUE, GL_TRUE, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE };
				const GLint comp_count[RS::ARRAY_CUSTOM_MAX] = { 4, 4, 2, 4, 1, 2, 3, 4 };

				v.attribs[i].offset = attribute_stride;
				int idx = i - RS::ARRAY_CUSTOM0;
				uint32_t fmt = (s->format >> fmt_shift[idx]) & RS::ARRAY_FORMAT_CUSTOM_MASK;

				v.attribs[i].type = gl_type[fmt];
				v.attribs[i].size = comp_count[fmt];
				v.attribs[i].normalized = norm[fmt];
				attribute_stride += dst_fmtsize[fmt];
			} break;
			case RS::ARRAY_BONES:
			case RS::ARRAY_WEIGHTS: {
				v.attribs[i].offset = skin_stride;
				v.attribs[i].type = GL_FLOAT;
				v.attribs[i].size = (s->format & RS::ARRAY_FLAG_USE_8_BONE_WEIGHTS) ? 8 : 4;
				v.attribs[i].normalized = GL_FALSE;
				skin_stride += v.attribs[i].size * sizeof(float);
			} break;
		}
	}

	for (int i = RS::ARRAY_COLOR; i < RS::ARRAY_INDEX; i++) {
		if (!(s->format & (1ULL << i))) {
			continue;
		}

		if (i >= RS::ARRAY_BONES && i <= RS::ARRAY_WEIGHTS) {
			v.attribs[i].stride = skin_stride;
		} else {
			v.attribs[i].stride = attribute_stride;
		}
	}

	v.input_mask = p_input_mask;
}

void MeshStorage::_decompress_surface_data(RS::SurfaceData &r_surface, Mesh::Surface *s) {
	if (r_surface.vertex_count == 0 || r_surface.vertex_data.is_empty()) {
		return;
	}

	// Dispatcher logic
	if (r_surface.format & RS::ARRAY_FLAG_USE_2D_VERTICES) {
		_decompress_surface_data_2d(r_surface, s);
	} else {
		_decompress_surface_data_3d(r_surface, s);
	}
	_decompress_skin_buffer(r_surface, s);

	r_surface.format &= ~RS::ARRAY_FLAG_COMPRESS_ATTRIBUTES;
	_convert_surface_data_to_fixed(r_surface);
}

void MeshStorage::_decompress_surface_data_2d(RS::SurfaceData &r_surface, Mesh::Surface *s) {
	const uint32_t v_count = r_surface.vertex_count;
	const uint64_t format = r_surface.format;

	const bool has_vertex = (format & RS::ARRAY_FORMAT_VERTEX) != 0;
	const bool has_normal = (format & RS::ARRAY_FORMAT_NORMAL) != 0;

	if (!r_surface.vertex_data.is_empty() && s->uncompressed_stride > 0) {
		const uint8_t *src_v = r_surface.vertex_data.ptr();
		uint8_t *dst_v = s->uncompressed_buffer.ptrw();

		const uint32_t src_pos_stride = has_vertex ? 8 : 0;
		const uint32_t src_norm_offset = v_count * src_pos_stride;
		const uint32_t remaining_bytes = (uint32_t)r_surface.vertex_data.size() > src_norm_offset ? ((uint32_t)r_surface.vertex_data.size() - src_norm_offset) : 0;
		const uint32_t src_norm_stride = (has_normal && v_count > 0) ? (remaining_bytes / v_count) : 0;

		for (uint32_t i = 0; i < v_count; i++) {
			uint8_t *dv = dst_v + i * s->uncompressed_stride;
			uint32_t dst_offset = 0;

			// Copy 2D Positions
			if (has_vertex) {
				memcpy(dv + dst_offset, src_v + i * src_pos_stride, 8);
				dst_offset += 8;
			}

			if (has_normal) {
				uint8_t *norm_dst = dv + dst_offset;
				if (src_norm_stride >= 16) {
					memcpy(norm_dst, src_v + src_norm_offset + i * src_norm_stride, 16);
				} else if (src_norm_stride >= 4) {
					const uint8_t *norm_src = src_v + src_norm_offset + i * src_norm_stride;
					Vector3 n = _raster_mesh_decode_octahedral_normal(
						unaligned_read<uint16_t>(norm_src + 0),
						unaligned_read<uint16_t>(norm_src + 2)
					);
					unaligned_write<float>(norm_dst + 0, n.x);
					unaligned_write<float>(norm_dst + 4, n.y);
					unaligned_write<float>(norm_dst + 8, n.z);
					unaligned_write<float>(norm_dst + 12, 1.0f);
				} else {
					unaligned_write<float>(norm_dst + 0, 0.0f);
					unaligned_write<float>(norm_dst + 4, 0.0f);
					unaligned_write<float>(norm_dst + 8, 1.0f);
					unaligned_write<float>(norm_dst + 12, 1.0f);
				}
				dst_offset += 16;
			}
		}

		r_surface.vertex_data = s->uncompressed_buffer;
	}

	_decompress_attribute_buffer_3d(r_surface, v_count);
}

void MeshStorage::_decompress_surface_data_3d(RS::SurfaceData &r_surface, Mesh::Surface *s) {
	const uint32_t vertex_count = r_surface.vertex_count;
	if (vertex_count == 0) {
		return;
	}

	// Always decompress
	if (!r_surface.vertex_data.is_empty() && s->uncompressed_stride > 0) {
		const uint32_t compressed_stride = r_surface.vertex_data.size() / vertex_count;
		const uint32_t uncompressed_stride = s->uncompressed_stride;

		_decompress_3d_buffer(
			r_surface.vertex_data.ptr(),
			s->uncompressed_buffer.ptrw(),
			vertex_count,
			r_surface.format,
			compressed_stride,
			uncompressed_stride,
			r_surface.aabb
		);
		r_surface.vertex_data = s->uncompressed_buffer;
	}

	// Decompress blend shapes (blend shapes only contain VERTEX, NORMAL, TANGENT)
	if (!r_surface.blend_shape_data.is_empty() && s->uncompressed_stride > 0) {
		const uint64_t bs_format = r_surface.format & (RS::ARRAY_FORMAT_BLEND_SHAPE_MASK | RS::ARRAY_FLAG_COMPRESS_ATTRIBUTES);

		// Calculate single blend shape compressed stride
		const bool has_vertex = (bs_format & RS::ARRAY_FORMAT_VERTEX) != 0;
		const bool has_normal = (bs_format & RS::ARRAY_FORMAT_NORMAL) != 0;
		const bool has_tangent = (bs_format & RS::ARRAY_FORMAT_TANGENT) != 0;
		const bool is_compressed = (r_surface.format & RS::ARRAY_FLAG_COMPRESS_ATTRIBUTES) != 0;

		uint32_t bs_comp_stride = 0;
		if (has_vertex) {
			bs_comp_stride += is_compressed ? 8 : 12;
		}
		if (has_normal && !(is_compressed && !has_tangent)) {
			bs_comp_stride += 4;
		}
		if (has_tangent && !is_compressed) {
			bs_comp_stride += 4;
		}

		if (bs_comp_stride > 0 && (r_surface.blend_shape_data.size() % (vertex_count * bs_comp_stride)) == 0) {
			const uint32_t num_shapes = r_surface.blend_shape_data.size() / (vertex_count * bs_comp_stride);
			Vector<uint8_t> new_bs_data;
			new_bs_data.resize(num_shapes * vertex_count * s->uncompressed_stride);

			const uint8_t *bs_src = r_surface.blend_shape_data.ptr();
			uint8_t *bs_dst = new_bs_data.ptrw();

			for (uint32_t i = 0; i < num_shapes; i++) {
				_decompress_3d_buffer(
					bs_src + i * vertex_count * bs_comp_stride,
					bs_dst + i * vertex_count * s->uncompressed_stride,
					vertex_count,
					bs_format,
					bs_comp_stride,
					s->uncompressed_stride,
					r_surface.aabb
				);
			}
			r_surface.blend_shape_data = new_bs_data;
		}
	}

	// Always run attribute decompression
	// to expand 16-bit UVs and half-float custom attributes to 32-bit float
	_decompress_attribute_buffer_3d(r_surface, vertex_count);
}

void MeshStorage::_decompress_attribute_buffer_3d(RS::SurfaceData &r_surface, uint32_t p_vertex_count) {
	if (r_surface.attribute_data.is_empty() || p_vertex_count == 0) {
		return;
	}

	const uint64_t format = r_surface.format;
	const bool is_2d = (format & RS::ARRAY_FLAG_USE_2D_VERTICES) != 0;
	const bool is_compressed = (format & RS::ARRAY_FLAG_COMPRESS_ATTRIBUTES) != 0;
	const bool has_color = (format & RS::ARRAY_FORMAT_COLOR) != 0;
	const bool has_uv = (format & RS::ARRAY_FORMAT_TEX_UV) != 0;
	const bool has_uv2 = (format & RS::ARRAY_FORMAT_TEX_UV2) != 0;

	const uint32_t fmt_shift[RS::ARRAY_CUSTOM_COUNT] = {
		RS::ARRAY_FORMAT_CUSTOM0_SHIFT,
		RS::ARRAY_FORMAT_CUSTOM1_SHIFT,
		RS::ARRAY_FORMAT_CUSTOM2_SHIFT,
		RS::ARRAY_FORMAT_CUSTOM3_SHIFT
	};
	const uint32_t src_custom_fmtsize[RS::ARRAY_CUSTOM_MAX] = { 4, 4, 4, 8, 4, 8, 12, 16 };
	// Half-float custom formats (2 and 3) are expanded to 32-bit floats (8 and 16 bytes)
	const uint32_t dst_custom_fmtsize[RS::ARRAY_CUSTOM_MAX] = { 4, 4, 8, 16, 4, 8, 12, 16 };

	bool has_custom[RS::ARRAY_CUSTOM_COUNT] = { false, false, false, false };
	uint32_t custom_fmt[RS::ARRAY_CUSTOM_COUNT] = { 0, 0, 0, 0 };
	uint32_t src_custom_total = 0;
	uint32_t dst_custom_total = 0;

	for (int i = 0; i < RS::ARRAY_CUSTOM_COUNT; i++) {
		if (!is_2d && (format & (1ULL << (RS::ARRAY_CUSTOM0 + i)))) {
			has_custom[i] = true;
			custom_fmt[i] = (format >> fmt_shift[i]) & RS::ARRAY_FORMAT_CUSTOM_MASK;
			src_custom_total += src_custom_fmtsize[custom_fmt[i]];
			dst_custom_total += dst_custom_fmtsize[custom_fmt[i]];
		}
	}

	const uint32_t actual_src_stride = r_surface.attribute_data.size() / p_vertex_count;
	const uint32_t src_color_bytes = has_color ? 4 : 0;

	// Determine exact byte size of UV1 and UV2 in the source attribute buffer
	const uint32_t src_uv1_bytes = has_uv ? (is_compressed ? 4 : 8) : 0;
	const uint32_t src_uv2_bytes = has_uv2 ? (is_compressed ? 4 : 8) : 0;

	if (actual_src_stride != src_color_bytes + src_uv1_bytes + src_uv2_bytes + src_custom_total) {
		// TODO (GLES2): It should be a dev assert.
		ERR_PRINT_ONCE(vformat("GLES1 attribute stride mismatch: got %d, expected %d (fmt=0x%x)",
			(int)actual_src_stride,
			(int)(src_color_bytes + src_uv1_bytes + src_uv2_bytes + src_custom_total),
			(uint64_t)format)
		);
		return;
	}

	const uint32_t dst_color_bytes = has_color ? 4 : 0;
	const uint32_t dst_uv1_bytes = has_uv ? 8 : 0;
	const uint32_t dst_uv2_bytes = has_uv2 ? 8 : 0;
	const uint32_t dst_stride = dst_color_bytes + dst_uv1_bytes + dst_uv2_bytes + dst_custom_total;

	if (dst_stride == 0) {
		return;
	}

	Vector<uint8_t> new_a_data;
	new_a_data.resize(p_vertex_count * dst_stride);

	const uint8_t *src_base = r_surface.attribute_data.ptr();
	uint8_t *dst_base = new_a_data.ptrw();

	for (uint32_t i = 0; i < p_vertex_count; i++) {
		const uint8_t *sa = src_base + (i * actual_src_stride);
		uint8_t *da = dst_base + (i * dst_stride);

		uint32_t src_offset = 0;
		uint32_t dst_offset = 0;

		// Color (RGBA8 UNORM)
		if (has_color) {
			memcpy(da + dst_offset, sa + src_offset, 4);
			src_offset += 4;
			dst_offset += 4;
		}

		// UV1 -> float32x2
		if (has_uv) {
			uint8_t *du = da + dst_offset;
			if (src_uv1_bytes == 4) {
				const uint8_t *uv_src = sa + src_offset;
				unaligned_write<float>(du + 0, _raster_mesh_decode_uv_unorm16(unaligned_read<uint16_t>(uv_src + 0), r_surface.uv_scale.x));
				unaligned_write<float>(du + 4, _raster_mesh_decode_uv_unorm16(unaligned_read<uint16_t>(uv_src + 2), r_surface.uv_scale.y));
			} else {
				memcpy(du, sa + src_offset, 8);
			}
			src_offset += src_uv1_bytes;
			dst_offset += 8;
		}

		// UV2 -> float32x2
		if (has_uv2) {
			uint8_t *du2 = da + dst_offset;
			if (src_uv2_bytes == 4) {
				const uint8_t *uv2_src = sa + src_offset;
				unaligned_write<float>(du2 + 0, _raster_mesh_decode_uv_unorm16(unaligned_read<uint16_t>(uv2_src + 0), r_surface.uv_scale.z));
				unaligned_write<float>(du2 + 4, _raster_mesh_decode_uv_unorm16(unaligned_read<uint16_t>(uv2_src + 2), r_surface.uv_scale.w));
			} else {
				memcpy(du2, sa + src_offset, 8);
			}
			src_offset += src_uv2_bytes;
			dst_offset += 8;
		}

		// Custom 0..3
		for (int c = 0; c < RS::ARRAY_CUSTOM_COUNT; c++) {
			if (!has_custom[c]) {
				continue;
			}
			uint32_t fmt = custom_fmt[c];
			if (fmt == RS::ARRAY_CUSTOM_RG_HALF) {
				const uint8_t *ch = sa + src_offset;
				uint8_t *cf = da + dst_offset;
				unaligned_write<float>(cf + 0, Math::half_to_float(unaligned_read<uint16_t>(ch + 0)));
				unaligned_write<float>(cf + 4, Math::half_to_float(unaligned_read<uint16_t>(ch + 2)));
			} else if (fmt == RS::ARRAY_CUSTOM_RGBA_HALF) {
				const uint8_t *ch = sa + src_offset;
				uint8_t *cf = da + dst_offset;
				unaligned_write<float>(cf + 0, Math::half_to_float(unaligned_read<uint16_t>(ch + 0)));
				unaligned_write<float>(cf + 4, Math::half_to_float(unaligned_read<uint16_t>(ch + 2)));
				unaligned_write<float>(cf + 8, Math::half_to_float(unaligned_read<uint16_t>(ch + 4)));
				unaligned_write<float>(cf + 12, Math::half_to_float(unaligned_read<uint16_t>(ch + 6)));
			} else {
				memcpy(da + dst_offset, sa + src_offset, src_custom_fmtsize[fmt]);
			}
			src_offset += src_custom_fmtsize[fmt];
			dst_offset += dst_custom_fmtsize[fmt];
		}
	}

	r_surface.attribute_data = new_a_data;
}

void MeshStorage::_decompress_3d_buffer(const uint8_t *p_src, uint8_t *p_dst, uint32_t p_vertex_count, uint64_t p_format, uint32_t p_compressed_stride, uint32_t p_uncompressed_stride, const AABB &p_aabb) {
	const bool has_vertex = (p_format & RS::ARRAY_FORMAT_VERTEX) != 0;
	const bool has_normal = (p_format & RS::ARRAY_FORMAT_NORMAL) != 0;
	const bool has_tangent = (p_format & RS::ARRAY_FORMAT_TANGENT) != 0;

	// Already decompressed interleaved float32 buffer
	if (p_compressed_stride == p_uncompressed_stride && !(p_format & RS::ARRAY_FLAG_COMPRESS_ATTRIBUTES)) {
		// Verify if it isn't the edge case where compressed
		// size equals uncompressed size (not possible for 3D since pos is 12, norm is 4 vs 12)
		if (unlikely(!has_normal && !has_tangent)) {
			memcpy(p_dst, p_src, p_vertex_count * p_uncompressed_stride);
			return;
		}
	}

	// Determine Godot 4's exact planar block layout:
	// Block 0: Position stream (p_vertex_count * pos_stride)
	//   - Uncompressed: 12 bytes (float32 x 3)
	//   - Compressed:   8 bytes  (uint16 x 4). Word 3 holds either:
	//       * Tangent (octahedral uint8 x 2) if has_tangent is true
	//       * Normal  (octahedral uint8 x 2) if has_normal && !has_tangent
	//       * 0xFFFF  if neither is present
	// Block 1: Normal / Tangent stream (p_vertex_count * norm_tang_stride)
	//   - When positions are compressed (8-byte):
	//       * If has_normal && has_tangent: 4 bytes (octahedral normal uint16 x 2)
	//       * Otherwise: 0 bytes (normal was packed into position Word 3)
	//   - When positions are uncompressed (12-byte):
	//       * has_normal  ? 4 bytes (octahedral normal uint16 x 2) : 0
	//       * has_tangent ? 4 bytes (octahedral tangent uint16 x 2) : 0
	uint32_t pos_stride = 0;
	uint32_t norm_tang_stride = 0;
	bool pos_is_compressed = false;
	bool normal_in_pos_w = false;
	bool tangent_in_pos_w = false;

	const uint32_t uncomp_pos_norm_tang_bytes = (
		(has_vertex ? 12 : 0) + (has_normal ? 4 : 0) + (has_tangent ? 4 : 0)
	);

	if (has_vertex) {
		if (
			(p_format & RS::ARRAY_FLAG_COMPRESS_ATTRIBUTES) &&
			p_compressed_stride < uncomp_pos_norm_tang_bytes
		) {
			pos_stride = 8;
			pos_is_compressed = true;
			if (has_normal && has_tangent) {
				norm_tang_stride = 4; // Normal is in separate 4-byte stream, Tangent is in pos[3]
				tangent_in_pos_w = true;
			} else if (has_normal && !has_tangent) {
				norm_tang_stride = 0; // Normal is in pos[3]
				normal_in_pos_w = true;
			} else if (!has_normal && has_tangent) {
				norm_tang_stride = 0; // Tangent is in pos[3]
				tangent_in_pos_w = true;
			}
		} else {
			pos_stride = 12;
			pos_is_compressed = false;
			norm_tang_stride = (has_normal ? 4 : 0) + (has_tangent ? 4 : 0);
		}
	} else {
		norm_tang_stride = (has_normal ? 4 : 0) + (has_tangent ? 4 : 0);
	}

	const uint8_t *src_pos_base = p_src;
	const uint8_t *src_norm_tang_base = p_src + (p_vertex_count * pos_stride);

	const uint32_t dst_pos_offset = 0;
	const uint32_t dst_norm_offset = has_vertex ? 12 : 0;
	const uint32_t dst_tang_offset = dst_norm_offset + (has_normal ? 12 : 0);

	for (uint32_t i = 0; i < p_vertex_count; i++) {
		const uint8_t *src_pos_ptr = src_pos_base + (i * pos_stride);
		const uint8_t *src_nt_ptr = src_norm_tang_base + (i * norm_tang_stride);
		uint8_t *dst_v = p_dst + (i * p_uncompressed_stride);

		// Position -> float32 x 3
		if (has_vertex) {
			uint8_t *pos_dst = dst_v + dst_pos_offset;
			if (pos_is_compressed) {
				unaligned_write<float>(pos_dst + 0, (unaligned_read<uint16_t>(src_pos_ptr + 0) / 65535.0f) * p_aabb.size.x + p_aabb.position.x);
				unaligned_write<float>(pos_dst + 4, (unaligned_read<uint16_t>(src_pos_ptr + 2) / 65535.0f) * p_aabb.size.y + p_aabb.position.y);
				unaligned_write<float>(pos_dst + 8, (unaligned_read<uint16_t>(src_pos_ptr + 4) / 65535.0f) * p_aabb.size.z + p_aabb.position.z);
			} else {
				memcpy(pos_dst, src_pos_ptr, 12);
			}
		}

		// Normal -> float32 x 3
		if (has_normal) {
			uint8_t *norm_dst = dst_v + dst_norm_offset;
			Vector3 normal;
			if (normal_in_pos_w) {
				// 2x uint8 UNORM packed into word 3 (x = LSB, y = MSB) of the 8-byte position
				const uint16_t packed_norm = unaligned_read<uint16_t>(src_pos_ptr + 6);
				uint16_t nx = static_cast<uint16_t>(packed_norm & 0xFFU) * 257U;
				uint16_t ny = static_cast<uint16_t>((packed_norm >> 8) & 0xFFU) * 257U;
				normal = _raster_mesh_decode_octahedral_normal(nx, ny);
			} else {
				normal = _raster_mesh_decode_octahedral_normal(
					unaligned_read<uint16_t>(src_nt_ptr + 0),
					unaligned_read<uint16_t>(src_nt_ptr + 2)
				);
			}
			unaligned_write<float>(norm_dst + 0, normal.x);
			unaligned_write<float>(norm_dst + 4, normal.y);
			unaligned_write<float>(norm_dst + 8, normal.z);
		}

		// Tangent -> float32 x 4
		if (has_tangent) {
			uint8_t *tang_dst = dst_v + dst_tang_offset;
			Vector3 tangent;
			float binormal_sign = 1.0f;

			if (tangent_in_pos_w) {
				// 2x uint8 UNORM packed into word 3 (x = LSB, y = MSB) of the 8-byte position
				const uint16_t packed_tang = unaligned_read<uint16_t>(src_pos_ptr + 6);
				uint16_t tx = static_cast<uint16_t>(packed_tang & 0xFFU) * 257U;
				uint16_t ty = static_cast<uint16_t>((packed_tang >> 8) & 0xFFU) * 257U;
				_raster_mesh_decode_octahedral_tangent(tx, ty, tangent, binormal_sign);
			} else {
				const uint32_t tang_src_offset = has_normal ? 4 : 0;
				const uint8_t *tang_src = src_nt_ptr + tang_src_offset;
				_raster_mesh_decode_octahedral_tangent(
					unaligned_read<uint16_t>(tang_src + 0),
					unaligned_read<uint16_t>(tang_src + 2),
					tangent,
					binormal_sign
				);
			}

			unaligned_write<float>(tang_dst + 0, tangent.x);
			unaligned_write<float>(tang_dst + 4, tangent.y);
			unaligned_write<float>(tang_dst + 8, tangent.z);
			unaligned_write<float>(tang_dst + 12, binormal_sign);
		}
	}
}

void MeshStorage::_decompress_skin_buffer(RS::SurfaceData &r_surface, Mesh::Surface *s) {
	if (r_surface.skin_data.is_empty() || r_surface.vertex_count == 0) {
		return;
	}

	// Preserve original uint16 skin data
	s->skin_data_cache = r_surface.skin_data;

	const uint32_t v_count = r_surface.vertex_count;
	const bool use_8_weights = (r_surface.format & RS::ARRAY_FLAG_USE_8_BONE_WEIGHTS) != 0;
	const uint32_t weight_count = use_8_weights ? 8 : 4;

	// Incoming Godot 4 skin_data is interleaved per vertex:
	// [bones: weight_count * uint16_t] [weights: weight_count * uint16_t]
	const uint32_t expected_src_stride = weight_count * 2 * sizeof(uint16_t);
	const uint32_t actual_src_stride = r_surface.skin_data.size() / v_count;
	if (actual_src_stride != expected_src_stride) {
		return;
	}

	// Decompress to 32-bit floats for GL_FLOAT vertex attributes
	const uint32_t dst_stride = weight_count * 2 * sizeof(float);
	Vector<uint8_t> new_skin_data;
	new_skin_data.resize(v_count * dst_stride);

	const uint8_t *src_ptr = r_surface.skin_data.ptr();
	uint8_t *dst_ptr = new_skin_data.ptrw();

	for (uint32_t i = 0; i < v_count; i++) {
		const uint8_t *src_v = src_ptr + i * actual_src_stride;
		uint8_t *dst_v = dst_ptr + i * dst_stride;

		// Bones: uint16 index -> float32
		for (uint32_t k = 0; k < weight_count; k++) {
			unaligned_write<float>(
				dst_v + k * sizeof(float),
				static_cast<float>(unaligned_read<uint16_t>(src_v + k * sizeof(uint16_t)))
			);
		}
		// Weights: uint16 UNORM -> float32 [0.0, 1.0]
		for (uint32_t k = 0; k < weight_count; k++) {
			unaligned_write<float>(
				dst_v + (weight_count + k) * sizeof(float),
				static_cast<float>(unaligned_read<uint16_t>(src_v + (weight_count + k) * sizeof(uint16_t))) / 65535.0f
			);
		}
	}

	r_surface.skin_data = new_skin_data;
}

void MeshStorage::_invalidate_surface_cpu_array_caches(Mesh::Surface *s) {
	s->vertex_cache.clear();
	s->normal_cache.clear();
	s->tangent_cache.clear();
	s->color_cache.clear();
	s->uv_cache.clear();
	s->uv2_cache.clear();
	s->index_cache.clear();
}

void MeshStorage::_convert_floats_to_fixed_inplace(uint8_t *p_data, uint32_t p_float_count) const {
	for (uint32_t i = 0; i < p_float_count; i++) {
		uint8_t *elem = p_data + i * sizeof(float);
		const float val = unaligned_read<float>(elem);
		unaligned_write<GLES1::GLfixed_t>(elem, _gl_float_to_fixed16(val));
	}
}

void MeshStorage::_convert_attribute_buffer_to_fixed(uint8_t *p_data, uint32_t p_vertex_count, uint64_t p_format, uint32_t p_buffer_size) const {
	if (!p_data || p_vertex_count == 0 || p_buffer_size == 0) {
		return;
	}

	const bool has_color = (p_format & RS::ARRAY_FORMAT_COLOR) != 0;
	const bool has_uv = (p_format & RS::ARRAY_FORMAT_TEX_UV) != 0;
	const bool has_uv2 = (p_format & RS::ARRAY_FORMAT_TEX_UV2) != 0;
	const uint32_t stride = p_buffer_size / p_vertex_count;
	const uint32_t uv_offset = has_color ? 4 : 0;
	const uint32_t uv_floats = (has_uv ? 2 : 0) + (has_uv2 ? 2 : 0);

	if (uv_floats == 0 || stride < uv_offset + uv_floats * sizeof(float)) {
		return;
	}

	for (uint32_t i = 0; i < p_vertex_count; i++) {
		_convert_floats_to_fixed_inplace(p_data + i * stride + uv_offset, uv_floats);
	}
}

void MeshStorage::_convert_surface_data_to_fixed(RS::SurfaceData &r_surface) const {
	// ES-CL requires GL_FIXED instead of GL_FLOAT in VBO/client arrays.
	// ptrw() detaches vertex data from the uncompressed buffer so CPU skinning retains
	// 32-bit floats.
	if (!GLES1_CONFIG->is_common_lite || GLES1_CONFIG->is_desktop_gl) {
		return;
	}

	if (!r_surface.vertex_data.is_empty()) {
		_convert_floats_to_fixed_inplace(r_surface.vertex_data.ptrw(), r_surface.vertex_data.size() / sizeof(float));
	}

	if (!r_surface.attribute_data.is_empty() && r_surface.vertex_count > 0) {
		_convert_attribute_buffer_to_fixed(
			r_surface.attribute_data.ptrw(),
			r_surface.vertex_count,
			r_surface.format,
			r_surface.attribute_data.size()
		);
	}
}

void MeshStorage::mesh_surface_remove(RID p_mesh, int p_surface) {
	Mesh *mesh = mesh_owner.get_or_null(p_mesh);
	ERR_FAIL_NULL(mesh);
	ERR_FAIL_UNSIGNED_INDEX((uint32_t)p_surface, mesh->surface_count);

	_mesh_surface_clear(mesh, p_surface);

	// Shift remaining surfaces down
	for (uint32_t i = p_surface; i < mesh->surface_count - 1; i++) {
		mesh->surfaces[i] = mesh->surfaces[i + 1];
	}

	mesh->surface_count--;
	if (mesh->surface_count == 0) {
		memfree(mesh->surfaces);
		mesh->surfaces = nullptr;
	} else {
		mesh->surfaces = (Mesh::Surface **)memrealloc(mesh->surfaces, sizeof(Mesh::Surface *) * mesh->surface_count);
		ERR_FAIL_NULL(mesh->surfaces);
	}

	// Sync instances to prevent them
	// referencing the removed surface
	for (MeshInstance *mi : mesh->instances) {
		_mesh_instance_remove_surface(mi, p_surface);
	}

	mesh->material_cache.clear();
	mesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);
}

/* MESH INSTANCE API */

RID MeshStorage::mesh_instance_create(RID p_base) {
	Mesh *mesh = mesh_owner.get_or_null(p_base);
	ERR_FAIL_NULL_V(mesh, RID());

	RID rid = mesh_instance_owner.make_rid();
	MeshInstance *mi = mesh_instance_owner.get_or_null(rid);
	ERR_FAIL_NULL_V(mi, RID());

	mi->mesh = mesh;

	for (uint32_t i = 0; i < mesh->surface_count; i++) {
		_mesh_instance_add_surface(mi, mesh, i);
	}

	mi->I = mesh->instances.push_back(mi);
	mi->dirty = true;
	if (!mi->array_update_list.in_list()) {
		dirty_mesh_instance_arrays.add(&mi->array_update_list);
	}

	return rid;
}

void MeshStorage::mesh_instance_free(RID p_rid) {
	MeshInstance *mi = mesh_instance_owner.get_or_null(p_rid);
	ERR_FAIL_NULL(mi);

	_mesh_instance_clear(mi);
	if (mi->array_update_list.in_list()) {
		dirty_mesh_instance_arrays.remove(&mi->array_update_list);
	}
	if (mi->weight_update_list.in_list()) {
		dirty_mesh_instance_weights.remove(&mi->weight_update_list);
	}
	if (mi->mesh) {
		mi->mesh->instances.erase(mi->I);
	}
	mi->I = nullptr;

	mesh_instance_owner.free(p_rid);
}

void MeshStorage::mesh_instance_set_skeleton(RID p_mesh_instance, RID p_skeleton) {
	MeshInstance *mi = mesh_instance_owner.get_or_null(p_mesh_instance);
	if (!mi || mi->skeleton == p_skeleton) {
		return;
	}
	mi->skeleton = p_skeleton;
	mi->skeleton_version = 0;
	mi->dirty = true;
	if (!mi->array_update_list.in_list()) {
		dirty_mesh_instance_arrays.add(&mi->array_update_list);
	}
}

void MeshStorage::mesh_instance_set_blend_shape_weight(RID p_mesh_instance, int p_shape, float p_weight) {
	MeshInstance *mi = mesh_instance_owner.get_or_null(p_mesh_instance);
	ERR_FAIL_NULL(mi);
	ERR_FAIL_INDEX(p_shape, (int)mi->blend_weights.size());
	mi->blend_weights[p_shape] = p_weight;
	mi->dirty = true;
}

void MeshStorage::_mesh_instance_clear(MeshInstance *mi) {
	if (mi->scratch_handle.is_valid()) {
		active_skinning_instances.erase(mi->scratch_handle);
		mi->scratch_handle = GenerationalHandle();
	}
	for (uint32_t i = 0; i < mi->surfaces.size(); i++) {
		if (GLES1_CONFIG->support_vbo) {
			if (mi->surfaces[i].vertex_buffer != 0) {
				GLES1::Utilities::get_singleton()->buffer_free_data(mi->surfaces[i].vertex_buffer);
				mi->surfaces[i].vertex_buffer = 0;
			}
			for (int j = 0; j < 2; j++) {
				if (mi->surfaces[i].vertex_buffers[j] != 0) {
					GLES1::Utilities::get_singleton()->buffer_free_data(mi->surfaces[i].vertex_buffers[j]);
					mi->surfaces[i].vertex_buffers[j] = 0;
				}
			}
		}

		mi->surfaces[i].vertex_buffer_fallback.clear();
		mi->surfaces[i].vertex_buffers_fallback[0].clear();
		mi->surfaces[i].vertex_buffers_fallback[1].clear();

		if (mi->surfaces[i].versions) {
			memfree(mi->surfaces[i].versions);
			mi->surfaces[i].versions = nullptr;
		}
		mi->surfaces[i].version_index_map.clear();
		mi->surfaces[i].skinning_scratch_buffer.clear();
	}
	mi->surfaces.clear();
	mi->blend_weights.clear();
	mi->skeleton_version = 0;
}

void MeshStorage::_mesh_instance_add_surface(MeshInstance *mi, Mesh *mesh, uint32_t p_surface) {
	if (mesh->blend_shape_count > 0) {
		mi->blend_weights.resize(mesh->blend_shape_count);
		for (uint32_t i = 0; i < mi->blend_weights.size(); i++) {
			mi->blend_weights[i] = 0.0;
		}
	}

	MeshInstance::Surface s;
	if ((mesh->blend_shape_count > 0 || (mesh->surfaces[p_surface]->format & RS::ARRAY_FORMAT_BONES)) && mesh->surfaces[p_surface]->vertex_buffer_size > 0) {
		// Cache surface properties
		s.format_cache = mesh->surfaces[p_surface]->format;
		if ((s.format_cache & (1ULL << RS::ARRAY_VERTEX))) {
			if (s.format_cache & RS::ARRAY_FLAG_USE_2D_VERTICES) {
				s.vertex_size_cache = 2;
			} else {
				s.vertex_size_cache = 3;
			}
			s.vertex_stride_cache = sizeof(float) * s.vertex_size_cache;
		}
		if ((s.format_cache & (1ULL << RS::ARRAY_NORMAL))) {
			s.vertex_normal_offset_cache = s.vertex_stride_cache;
			s.vertex_stride_cache += sizeof(float) * 3;
		}
		if ((s.format_cache & (1ULL << RS::ARRAY_TANGENT))) {
			s.vertex_tangent_offset_cache = s.vertex_stride_cache;
			s.vertex_stride_cache += sizeof(float) * 4;
		}

		uint32_t buffer_size = s.vertex_stride_cache * mesh->surfaces[p_surface]->vertex_count;
		s.skinning_scratch_buffer.resize(buffer_size);

		Vector<uint8_t> cl_initial_scratch;
		const void *initial_data = nullptr;
		if ((uint32_t)mesh->surfaces[p_surface]->uncompressed_buffer.size() == buffer_size) {
			if (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) {
				cl_initial_scratch = mesh->surfaces[p_surface]->uncompressed_buffer;
				_convert_floats_to_fixed_inplace(cl_initial_scratch.ptrw(), buffer_size / sizeof(float));
				initial_data = cl_initial_scratch.ptr();
			} else {
				initial_data = mesh->surfaces[p_surface]->uncompressed_buffer.ptr();
			}
		}

		// Buffer to be used for rendering. Final output of skeleton and blend shapes.
		if (GLES1_CONFIG->support_vbo) {
			GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
			GLint prev_array_buffer = 0;
			if (GLES1_CONFIG->support_state_queries) {
				glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_array_buffer);
				GL_CHECK_ERROR("GLES1::MeshStorage::_mesh_instance_add_surface: glGetIntegerv GL_ARRAY_BUFFER_BINDING");
			}

			if (!utils->vram_gov_is_oom_locked()) {
				glGenBuffers(1, &s.vertex_buffer);
			}
			if (s.vertex_buffer != 0) {
				glBindBuffer(GL_ARRAY_BUFFER, s.vertex_buffer);
				if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, s.vertex_buffer, buffer_size, initial_data, GL_DYNAMIC_DRAW, "MeshInstance vertex buffer", VRAM_DOMAIN_SCENE_PERSISTENT)) {
					glBindBuffer(GL_ARRAY_BUFFER, 0);
					glDeleteBuffers(1, &s.vertex_buffer);
					s.vertex_buffer = 0;
					s.vertex_buffer_fallback.resize(buffer_size);
					if (initial_data) {
						memcpy(s.vertex_buffer_fallback.ptrw(), initial_data, buffer_size);
					}
				}
				GL_CHECK_ERROR("GLES1::MeshStorage::_mesh_instance_add_surface: buffer_allocate_data vertex_buffer");
			} else {
				s.vertex_buffer_fallback.resize(buffer_size);
				if (initial_data) {
					memcpy(s.vertex_buffer_fallback.ptrw(), initial_data, buffer_size);
				}
			}

			if (mesh->blend_shape_count > 0) {
				for (uint32_t i = 0; i < 2; i++) {
					if (!utils->vram_gov_is_oom_locked()) {
						glGenBuffers(1, &s.vertex_buffers[i]);
					}
					if (s.vertex_buffers[i] != 0) {
						glBindBuffer(GL_ARRAY_BUFFER, s.vertex_buffers[i]);
						if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, s.vertex_buffers[i], buffer_size, initial_data, GL_DYNAMIC_DRAW, "MeshInstance process buffer[" + itos(i) + "]", VRAM_DOMAIN_SCENE_PERSISTENT)) {
							glBindBuffer(GL_ARRAY_BUFFER, 0);
							glDeleteBuffers(1, &s.vertex_buffers[i]);
							s.vertex_buffers[i] = 0;
							s.vertex_buffers_fallback[i].resize(buffer_size);
							if (initial_data) {
								memcpy(s.vertex_buffers_fallback[i].ptrw(), initial_data, buffer_size);
							}
						}
						GL_CHECK_ERROR("GLES1::MeshStorage::_mesh_instance_add_surface: buffer_allocate_data process buffer");
					} else {
						s.vertex_buffers_fallback[i].resize(buffer_size);
						if (initial_data) {
							memcpy(s.vertex_buffers_fallback[i].ptrw(), initial_data, buffer_size);
						}
					}
				}
			}
			glBindBuffer(GL_ARRAY_BUFFER, prev_array_buffer);
			GL_CHECK_ERROR("GLES1::MeshStorage::_mesh_instance_add_surface: restore GL_ARRAY_BUFFER");
		} else {
			s.vertex_buffer_fallback.resize(buffer_size);
			if (initial_data) {
				memcpy(s.vertex_buffer_fallback.ptrw(), initial_data, buffer_size);
			}
			if (mesh->blend_shape_count > 0) {
				for (uint32_t i = 0; i < 2; i++) {
					s.vertex_buffers_fallback[i].resize(buffer_size);
					if (initial_data) {
						memcpy(s.vertex_buffers_fallback[i].ptrw(), initial_data, buffer_size);
					}
				}
			}
		}
	}

	mi->surfaces.push_back(std::move(s));
	mi->dirty = true;
}

void MeshStorage::_mesh_instance_remove_surface(MeshInstance *mi, int p_surface) {
	ERR_FAIL_UNSIGNED_INDEX((uint32_t)p_surface, mi->surfaces.size());

	if (GLES1_CONFIG->support_vbo) {
		if (mi->surfaces[p_surface].vertex_buffer != 0) {
			GLES1::Utilities::get_singleton()->buffer_free_data(mi->surfaces[p_surface].vertex_buffer);
			mi->surfaces[p_surface].vertex_buffer = 0;
		}
		for (int j = 0; j < 2; j++) {
			if (mi->surfaces[p_surface].vertex_buffers[j] != 0) {
				GLES1::Utilities::get_singleton()->buffer_free_data(mi->surfaces[p_surface].vertex_buffers[j]);
				mi->surfaces[p_surface].vertex_buffers[j] = 0;
			}
		}
	}

	mi->surfaces[p_surface].vertex_buffer_fallback.clear();
	mi->surfaces[p_surface].vertex_buffers_fallback[0].clear();
	mi->surfaces[p_surface].vertex_buffers_fallback[1].clear();

	// Free the host memory for the version trackers.
	if (mi->surfaces[p_surface].versions) {
		memfree(mi->surfaces[p_surface].versions);
	}
	mi->surfaces[p_surface].version_index_map.clear();
	mi->surfaces[p_surface].skinning_scratch_buffer.clear();

	mi->surfaces.remove_at(p_surface);
	mi->dirty = true;
}

void MeshStorage::mesh_instance_check_for_update(RID p_mesh_instance) {
	MeshInstance *mi = mesh_instance_owner.get_or_null(p_mesh_instance);
	ERR_FAIL_NULL(mi);

	bool needs_update = mi->dirty;

	if (mi->array_update_list.in_list()) {
		return;
	}

	if (!needs_update && mi->skeleton.is_valid()) {
		Skeleton *sk = skeleton_owner.get_or_null(mi->skeleton);
		if (sk && sk->version != mi->skeleton_version) {
			needs_update = true;
		}
	}

	if (needs_update) {
		dirty_mesh_instance_arrays.add(&mi->array_update_list);
	}
}

void MeshStorage::mesh_instance_set_canvas_item_transform(RID p_mesh_instance, const Transform2D &p_transform) {
	MeshInstance *mi = mesh_instance_owner.get_or_null(p_mesh_instance);
	ERR_FAIL_NULL(mi);

	mi->canvas_item_transform_2d = p_transform;
}

void MeshStorage::_blend_shape_bind_mesh_instance_buffer(MeshInstance *p_mi, uint32_t p_surface) {
}

void MeshStorage::_compute_skeleton_2d(MeshInstance *p_mi, Skeleton *p_sk, uint32_t p_surface) {
	ERR_FAIL_NULL(p_mi);
	ERR_FAIL_NULL(p_sk);

	Mesh::Surface *s = p_mi->mesh->surfaces[p_surface];
	MeshInstance::Surface &mis = p_mi->surfaces[p_surface];

	if (s->uncompressed_buffer.is_empty()) {
		if (GLES1_CONFIG->support_vbo && s->vertex_buffer != 0) {
			s->uncompressed_buffer = GLES1::Utilities::get_singleton()->buffer_get_data(GL_ARRAY_BUFFER, s->vertex_buffer, s->vertex_buffer_size);
		} else {
			s->uncompressed_buffer = s->vertex_buffer_fallback;
		}
	}
	if (s->skin_data_cache.is_empty()) {
		if (GLES1_CONFIG->support_vbo && s->skin_buffer != 0) {
			s->skin_data_cache = GLES1::Utilities::get_singleton()->buffer_get_data(GL_ARRAY_BUFFER, s->skin_buffer, s->skin_buffer_size);
		} else {
			s->skin_data_cache = s->skin_buffer_fallback;
		}
	}

	if (s->uncompressed_buffer.is_empty() || s->skin_data_cache.is_empty() || s->vertex_count == 0) {
		return;
	}

	const bool use_8_weights = mis.format_cache & RS::ARRAY_FLAG_USE_8_BONE_WEIGHTS;
	const uint32_t vertex_count = s->vertex_count;
	const uint32_t dst_vertex_stride = mis.vertex_stride_cache;
	const uint32_t src_vertex_stride = s->uncompressed_buffer.size() / vertex_count;
	const uint32_t skin_stride = s->skin_data_cache.size() / vertex_count;
	const uint32_t required_bytes = vertex_count * dst_vertex_stride;

	const bool use_vbo_dst = GLES1_CONFIG->support_vbo && mis.vertex_buffer != 0;
	uint8_t *RESTRICT v_w = nullptr;

	if (use_vbo_dst) {
		if (unlikely(mis.skinning_scratch_buffer.size() != required_bytes)) {
			mis.skinning_scratch_buffer.resize(required_bytes);
		}
		v_w = mis.skinning_scratch_buffer.ptr();
	} else {
		if (unlikely((uint32_t)mis.vertex_buffer_fallback.size() != required_bytes)) {
			mis.vertex_buffer_fallback.resize(required_bytes);
		}
		v_w = mis.vertex_buffer_fallback.ptrw();
	}

	const uint8_t *RESTRICT v_r = s->uncompressed_buffer.ptr();
	const uint8_t *RESTRICT s_r = s->skin_data_cache.ptr();
	const float *RESTRICT bone_data = p_sk->data.ptr();

	const Transform2D inv_canvas_xform = p_mi->canvas_item_transform_2d.affine_inverse();
	const Transform2D skeleton_matrix = inv_canvas_xform * p_sk->base_transform_2d;
	const Transform2D inverse_matrix = skeleton_matrix.affine_inverse();

	// Pre-compute final 2D bone matrices once per surface
	const int bone_count = p_sk->size;
	const int bone_floats = p_sk->use_2d ? 8 : 12;
	if (skeleton_bone_2d_scratch.size() < (uint32_t)bone_count) {
		skeleton_bone_2d_scratch.resize(bone_count);
	}
	Transform2D *RESTRICT precomputed_bones = skeleton_bone_2d_scratch.ptr();

	for (int b = 0; b < bone_count; b++) {
		const float *b_ptr = bone_data + b * bone_floats;
		Transform2D b_xform;
		b_xform.columns[0][0] = b_ptr[0];
		b_xform.columns[1][0] = b_ptr[1];
		b_xform.columns[2][0] = b_ptr[3];
		b_xform.columns[0][1] = b_ptr[4];
		b_xform.columns[1][1] = b_ptr[5];
		b_xform.columns[2][1] = b_ptr[7];
		precomputed_bones[b] = skeleton_matrix * b_xform * inverse_matrix;
	}

	const int weight_count = use_8_weights ? 8 : 4;
	const uint32_t weights_byte_offset = weight_count * sizeof(uint16_t);

	for (uint32_t i = 0; i < vertex_count; i++) {
		const uint8_t *p32 = v_r + i * src_vertex_stride;
		const Vector2 src_pos(
			unaligned_read<float>(p32 + 0),
			unaligned_read<float>(p32 + 4)
		);

		const uint8_t *bones_ptr = s_r + i * skin_stride;
		const uint8_t *weights_ptr = bones_ptr + weights_byte_offset;

		Vector2 dst_pos;
		float total_weight = 0.0f;

		for (int k = 0; k < weight_count; k++) {
			const uint16_t weight_val = unaligned_read<uint16_t>(weights_ptr + k * sizeof(uint16_t));
			if (weight_val == 0) {
				continue;
			}
			const uint16_t bone_idx = unaligned_read<uint16_t>(bones_ptr + k * sizeof(uint16_t));
			if (unlikely(bone_idx >= (uint16_t)bone_count)) {
				continue;
			}

			const float w = weight_val * (1.0f / 65535.0f);
			total_weight += w;
			dst_pos += precomputed_bones[bone_idx].xform(src_pos) * w;
		}

		if (total_weight < 0.01f) {
			dst_pos = src_pos;
		} else {
			dst_pos /= total_weight;
		}

		uint8_t *w32 = v_w + i * dst_vertex_stride;
		unaligned_write<float>(w32 + 0, dst_pos.x);
		unaligned_write<float>(w32 + 4, dst_pos.y);

		if (src_vertex_stride > 8 && dst_vertex_stride >= src_vertex_stride) {
			memcpy(w32 + 8, p32 + 8, src_vertex_stride - 8);
		}
	}

	if (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) {
		_convert_floats_to_fixed_inplace(v_w, required_bytes / sizeof(float));
	}

	if (use_vbo_dst) {
		glBindBuffer(GL_ARRAY_BUFFER, mis.vertex_buffer);
		GLES1::Utilities::get_singleton()->buffer_update_data(
			GL_ARRAY_BUFFER,
			mis.vertex_buffer,
			0,
			required_bytes,
			v_w
		);
		GL_CHECK_ERROR("GLES1::MeshStorage::_compute_skeleton_2d: buffer_update_data");
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		GL_CHECK_ERROR("GLES1::MeshStorage::_compute_skeleton_2d: glBindBuffer");
	}
}

void MeshStorage::_compute_blend_shapes_3d(MeshInstance *p_mi, uint32_t p_surface, float p_base_weight, bool p_upload_to_gpu) {
	ERR_FAIL_NULL(p_mi);
	ERR_FAIL_NULL(p_mi->mesh);

	Mesh::Surface *s = p_mi->mesh->surfaces[p_surface];
	MeshInstance::Surface &mis = p_mi->surfaces[p_surface];

	if (s->uncompressed_buffer.is_empty()) {
		if (GLES1_CONFIG->support_vbo && s->vertex_buffer != 0) {
			s->uncompressed_buffer = GLES1::Utilities::get_singleton()->buffer_get_data(GL_ARRAY_BUFFER, s->vertex_buffer, s->vertex_buffer_size);
		} else {
			s->uncompressed_buffer = s->vertex_buffer_fallback;
		}
	}

	if (
		s->uncompressed_buffer.is_empty() ||
		s->uncompressed_blend_shape_buffer.is_empty() ||
		s->vertex_count == 0
	) {
		return;
	}

	const uint32_t vertex_count = s->vertex_count;
	const uint32_t dst_vertex_stride = mis.vertex_stride_cache;
	const uint32_t src_vertex_stride = s->uncompressed_buffer.size() / vertex_count;
	const uint32_t required_bytes = vertex_count * dst_vertex_stride;
	const uint32_t shape_bytes = vertex_count * src_vertex_stride;
	if (shape_bytes == 0) {
		return;
	}

	const uint32_t avail_shapes = s->uncompressed_blend_shape_buffer.size() / shape_bytes;
	const uint32_t blend_count = MIN(MIN(p_mi->mesh->blend_shape_count, (uint32_t)p_mi->blend_weights.size()), avail_shapes);
	if (blend_count == 0) {
		return;
	}

	const bool use_vbo_dst = GLES1_CONFIG->support_vbo && mis.vertex_buffer != 0;
	uint8_t *RESTRICT v_w = nullptr;

	if (use_vbo_dst) {
		if (unlikely(mis.skinning_scratch_buffer.size() != required_bytes)) {
			mis.skinning_scratch_buffer.resize(required_bytes);
		}
		v_w = mis.skinning_scratch_buffer.ptr();
	} else {
		if (unlikely((uint32_t)mis.vertex_buffer_fallback.size() != required_bytes)) {
			mis.vertex_buffer_fallback.resize(required_bytes);
		}
		v_w = mis.vertex_buffer_fallback.ptrw();
	}

	const bool has_normal = (mis.format_cache & RS::ARRAY_FORMAT_NORMAL) != 0;
	const bool has_tangent = (mis.format_cache & RS::ARRAY_FORMAT_TANGENT) != 0;
	const uint32_t tang_offset = has_normal ? 24 : 12;

	const uint8_t *RESTRICT base_r = s->uncompressed_buffer.ptr();
	const uint8_t *RESTRICT bs_base_r = s->uncompressed_blend_shape_buffer.ptr();
	const float *RESTRICT weights = p_mi->blend_weights.ptr();

	for (uint32_t i = 0; i < vertex_count; i++) {
		const uint8_t *p32 = base_r + i * src_vertex_stride;

		Vector3 dst_pos(
			unaligned_read<float>(p32 + 0) * p_base_weight,
			unaligned_read<float>(p32 + 4) * p_base_weight,
			unaligned_read<float>(p32 + 8) * p_base_weight
		);

		Vector3 dst_norm;
		if (has_normal) {
			dst_norm = Vector3(
				unaligned_read<float>(p32 + 12) * p_base_weight,
				unaligned_read<float>(p32 + 16) * p_base_weight,
				unaligned_read<float>(p32 + 20) * p_base_weight
			);
		}

		Vector3 dst_tang;
		float dst_binorm_sign = 1.0f;
		if (has_tangent) {
			dst_tang = Vector3(
				unaligned_read<float>(p32 + tang_offset + 0) * p_base_weight,
				unaligned_read<float>(p32 + tang_offset + 4) * p_base_weight,
				unaligned_read<float>(p32 + tang_offset + 8) * p_base_weight
			);
			dst_binorm_sign = unaligned_read<float>(p32 + tang_offset + 12);
		}

		for (uint32_t bs = 0; bs < blend_count; bs++) {
			const float w = weights[bs];
			if (w == 0.0f) {
				continue;
			}
			const uint8_t *b32 = bs_base_r + (bs * shape_bytes) + (i * src_vertex_stride);
			dst_pos.x += unaligned_read<float>(b32 + 0) * w;
			dst_pos.y += unaligned_read<float>(b32 + 4) * w;
			dst_pos.z += unaligned_read<float>(b32 + 8) * w;

			if (has_normal) {
				dst_norm.x += unaligned_read<float>(b32 + 12) * w;
				dst_norm.y += unaligned_read<float>(b32 + 16) * w;
				dst_norm.z += unaligned_read<float>(b32 + 20) * w;
			}

			if (has_tangent) {
				dst_tang.x += unaligned_read<float>(b32 + tang_offset + 0) * w;
				dst_tang.y += unaligned_read<float>(b32 + tang_offset + 4) * w;
				dst_tang.z += unaligned_read<float>(b32 + tang_offset + 8) * w;
			}
		}

		if (has_normal) {
			const float len_sq = dst_norm.length_squared();
			if (len_sq > 0.0f) {
				dst_norm *= (1.0f / Math::sqrt(len_sq));
			}
		}

		if (has_tangent) {
			const float len_sq = dst_tang.length_squared();
			if (len_sq > 0.0f) {
				dst_tang *= (1.0f / Math::sqrt(len_sq));
			}
		}

		uint8_t *w32 = v_w + i * dst_vertex_stride;
		unaligned_write<float>(w32 + 0, dst_pos.x);
		unaligned_write<float>(w32 + 4, dst_pos.y);
		unaligned_write<float>(w32 + 8, dst_pos.z);

		uint32_t current_offset = 12;
		if (has_normal) {
			unaligned_write<float>(w32 + current_offset + 0, dst_norm.x);
			unaligned_write<float>(w32 + current_offset + 4, dst_norm.y);
			unaligned_write<float>(w32 + current_offset + 8, dst_norm.z);
			current_offset += 12;
		}
		if (has_tangent) {
			unaligned_write<float>(w32 + current_offset + 0, dst_tang.x);
			unaligned_write<float>(w32 + current_offset + 4, dst_tang.y);
			unaligned_write<float>(w32 + current_offset + 8, dst_tang.z);
			unaligned_write<float>(w32 + current_offset + 12, dst_binorm_sign);
			current_offset += 16;
		}

		if (src_vertex_stride > current_offset && dst_vertex_stride >= src_vertex_stride) {
			memcpy(w32 + current_offset, p32 + current_offset, src_vertex_stride - current_offset);
		}
	}

	if (p_upload_to_gpu && GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) {
		_convert_floats_to_fixed_inplace(v_w, required_bytes / sizeof(float));
	}

	if (p_upload_to_gpu && use_vbo_dst) {
		glBindBuffer(GL_ARRAY_BUFFER, mis.vertex_buffer);
		GLES1::Utilities::get_singleton()->buffer_update_data(
			GL_ARRAY_BUFFER,
			mis.vertex_buffer,
			0,
			required_bytes,
			v_w
		);
		GL_CHECK_ERROR("GLES1::MeshStorage::_compute_blend_shapes_3d: buffer_update_data");
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		GL_CHECK_ERROR("GLES1::MeshStorage::_compute_blend_shapes_3d: glBindBuffer");
	}
}

void MeshStorage::_compute_skeleton_3d(MeshInstance *p_mi, Skeleton *p_sk, uint32_t p_surface, const uint8_t *p_src_vertices) {
	ERR_FAIL_NULL(p_mi);
	ERR_FAIL_NULL(p_sk);

	Mesh::Surface *s = p_mi->mesh->surfaces[p_surface];
	MeshInstance::Surface &mis = p_mi->surfaces[p_surface];

	if (!p_src_vertices && s->uncompressed_buffer.is_empty()) {
		if (GLES1_CONFIG->support_vbo && s->vertex_buffer != 0) {
			s->uncompressed_buffer = GLES1::Utilities::get_singleton()->buffer_get_data(GL_ARRAY_BUFFER, s->vertex_buffer, s->vertex_buffer_size);
		} else {
			s->uncompressed_buffer = s->vertex_buffer_fallback;
		}
	}
	if (s->skin_data_cache.is_empty()) {
		if (GLES1_CONFIG->support_vbo && s->skin_buffer != 0) {
			s->skin_data_cache = GLES1::Utilities::get_singleton()->buffer_get_data(GL_ARRAY_BUFFER, s->skin_buffer, s->skin_buffer_size);
		} else {
			s->skin_data_cache = s->skin_buffer_fallback;
		}
	}

	if (
		(!p_src_vertices && s->uncompressed_buffer.is_empty()) ||
		s->skin_data_cache.is_empty() ||
		s->vertex_count == 0
	) {
		return;
	}

	const bool use_8_weights = mis.format_cache & RS::ARRAY_FLAG_USE_8_BONE_WEIGHTS;
	const bool has_normal = mis.format_cache & RS::ARRAY_FORMAT_NORMAL;
	const bool has_tangent = mis.format_cache & RS::ARRAY_FORMAT_TANGENT;

	const uint32_t vertex_count = s->vertex_count;
	const uint32_t dst_vertex_stride = mis.vertex_stride_cache;
	const uint32_t src_vertex_stride = p_src_vertices ? dst_vertex_stride : (s->uncompressed_buffer.size() / vertex_count);
	const uint32_t skin_stride = s->skin_data_cache.size() / vertex_count;
	const uint32_t required_bytes = vertex_count * dst_vertex_stride;

	const bool use_vbo_dst = GLES1_CONFIG->support_vbo && mis.vertex_buffer != 0;
	uint8_t *v_w = nullptr;

	if (use_vbo_dst) {
		if (unlikely(mis.skinning_scratch_buffer.size() != required_bytes)) {
			mis.skinning_scratch_buffer.resize(required_bytes);
		}
		v_w = mis.skinning_scratch_buffer.ptr();
	} else {
		if (unlikely((uint32_t)mis.vertex_buffer_fallback.size() != required_bytes)) {
			mis.vertex_buffer_fallback.resize(required_bytes);
		}
		v_w = mis.vertex_buffer_fallback.ptrw();
	}

	const uint8_t *v_r = p_src_vertices ? p_src_vertices : s->uncompressed_buffer.ptr();
	const uint8_t *RESTRICT s_r = s->skin_data_cache.ptr();
	const float *RESTRICT bone_data = p_sk->data.ptr();

	// Pre-unpack 3D bone transforms and normal cofactor bases into SoA streams
	const int bone_count = p_sk->size;
	LocalVector<Transform3D> &bone_xform_stream = skeleton_bone_3d_soa.get_stream<0>();
	LocalVector<Basis> &bone_cofactor_stream = skeleton_bone_3d_soa.get_stream<1>();

	if (bone_xform_stream.size() < (uint32_t)bone_count) {
		bone_xform_stream.resize(bone_count);
		bone_cofactor_stream.resize(bone_count);
	}

	Transform3D *RESTRICT bone_xforms = bone_xform_stream.ptr();
	Basis *RESTRICT bone_cofactors = bone_cofactor_stream.ptr();

	for (int b = 0; b < bone_count; b++) {
		const float *b_ptr = bone_data + b * 12;
		Transform3D b_xform;
		b_xform.basis.rows[0][0] = b_ptr[0];
		b_xform.basis.rows[0][1] = b_ptr[1];
		b_xform.basis.rows[0][2] = b_ptr[2];
		b_xform.origin.x = b_ptr[3];
		b_xform.basis.rows[1][0] = b_ptr[4];
		b_xform.basis.rows[1][1] = b_ptr[5];
		b_xform.basis.rows[1][2] = b_ptr[6];
		b_xform.origin.y = b_ptr[7];
		b_xform.basis.rows[2][0] = b_ptr[8];
		b_xform.basis.rows[2][1] = b_ptr[9];
		b_xform.basis.rows[2][2] = b_ptr[10];
		b_xform.origin.z = b_ptr[11];

		bone_xforms[b] = b_xform;
		if (has_normal || has_tangent) {
			Basis cofactor;
			cofactor.set_column(0, b_xform.basis.get_column(1).cross(b_xform.basis.get_column(2)));
			cofactor.set_column(1, b_xform.basis.get_column(2).cross(b_xform.basis.get_column(0)));
			cofactor.set_column(2, b_xform.basis.get_column(0).cross(b_xform.basis.get_column(1)));
			bone_cofactors[b] = cofactor;
		}
	}

	const int weight_count = use_8_weights ? 8 : 4;
	const uint32_t weights_byte_offset = weight_count * sizeof(uint16_t);

	for (uint32_t i = 0; i < vertex_count; i++) {
		const uint8_t *p32 = v_r + i * src_vertex_stride;

		const Vector3 src_pos(
			unaligned_read<float>(p32 + 0),
			unaligned_read<float>(p32 + 4),
			unaligned_read<float>(p32 + 8)
		);

		Vector3 src_norm;
		if (has_normal) {
			src_norm = Vector3(
				unaligned_read<float>(p32 + 12),
				unaligned_read<float>(p32 + 16),
				unaligned_read<float>(p32 + 20)
			);
		}

		Vector3 src_tang;
		float src_binorm_sign = 1.0f;
		if (has_tangent) {
			const uint32_t tang_offset = has_normal ? 24 : 12;
			src_tang = Vector3(
				unaligned_read<float>(p32 + tang_offset + 0),
				unaligned_read<float>(p32 + tang_offset + 4),
				unaligned_read<float>(p32 + tang_offset + 8)
			);
			src_binorm_sign = unaligned_read<float>(p32 + tang_offset + 12);
		}

		const uint8_t *bones_ptr = s_r + i * skin_stride;
		const uint8_t *weights_ptr = bones_ptr + weights_byte_offset;

		Vector3 dst_pos;
		Vector3 dst_norm;
		Vector3 dst_tang;
		float total_weight = 0.0f;

		for (int k = 0; k < weight_count; k++) {
			const uint16_t weight_val = unaligned_read<uint16_t>(weights_ptr + k * sizeof(uint16_t));
			if (weight_val == 0) {
				continue;
			}

			const uint16_t bone_idx = unaligned_read<uint16_t>(bones_ptr + k * sizeof(uint16_t));
			if (unlikely(bone_idx >= (uint16_t)bone_count)) {
				continue;
			}

			const float w = weight_val * (1.0f / 65535.0f);
			total_weight += w;

			const Transform3D &b_xform = bone_xforms[bone_idx];
			dst_pos += b_xform.xform(src_pos) * w;

			if (has_normal || has_tangent) {
				const Basis &b_cofactor = bone_cofactors[bone_idx];
				if (has_normal) {
					dst_norm += b_cofactor.xform(src_norm) * w;
				}
				if (has_tangent) {
					dst_tang += b_cofactor.xform(src_tang) * w;
				}
			}
		}

		if (total_weight < 0.01f) {
			dst_pos = src_pos;
			dst_norm = src_norm;
			dst_tang = src_tang;
		} else {
			dst_pos /= total_weight;
			if (has_normal) {
				dst_norm = (dst_norm / total_weight).normalized();
			}
			if (has_tangent) {
				dst_tang = (dst_tang / total_weight).normalized();
			}
		}

		uint8_t *w32 = v_w + i * dst_vertex_stride;

		unaligned_write<float>(w32 + 0, dst_pos.x);
		unaligned_write<float>(w32 + 4, dst_pos.y);
		unaligned_write<float>(w32 + 8, dst_pos.z);

		uint32_t current_offset = 12;
		if (has_normal) {
			unaligned_write<float>(w32 + current_offset + 0, dst_norm.x);
			unaligned_write<float>(w32 + current_offset + 4, dst_norm.y);
			unaligned_write<float>(w32 + current_offset + 8, dst_norm.z);
			current_offset += 12;
		}
		if (has_tangent) {
			unaligned_write<float>(w32 + current_offset + 0, dst_tang.x);
			unaligned_write<float>(w32 + current_offset + 4, dst_tang.y);
			unaligned_write<float>(w32 + current_offset + 8, dst_tang.z);
			unaligned_write<float>(w32 + current_offset + 12, src_binorm_sign);
			current_offset += 16;
		}

		if (src_vertex_stride > current_offset && dst_vertex_stride >= src_vertex_stride) {
			memcpy(w32 + current_offset, p32 + current_offset, src_vertex_stride - current_offset);
		}
	}

	if (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) {
		_convert_floats_to_fixed_inplace(v_w, required_bytes / sizeof(float));
	}

	if (use_vbo_dst) {
		glBindBuffer(GL_ARRAY_BUFFER, mis.vertex_buffer);
		GLES1::Utilities::get_singleton()->buffer_update_data(
			GL_ARRAY_BUFFER,
			mis.vertex_buffer,
			0,
			required_bytes,
			v_w
		);
		GL_CHECK_ERROR("GLES1::MeshStorage::_compute_skeleton_3d: buffer_update_data");
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		GL_CHECK_ERROR("GLES1::MeshStorage::_compute_skeleton_3d: glBindBuffer");
	}
}

void MeshStorage::_update_mesh_instance_surface_2d(MeshInstance *p_mi, Skeleton *p_sk, uint32_t p_surface, float p_base_weight) {
	bool can_use_skeleton = (
		p_sk != nullptr &&
		p_sk->use_2d &&
		(p_mi->surfaces[p_surface].format_cache & RS::ARRAY_FORMAT_BONES)
	);

	if (can_use_skeleton) {
		_compute_skeleton_2d(p_mi, p_sk, p_surface);
	}
}

void MeshStorage::_update_mesh_instance_surface_3d(MeshInstance *p_mi, Skeleton *p_sk, uint32_t p_surface, float p_base_weight) {
	const bool has_blend_shapes = (
		p_mi->mesh != nullptr &&
		p_mi->mesh->blend_shape_count > 0 &&
		!p_mi->mesh->surfaces[p_surface]->uncompressed_blend_shape_buffer.is_empty()
	);
	const bool can_use_skeleton = (
		p_sk != nullptr &&
		!p_sk->use_2d &&
		(p_mi->surfaces[p_surface].format_cache & RS::ARRAY_FORMAT_BONES)
	);

	if (has_blend_shapes) {
		_compute_blend_shapes_3d(p_mi, p_surface, p_base_weight, !can_use_skeleton);
	}

	if (can_use_skeleton) {
		const bool use_vbo_dst = GLES1_CONFIG->support_vbo && p_mi->surfaces[p_surface].vertex_buffer != 0;
		uint8_t *src_verts = nullptr;

		if (has_blend_shapes) {
			if (use_vbo_dst) {
				src_verts = p_mi->surfaces[p_surface].skinning_scratch_buffer.ptr();
			} else {
				src_verts = const_cast<uint8_t *>(p_mi->surfaces[p_surface].vertex_buffer_fallback.ptr());
			}
		}
		_compute_skeleton_3d(p_mi, p_sk, p_surface, src_verts);
	}
}

void MeshStorage::update_mesh_instances() {
	if (dirty_mesh_instance_arrays.first() == nullptr) {
		return;
	}

	GLint prev_array_buffer = 0;
	if (GLES1_CONFIG->support_vbo && GLES1_CONFIG->support_state_queries) {
		glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_array_buffer);
		GL_CHECK_ERROR("GLES1::MeshStorage::update_mesh_instances: glGetIntegerv GL_ARRAY_BUFFER_BINDING");
	}

	while (dirty_mesh_instance_arrays.first()) {
		MeshInstance *mi = dirty_mesh_instance_arrays.first()->self();
		Skeleton *sk = skeleton_owner.get_or_null(mi->skeleton);

		float base_weight = 1.0f;
		if (mi->surfaces.size() && mi->mesh && mi->mesh->blend_shape_count && mi->mesh->blend_shape_mode == RS::BLEND_SHAPE_MODE_NORMALIZED) {
			for (uint32_t i = 0; i < mi->mesh->blend_shape_count; i++) {
				base_weight -= mi->blend_weights[i];
			}
		}

		for (uint32_t i = 0; i < mi->surfaces.size(); i++) {
			if (mi->surfaces[i].vertex_buffer == 0 && mi->surfaces[i].vertex_buffer_fallback.is_empty()) {
				continue;
			}

			if (mi->surfaces[i].format_cache & RS::ARRAY_FLAG_USE_2D_VERTICES) {
				_update_mesh_instance_surface_2d(mi, sk, i, base_weight);
			} else {
				_update_mesh_instance_surface_3d(mi, sk, i, base_weight);
			}
		}

		mi->dirty = false;
		if (sk) {
			mi->skeleton_version = sk->version;
		}
		dirty_mesh_instance_arrays.remove(&mi->array_update_list);
	}

	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, prev_array_buffer);
		GL_CHECK_ERROR("GLES1::MeshStorage::update_mesh_instances: restore GL_ARRAY_BUFFER");
	}
}

/* MULTIMESH API */

RID MeshStorage::_multimesh_allocate() {
	return multimesh_owner.allocate_rid();
}

void MeshStorage::_multimesh_initialize(RID p_rid) {
	multimesh_owner.initialize_rid(p_rid, MultiMesh());
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_rid);
	ERR_FAIL_NULL(multimesh);
	multimesh->buffer = 0;

	if (GLES1_CONFIG->support_vbo) {
		// Create a backing GL buffer just in case it's used for 3D later.
		glGenBuffers(1, &multimesh->buffer);
	}

	if (multimesh->buffer != 0) {
		GLint prev_array_buffer = 0;
		if (GLES1_CONFIG->support_state_queries) {
			glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_array_buffer);
		}

		// Pre-register empty size to tracking cache
		glBindBuffer(GL_ARRAY_BUFFER, multimesh->buffer);
		GLES1::Utilities::get_singleton()->buffer_allocate_data(GL_ARRAY_BUFFER, multimesh->buffer, 0, nullptr, GL_DYNAMIC_DRAW, "MultiMesh buffer");

		glBindBuffer(GL_ARRAY_BUFFER, prev_array_buffer);
	} else {
#if defined(DEBUG_ENABLED) || defined(TOOLS_ENABLED)
		WARN_PRINT_ONCE("GLES1: Failed to generate MultiMesh buffer. Using client memory fallback.");
#endif
	}
}

void MeshStorage::_multimesh_free(RID p_rid) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_rid);
	ERR_FAIL_NULL(multimesh);

	_interpolation_data.notify_free_multimesh(p_rid);
	_update_dirty_multimeshes();
	multimesh_allocate_data(p_rid, 0, RS::MULTIMESH_TRANSFORM_2D);

	if (multimesh) {
		if (multimesh->buffer != 0) {
			GLES1::Utilities::get_singleton()->buffer_free_data(multimesh->buffer);
		}
		if (multimesh->data_cache_dirty_regions) {
			memdelete_arr(multimesh->data_cache_dirty_regions);
		}
		multimesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MULTIMESH);
	}

	multimesh->dependency.deleted_notify(p_rid);
	multimesh_owner.free(p_rid);
}

void MeshStorage::_multimesh_allocate_data(RID p_multimesh, int p_instances, RS::MultimeshTransformFormat p_transform_format, bool p_use_colors, bool p_use_custom_data, bool p_use_indirect) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);

	multimesh->instances = p_instances;
	multimesh->xform_format = p_transform_format;
	multimesh->uses_colors = p_use_colors;
	multimesh->uses_custom_data = p_use_custom_data;

	int xform_size = (p_transform_format == RS::MULTIMESH_TRANSFORM_3D) ? 12 : 8;
	int color_size = p_use_colors ? 4 : 0;
	int custom_data_size = p_use_custom_data ? 4 : 0;

	multimesh->stride_cache = xform_size + color_size + custom_data_size;
	multimesh->color_offset_cache = xform_size;
	multimesh->custom_data_offset_cache = xform_size + color_size;

	int data_size = multimesh->stride_cache * p_instances;
	multimesh->data_cache.resize(data_size);
	multimesh->data_cache.fill(0);

	if (multimesh->data_cache_dirty_regions) {
		memdelete_arr(multimesh->data_cache_dirty_regions);
		multimesh->data_cache_dirty_regions = nullptr;
	}

	multimesh->buffer_set = false;
	multimesh->buffer_version++;

	// Orphan the VRAM buffer and allocate the correct size
	if (likely(multimesh->buffer != 0)) {
		GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
		GLint prev_array_buffer = 0;
		if (GLES1_CONFIG->support_state_queries) {
			glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_array_buffer);
		}

		glBindBuffer(GL_ARRAY_BUFFER, multimesh->buffer);
		if (!utils->buffer_resize_data(GL_ARRAY_BUFFER, multimesh->buffer, data_size * sizeof(float), nullptr, GL_DYNAMIC_DRAW, "MultiMesh buffer", VRAM_DOMAIN_SCENE_PERSISTENT)) {
			glBindBuffer(GL_ARRAY_BUFFER, 0);
			if (utils->has_buffer_data(multimesh->buffer)) {
				utils->buffer_free_data(multimesh->buffer);
			} else {
				glDeleteBuffers(1, &multimesh->buffer);
			}
			multimesh->buffer = 0;
		}
		GL_CHECK_ERROR("GLES1::MeshStorage::_multimesh_allocate_data: buffer_resize_data");

		glBindBuffer(GL_ARRAY_BUFFER, prev_array_buffer);
	}
}

int MeshStorage::_multimesh_get_instance_count(RID p_multimesh) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, 0);
	return multimesh->instances;
}

void MeshStorage::_multimesh_set_mesh(RID p_multimesh, RID p_mesh) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	if (multimesh->mesh == p_mesh || p_mesh.is_null()) {
		return;
	}
	multimesh->mesh = p_mesh;

	if (multimesh->instances == 0) {
		return;
	}

	if (multimesh->data_cache.size()) {
		_multimesh_mark_all_dirty(multimesh, false, true);
	}
	multimesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MESH);
}

#define MULTIMESH_DIRTY_REGION_SIZE 512

void MeshStorage::_multimesh_make_local(MultiMesh *multimesh) const {

}

void MeshStorage::_multimesh_mark_dirty(MultiMesh *multimesh, int p_index, bool p_aabb) {
	multimesh->buffer_version++;
	if (p_aabb) {
		multimesh->aabb_dirty = true;
	}
	if (!multimesh->dirty) {
		multimesh->dirty_list = multimesh_dirty_list;
		multimesh_dirty_list = multimesh;
		multimesh->dirty = true;
	}
}

void MeshStorage::_multimesh_mark_all_dirty(MultiMesh *multimesh, bool p_data, bool p_aabb) {
	if (p_aabb) {
		multimesh->aabb_dirty = true;
	}
	if (!multimesh->dirty) {
		multimesh->dirty_list = multimesh_dirty_list;
		multimesh_dirty_list = multimesh;
		multimesh->dirty = true;
	}
}

void MeshStorage::_multimesh_re_create_aabb(MultiMesh *multimesh, const float *p_data, int p_instances) {
	ERR_FAIL_COND(multimesh->mesh.is_null());
	if (multimesh->custom_aabb != AABB()) {
		return;
	}
	AABB aabb;
	AABB mesh_aabb = mesh_get_aabb(multimesh->mesh);
	for (int i = 0; i < p_instances; i++) {
		const float *data = p_data + multimesh->stride_cache * i;

		if (unlikely(!data)) {
			continue;
		}

		Transform3D t;
		if (multimesh->xform_format == RS::MULTIMESH_TRANSFORM_3D) {
			t.basis.rows[0][0] = data[0];
			t.basis.rows[0][1] = data[1];
			t.basis.rows[0][2] = data[2];
			t.origin.x = data[3];
			t.basis.rows[1][0] = data[4];
			t.basis.rows[1][1] = data[5];
			t.basis.rows[1][2] = data[6];
			t.origin.y = data[7];
			t.basis.rows[2][0] = data[8];
			t.basis.rows[2][1] = data[9];
			t.basis.rows[2][2] = data[10];
			t.origin.z = data[11];
		} else {
			t.basis.rows[0][0] = data[0];
			t.basis.rows[0][1] = data[1];
			t.origin.x = data[3];
			t.basis.rows[1][0] = data[4];
			t.basis.rows[1][1] = data[5];
			t.origin.y = data[7];
		}

		if (i == 0) {
			aabb = t.xform(mesh_aabb);
		} else {
			aabb.merge_with(t.xform(mesh_aabb));
		}
	}
	multimesh->aabb = aabb;
}

void MeshStorage::_multimesh_instance_set_transform(RID p_multimesh, int p_index, const Transform3D &p_transform) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	ERR_FAIL_INDEX(p_index, multimesh->instances);
	ERR_FAIL_COND(multimesh->xform_format != RS::MULTIMESH_TRANSFORM_3D);

	float *data = multimesh->data_cache.ptrw() + (p_index * multimesh->stride_cache);
	data[0] = p_transform.basis[0][0];
	data[1] = p_transform.basis[0][1];
	data[2] = p_transform.basis[0][2];
	data[3] = p_transform.origin[0];
	data[4] = p_transform.basis[1][0];
	data[5] = p_transform.basis[1][1];
	data[6] = p_transform.basis[1][2];
	data[7] = p_transform.origin[1];
	data[8] = p_transform.basis[2][0];
	data[9] = p_transform.basis[2][1];
	data[10] = p_transform.basis[2][2];
	data[11] = p_transform.origin[2];

	_multimesh_mark_dirty(multimesh, p_index, true);
}

void MeshStorage::_multimesh_instance_set_transform_2d(RID p_multimesh, int p_index, const Transform2D &p_transform) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	ERR_FAIL_INDEX(p_index, multimesh->instances);
	ERR_FAIL_COND(multimesh->xform_format != RS::MULTIMESH_TRANSFORM_2D);

	_multimesh_make_local(multimesh);

	float *w = multimesh->data_cache.ptrw();
	ERR_FAIL_NULL(w);

	float *dataptr = w + p_index * multimesh->stride_cache;
	ERR_FAIL_NULL(dataptr);

	dataptr[0] = p_transform.columns[0][0];
	dataptr[1] = p_transform.columns[1][0];
	dataptr[2] = 0.0f;
	dataptr[3] = p_transform.columns[2][0];
	dataptr[4] = p_transform.columns[0][1];
	dataptr[5] = p_transform.columns[1][1];
	dataptr[6] = 0.0f;
	dataptr[7] = p_transform.columns[2][1];

	_multimesh_mark_dirty(multimesh, p_index, true);
}

void MeshStorage::_multimesh_instance_set_color(RID p_multimesh, int p_index, const Color &p_color) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	ERR_FAIL_INDEX(p_index, multimesh->instances);
	ERR_FAIL_COND(!multimesh->uses_colors);

	float *data = multimesh->data_cache.ptrw() + (p_index * multimesh->stride_cache) + multimesh->color_offset_cache;
	ERR_FAIL_NULL(data);

	data[0] = p_color.r;
	data[1] = p_color.g;
	data[2] = p_color.b;
	data[3] = p_color.a;

	_multimesh_mark_dirty(multimesh, p_index, true);
}

void MeshStorage::_multimesh_instance_set_custom_data(RID p_multimesh, int p_index, const Color &p_color) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	ERR_FAIL_INDEX(p_index, multimesh->instances);
	ERR_FAIL_COND(!multimesh->uses_custom_data);

	float *data = multimesh->data_cache.ptrw() + (p_index * multimesh->stride_cache) + multimesh->custom_data_offset_cache;
	ERR_FAIL_NULL(data);

	data[0] = p_color.r;
	data[1] = p_color.g;
	data[2] = p_color.b;
	data[3] = p_color.a;

	_multimesh_mark_dirty(multimesh, p_index, true);
}

RID MeshStorage::_multimesh_get_mesh(RID p_multimesh) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, RID());
	return multimesh->mesh;
}

void MeshStorage::_multimesh_set_custom_aabb(RID p_multimesh, const AABB &p_aabb) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	multimesh->custom_aabb = p_aabb;
	multimesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_AABB);
}

AABB MeshStorage::_multimesh_get_custom_aabb(RID p_multimesh) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, AABB());
	return multimesh->custom_aabb;
}

AABB MeshStorage::_multimesh_get_aabb(RID p_multimesh) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, AABB());

	if (multimesh->custom_aabb != AABB()) {
		return multimesh->custom_aabb;
	}

	if (multimesh->aabb_dirty) {
		_update_dirty_multimeshes();
	}

	return multimesh->aabb;
}

Transform3D MeshStorage::_multimesh_instance_get_transform(RID p_multimesh, int p_index) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, Transform3D());
	ERR_FAIL_INDEX_V(p_index, multimesh->instances, Transform3D());
	ERR_FAIL_COND_V(multimesh->xform_format != RS::MULTIMESH_TRANSFORM_3D, Transform3D());

	const float *data = multimesh->data_cache.ptr() + (p_index * multimesh->stride_cache);
	ERR_FAIL_NULL_V(data, Transform3D());

	Transform3D t;
	t.basis[0][0] = data[0];
	t.basis[0][1] = data[1];
	t.basis[0][2] = data[2];
	t.origin[0] = data[3];
	t.basis[1][0] = data[4];
	t.basis[1][1] = data[5];
	t.basis[1][2] = data[6];
	t.origin[1] = data[7];
	t.basis[2][0] = data[8];
	t.basis[2][1] = data[9];
	t.basis[2][2] = data[10];
	t.origin[2] = data[11];
	return t;
}

Transform2D MeshStorage::_multimesh_instance_get_transform_2d(RID p_multimesh, int p_index) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, Transform2D());
	ERR_FAIL_INDEX_V(p_index, multimesh->instances, Transform2D());
	ERR_FAIL_COND_V(multimesh->xform_format != RS::MULTIMESH_TRANSFORM_2D, Transform2D());

	_multimesh_make_local(multimesh);

	const float *r = multimesh->data_cache.ptr();
	ERR_FAIL_NULL_V(r, Transform2D());

	const float *dataptr = r + p_index * multimesh->stride_cache;
	ERR_FAIL_NULL_V(dataptr, Transform2D());

	Transform2D t;
	t.columns[0][0] = dataptr[0];
	t.columns[1][0] = dataptr[1];
	t.columns[2][0] = dataptr[3];
	t.columns[0][1] = dataptr[4];
	t.columns[1][1] = dataptr[5];
	t.columns[2][1] = dataptr[7];

	return t;
}

Color MeshStorage::_multimesh_instance_get_color(RID p_multimesh, int p_index) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, Color());
	ERR_FAIL_INDEX_V(p_index, multimesh->instances, Color());
	ERR_FAIL_COND_V(!multimesh->uses_colors, Color());

	const float *data = multimesh->data_cache.ptr() + (p_index * multimesh->stride_cache) + multimesh->color_offset_cache;
	ERR_FAIL_NULL_V(data, Color());

	return Color(data[0], data[1], data[2], data[3]);
}

Color MeshStorage::_multimesh_instance_get_custom_data(RID p_multimesh, int p_index) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, Color());
	ERR_FAIL_INDEX_V(p_index, multimesh->instances, Color());
	ERR_FAIL_COND_V(!multimesh->uses_custom_data, Color());

	const float *data = multimesh->data_cache.ptr() + (p_index * multimesh->stride_cache) + multimesh->custom_data_offset_cache;
	ERR_FAIL_NULL_V(data, Color());

	return Color(data[0], data[1], data[2], data[3]);
}

void MeshStorage::_multimesh_set_buffer(RID p_multimesh, const Vector<float> &p_buffer) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	multimesh->data_cache = p_buffer;

	// Pipe it to VRAM in case a 3D extension
	// requests hardware instancing
	if (likely(multimesh->buffer != 0)) {
		GLint prev_array_buffer = 0;
		if (GLES1_CONFIG->support_state_queries) {
			glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_array_buffer);
		}

		glBindBuffer(GL_ARRAY_BUFFER, multimesh->buffer);
		GLES1::Utilities::get_singleton()->buffer_update_data(
			GL_ARRAY_BUFFER,
			multimesh->buffer,
			0,
			p_buffer.size() * sizeof(float),
			p_buffer.ptr()
		);
		GL_CHECK_ERROR("GLES1::MeshStorage::_multimesh_set_buffer: buffer_update_data");

		glBindBuffer(GL_ARRAY_BUFFER, prev_array_buffer);
	}

	multimesh->buffer_set = true;
	multimesh->buffer_version++;

	// Generate the AABB.
	if (multimesh->mesh.is_valid() && multimesh->custom_aabb == AABB()) {
		const float *data = p_buffer.ptr();
		ERR_FAIL_NULL(data);

		_multimesh_re_create_aabb(multimesh, data, multimesh->instances);
		multimesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_AABB);
	}
}

RID MeshStorage::_multimesh_get_command_buffer_rd_rid(RID p_multimesh) const {
	ERR_FAIL_V_MSG(RID(), "GLES1 does not implement indirect multimeshes.");
}

RID MeshStorage::_multimesh_get_buffer_rd_rid(RID p_multimesh) const {
	ERR_FAIL_V_MSG(RID(), "GLES1 does not contain a Rid for the multimesh buffer.");
}

Vector<float> MeshStorage::_multimesh_get_buffer(RID p_multimesh) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, Vector<float>());
	return multimesh->data_cache;
}

void MeshStorage::_multimesh_set_visible_instances(RID p_multimesh, int p_visible) {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL(multimesh);
	multimesh->visible_instances = p_visible;
	multimesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_MULTIMESH_VISIBLE_INSTANCES);
}

int MeshStorage::_multimesh_get_visible_instances(RID p_multimesh) const {
	MultiMesh *multimesh = multimesh_owner.get_or_null(p_multimesh);
	ERR_FAIL_NULL_V(multimesh, 0);
	return multimesh->visible_instances;
}

MeshStorage::MultiMeshInterpolator *MeshStorage::_multimesh_get_interpolator(RID p_multimesh) const {
	return nullptr;
}

void MeshStorage::_update_dirty_multimeshes() {
	while (multimesh_dirty_list) {
		MultiMesh *multimesh = multimesh_dirty_list;

		if (likely(multimesh)) {
			if (multimesh->data_cache.size()) {
				const float *data = multimesh->data_cache.ptr();

				uint32_t visible_instances = multimesh->visible_instances >= 0 ? multimesh->visible_instances : multimesh->instances;

				if (multimesh->aabb_dirty && multimesh->mesh.is_valid()) {
					multimesh->aabb_dirty = false;
					if (multimesh->custom_aabb == AABB()) {
						_multimesh_re_create_aabb(multimesh, data, visible_instances);
						multimesh->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_AABB);
					}
				}
			}

			multimesh_dirty_list = multimesh->dirty_list;
			multimesh->dirty_list = nullptr;
			multimesh->dirty = false;
		}
	}
	multimesh_dirty_list = nullptr;
}

/* SKELETON API */

RID MeshStorage::skeleton_allocate() {
	return skeleton_owner.allocate_rid();
}

void MeshStorage::skeleton_initialize(RID p_rid) {
	skeleton_owner.initialize_rid(p_rid, Skeleton());
}

void MeshStorage::skeleton_free(RID p_rid) {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_rid);
	ERR_FAIL_NULL(skeleton);

	skeleton->dependency.deleted_notify(p_rid);
	skeleton_owner.free(p_rid);
}

void MeshStorage::_skeleton_make_dirty(Skeleton *skeleton) {
	if (!skeleton->dirty) {
		skeleton->dirty = true;
		skeleton->dirty_list = skeleton_dirty_list;
		skeleton_dirty_list = skeleton;
	}
}

void MeshStorage::skeleton_allocate_data(RID p_skeleton, int p_bones, bool p_2d_skeleton) {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);
	ERR_FAIL_NULL(skeleton);
	ERR_FAIL_COND(p_bones < 0);

	if (skeleton->size == p_bones && skeleton->use_2d == p_2d_skeleton) {
		return;
	}

	skeleton->size = p_bones;
	skeleton->use_2d = p_2d_skeleton;

	skeleton->data.clear();

	if (skeleton->size) {
		// Just allocate local memory block.
		// Matrix Palettes or CPU skinner will read directly from it.
		skeleton->data.resize(p_bones * (p_2d_skeleton ? 8 : 12));
		memset(skeleton->data.ptr(), 0, skeleton->data.size() * sizeof(float));

		_skeleton_make_dirty(skeleton);
	}

	skeleton->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_SKELETON_DATA);
}

void MeshStorage::skeleton_set_base_transform_2d(RID p_skeleton, const Transform2D &p_base_transform) {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);

	ERR_FAIL_NULL(skeleton);
	ERR_FAIL_COND(!skeleton->use_2d);

	skeleton->base_transform_2d = p_base_transform;
}

int MeshStorage::skeleton_get_bone_count(RID p_skeleton) const {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);
	ERR_FAIL_NULL_V(skeleton, 0);

	return skeleton->size;
}

void MeshStorage::skeleton_bone_set_transform(RID p_skeleton, int p_bone, const Transform3D &p_transform) {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);

	ERR_FAIL_NULL(skeleton);
	ERR_FAIL_INDEX(p_bone, skeleton->size);
	ERR_FAIL_COND(skeleton->use_2d);

	float *dataptr = skeleton->data.ptr() + p_bone * 12;
	ERR_FAIL_NULL(dataptr);

	dataptr[0] = p_transform.basis.rows[0][0];
	dataptr[1] = p_transform.basis.rows[0][1];
	dataptr[2] = p_transform.basis.rows[0][2];
	dataptr[3] = p_transform.origin.x;
	dataptr[4] = p_transform.basis.rows[1][0];
	dataptr[5] = p_transform.basis.rows[1][1];
	dataptr[6] = p_transform.basis.rows[1][2];
	dataptr[7] = p_transform.origin.y;
	dataptr[8] = p_transform.basis.rows[2][0];
	dataptr[9] = p_transform.basis.rows[2][1];
	dataptr[10] = p_transform.basis.rows[2][2];
	dataptr[11] = p_transform.origin.z;

	_skeleton_make_dirty(skeleton);
}

Transform3D MeshStorage::skeleton_bone_get_transform(RID p_skeleton, int p_bone) const {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);

	ERR_FAIL_NULL_V(skeleton, Transform3D());
	ERR_FAIL_INDEX_V(p_bone, skeleton->size, Transform3D());
	ERR_FAIL_COND_V(skeleton->use_2d, Transform3D());

	const float *dataptr = skeleton->data.ptr() + p_bone * 12;
	ERR_FAIL_NULL_V(dataptr, Transform3D());

	Transform3D t;

	t.basis.rows[0][0] = dataptr[0];
	t.basis.rows[0][1] = dataptr[1];
	t.basis.rows[0][2] = dataptr[2];
	t.origin.x = dataptr[3];
	t.basis.rows[1][0] = dataptr[4];
	t.basis.rows[1][1] = dataptr[5];
	t.basis.rows[1][2] = dataptr[6];
	t.origin.y = dataptr[7];
	t.basis.rows[2][0] = dataptr[8];
	t.basis.rows[2][1] = dataptr[9];
	t.basis.rows[2][2] = dataptr[10];
	t.origin.z = dataptr[11];

	return t;
}

void MeshStorage::skeleton_bone_set_transform_2d(RID p_skeleton, int p_bone, const Transform2D &p_transform) {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);

	ERR_FAIL_NULL(skeleton);
	ERR_FAIL_INDEX(p_bone, skeleton->size);
	ERR_FAIL_COND(!skeleton->use_2d);

	float *dataptr = skeleton->data.ptr() + p_bone * 8;
	ERR_FAIL_NULL(dataptr);

	dataptr[0] = p_transform.columns[0][0];
	dataptr[1] = p_transform.columns[1][0];
	dataptr[2] = 0;
	dataptr[3] = p_transform.columns[2][0];
	dataptr[4] = p_transform.columns[0][1];
	dataptr[5] = p_transform.columns[1][1];
	dataptr[6] = 0;
	dataptr[7] = p_transform.columns[2][1];

	_skeleton_make_dirty(skeleton);
}

Transform2D MeshStorage::skeleton_bone_get_transform_2d(RID p_skeleton, int p_bone) const {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);

	ERR_FAIL_NULL_V(skeleton, Transform2D());
	ERR_FAIL_INDEX_V(p_bone, skeleton->size, Transform2D());
	ERR_FAIL_COND_V(!skeleton->use_2d, Transform2D());

	const float *dataptr = skeleton->data.ptr() + p_bone * 8;
	ERR_FAIL_NULL_V(dataptr, Transform2D());

	Transform2D t;
	t.columns[0][0] = dataptr[0];
	t.columns[1][0] = dataptr[1];
	t.columns[2][0] = dataptr[3];
	t.columns[0][1] = dataptr[4];
	t.columns[1][1] = dataptr[5];
	t.columns[2][1] = dataptr[7];

	return t;
}

void MeshStorage::_update_dirty_skeletons() {
	if (!skeleton_dirty_list) {
		return;
	}

	while (skeleton_dirty_list) {
		Skeleton *skeleton = skeleton_dirty_list;

		skeleton_dirty_list = skeleton->dirty_list;
		skeleton->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_SKELETON_BONES);
		skeleton->version++;
		skeleton->dirty = false;
		skeleton->dirty_list = nullptr;
	}

	skeleton_dirty_list = nullptr;
}

void MeshStorage::skeleton_update_dependency(RID p_skeleton, DependencyTracker *p_instance) {
	Skeleton *skeleton = skeleton_owner.get_or_null(p_skeleton);
	ERR_FAIL_NULL(skeleton);

	p_instance->update_dependency(&skeleton->dependency);
}

#endif // GLES1_ENABLED
