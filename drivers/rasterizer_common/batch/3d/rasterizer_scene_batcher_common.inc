/**************************************************************************/
/*  rasterizer_scene_batcher_common.inc                                   */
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

template <typename T_API>
typename T_API::Scene *RasterizerSceneBatcherCommon<T_API>::get_this() { 
	return static_cast<typename T_API::Scene *>(this); 
}

template <typename T_API>
const typename T_API::Scene *RasterizerSceneBatcherCommon<T_API>::get_this() const { 
	return static_cast<const typename T_API::Scene *>(this); 
}

template <typename T_API>
void RasterizerSceneBatcherCommon<T_API>::batch_constructor() {
	batch_initialize();
}

template <typename T_API>
void RasterizerSceneBatcherCommon<T_API>::batch_initialize() {
	bdata.settings_use_batching = static_cast<bool>(GLOBAL_GET("rendering/batching/use_batching"));
	bdata.settings_dynamic_vertex_limit = static_cast<int>(GLOBAL_GET("rendering/limits/opengl/max_dynamic_vertex_limit"));
	bdata.settings_bri_spatial_cell_size = static_cast<float>(GLOBAL_GET("rendering/limits/opengl/bri_spatial_cell_size"));
	bdata.settings_bri_spatial_cell_inv_size = 1.0f / bdata.settings_bri_spatial_cell_size;
	bdata.settings_max_bri_group_verts = static_cast<uint32_t>(GLOBAL_GET("rendering/limits/opengl/max_bri_group_vertices"));
	bdata.settings_item_reordering_lookahead = 4;
	bdata.settings_use_single_mesh_draw = true;
	bdata.settings_colored_vertex_format_threshold = 0.25f;

	uint32_t threshold_bytes = static_cast<uint32_t>(GLOBAL_GET("rendering/limits/opengl/dynamic_buffer_flush_threshold_kb")) * 1024;

	uint32_t fvf_alignment = sizeof(BatchVertex3DTier4);
	bdata.dynamic_upload_threshold_bytes = threshold_bytes - (threshold_bytes % fvf_alignment);

	bdata.max_batch_draw_call_count = static_cast<uint32_t>(GLOBAL_GET("rendering/limits/opengl/max_batch_draw_call_count"));

	get_this()->batch_get_hardware_limits(bdata.hardware_limits);

	// Clamp per-group BRI vertex cap to the driver's maximum vertices per draw call.
	if (bdata.hardware_limits.max_vertices_per_buffer > 0) {
		bdata.settings_max_bri_group_verts = MIN(bdata.settings_max_bri_group_verts, bdata.hardware_limits.max_vertices_per_buffer);
	}

	const uint32_t max_verts = bdata.hardware_limits.max_vertices_per_buffer;
	const bool ok = (
		bdata.unit_vertices.create(max_verts, sizeof(BatchVertex3DTier4)) &&
		bdata.indices.create(bdata.hardware_limits.max_indices_per_buffer) &&
		bdata.batches.create(256) &&
		bdata.items_joined.create(512) &&
		bdata.item_refs.create(2048) &&
		bdata.sort_items.create(2048)
	);

	bdata.is_initialized = ok;
	if (ok) {
		bdata.unit_vertices.prepare(sizeof(BatchVertex3DTier1));
		bdata.vbo_slot_lookup.reserve(1024);
		bdata.prev_frame_cache_candidates.reserve(512);
		bdata.curr_frame_cache_candidates.reserve(512);
	} else {
		ERR_PRINT_ONCE("GLES Scene Batcher: Failed to allocate staging buffers. Falling back to immediate rendering.");
	}
}

template <typename T_API>
void RasterizerSceneBatcherCommon<T_API>::batch_scene_begin() {
	bdata.reset_scene();
}

template <typename T_API>
void RasterizerSceneBatcherCommon<T_API>::batch_scene_end() {
	bdata.reset_scene();
	bdata.dynamic_upload_accumulator = 0;
	bdata.draw_call_accumulator = 0;
}

template <typename T_API>
template <typename BatcherEnums::PassMode p_pass_mode, class T_SURFACE>
void RasterizerSceneBatcherCommon<T_API>::batch_debugger_record_immediate_pass(T_SURFACE **p_surfaces, int p_count, bool p_replay) {
	if constexpr (p_pass_mode == BatcherEnums::PASS_MODE_COLOR || p_pass_mode == BatcherEnums::PASS_MODE_COLOR_TRANSPARENT) {
		if (!p_replay) {
			batcher_debugger.record_immediate_pass<p_pass_mode, T_SURFACE>(p_surfaces, p_count, RSG::rasterizer->get_frame_number());
		}
	}
}

template <typename T_API>
template <typename BatcherEnums::PassMode p_pass_mode, class T_SURFACE>
void RasterizerSceneBatcherCommon<T_API>::batch_scene_render_items(T_SURFACE **p_surfaces, int p_count, const Transform3D &p_camera_transform, bool p_transparent, bool p_replay) {
	if (p_count <= 0 || !p_surfaces) {
		return;
	}

	// Bypass the batcher entirely and dispatch directly through RSII
	// if staging buffers failed to initialize or batching is disabled.
	if (!bdata.is_initialized || !bdata.settings_use_batching) {
		bdata.pass_mode = p_pass_mode;
		_render_item_state.reset();
		batch_debugger_record_immediate_pass<p_pass_mode>(p_surfaces, p_count, p_replay);
		get_this()->scene_render_items_implementation(p_surfaces, p_count, p_camera_transform, p_transparent);
		return;
	}

	const bool is_debug_capture_pass = (
		!p_replay &&
		(p_pass_mode == BatcherEnums::PASS_MODE_COLOR || p_pass_mode == BatcherEnums::PASS_MODE_COLOR_TRANSPARENT)
	);
	const uint64_t debug_frame_number = is_debug_capture_pass ? RSG::rasterizer->get_frame_number() : 0ULL;
	if (is_debug_capture_pass) {
		batcher_debugger.refresh_settings(debug_frame_number);
	}

	// Only replay if the base pass completed cleanly without client-buffer wraparound
	// and the cached batches and item references are populated.
	if (p_replay && bdata.replay_valid && !bdata.client_buffer_wrapped && bdata.batches.size() > 0 && bdata.item_refs.size() > 0) {
		bdata.pass_mode = p_pass_mode;
		_render_item_state.reset();
		for (uint32_t b = 0; b < (uint32_t)bdata.batches.size(); b++) {
			Batch3D &batch = bdata.batches[b];
			if (batch.num_verts == 0) {
				continue;
			}
			if (
				batch.first_item_ref >= (uint32_t)bdata.item_refs.size() ||
				(batch.first_item_ref + batch.num_item_refs) > (uint32_t)bdata.item_refs.size()
			) {
				continue;
			}

			T_SURFACE *first_surface = static_cast<T_SURFACE *>(bdata.item_refs[batch.first_item_ref].surface);
			if (unlikely(!first_surface)) {
				continue;
			}

			typename T_API::MaterialData *material = get_this()->batch_get_material_data(first_surface);
			RS::PrimitiveType primitive = first_surface->primitive;

			bdata.fvf = batch.fvf;
			_prepare_unit_vertices_for_fvf(batch.fvf, batch.use_quantized_pos);
			_render_item_state.curr_batch = &batch;
			if (unlikely(!get_this()->batch_render_items(material, primitive, batch, p_transparent))) {
				_demote_item_refs_to_bypass<true, T_SURFACE>(batch.first_item_ref, batch.num_item_refs, p_transparent);
			}
		}
		render_bypassed_items<T_SURFACE>(p_transparent);
		return;
	}

	bdata.reset_scene();
	_render_item_state.reset();
	bdata.pass_mode = p_pass_mode;

	// Separate batchable small props from unbatchable meshes
	record_items<T_SURFACE>(p_surfaces, p_count, p_camera_transform, p_transparent);

	// Only sort the items that survived the filter
	if (bdata.sort_items.size() > 0) {
		sort_items(p_transparent);

		// Pack & Render: Build VBOs and fire draw calls
		join_and_flush_sorted_items<p_pass_mode, T_SURFACE>(p_transparent);
	}

	// Draw the unbatchable meshes directly, bypassing the batcher overhead
	render_bypassed_items<T_SURFACE>(p_transparent);
	bdata.replay_valid = !bdata.client_buffer_wrapped;

	if (unlikely(is_debug_capture_pass && batcher_debugger.is_enabled())) {
		batcher_debugger.capture_pass<T_SURFACE>(bdata, p_transparent, debug_frame_number);
	}
}

template <typename T_API>
template <class T_SURFACE>
void RasterizerSceneBatcherCommon<T_API>::record_items(T_SURFACE **p_surfaces, int p_count, const Transform3D &p_camera_transform, bool p_transparent) {
	for (int i = 0; i < p_count; i++) {
		T_SURFACE *surface = p_surfaces[i];
		if (unlikely(!surface || !surface->owner || !surface->owner->data)) {
			continue;
		}
		
		// Skip depth-only pre-pass surfaces during the opaque color pass.
		if (
			bdata.pass_mode == BatcherEnums::PASS_MODE_COLOR &&
			!(surface->flags & T_SURFACE::FLAG_PASS_OPAQUE)
		) {
			continue;
		}
		
		uint32_t base_verts = 0;
		uint32_t base_indices = 0;
		
		// Quickly look up the base vertex count for the mesh complexity threshold.
		get_this()->batch_get_instance_geometry_capacity(surface, base_verts, base_indices);

		if (base_verts == 0) {
			// This happens when primitive topology differs
			// forcing batch break
			continue;
		}

		// Get total verts counts
		uint32_t instances = surface->owner->instance_count >= 0 ? surface->owner->instance_count : 1;
		if (instances == 0) {
			continue;
		}

		// Skeletons cannot be batched. If we find any in the mesh, don't even try.
		bool has_deformation = false;
		if (surface->owner->data->base_type == RS::INSTANCE_MESH) {
			bool has_skel = false;
			if (surface->owner->mesh_instance.is_valid()) {
				typename T_API::MeshInstance *mi = T_API::MeshStorage::get_singleton()->get_mesh_instance(surface->owner->mesh_instance);
				if (mi && mi->skeleton.is_valid()) {
					has_skel = true;
				}
			}
			
			if (has_skel || T_API::MeshStorage::get_singleton()->mesh_get_blend_shape_count(surface->owner->data->base) > 0) {
				has_deformation = true;
			}
		}

		// Some models may have very long AABBs
		// whose length_squared() overflows 32-bit float to INF/NaN and corrupts planar depth
		// or vertex coordinates during software transformation.
		const AABB &aabb = surface->owner->transformed_aabb;
		const bool has_extreme_bounds = (
			!Math::is_finite(aabb.position.x) || !Math::is_finite(aabb.position.y) || !Math::is_finite(aabb.position.z) ||
			!Math::is_finite(aabb.size.x) || !Math::is_finite(aabb.size.y) || !Math::is_finite(aabb.size.z) ||
			Math::abs(aabb.size.x) > 1e6f || Math::abs(aabb.size.y) > 1e6f || Math::abs(aabb.size.z) > 1e6f
		);
		const bool is_particles = (surface->owner->data->base_type == RS::INSTANCE_PARTICLES);
		const bool is_multimesh = (surface->owner->data->base_type == RS::INSTANCE_MULTIMESH);
		const bool is_strip = (
			surface->primitive == RS::PRIMITIVE_TRIANGLE_STRIP ||
			surface->primitive == RS::PRIMITIVE_LINE_STRIP
		);
		const uint32_t surf_flags = get_this()->batch_get_surface_flags(surface);
		const uint64_t current_frame = RSG::rasterizer->get_frame_number();

		if (surface->last_transform_frame != current_frame) {
			// Evaluate dynamic motion once per frame so shadow, depth, and color passes agree.
			// Hold dynamic classification for the cooldown frames after motion stops so
			// fixed-timestep physics objects do not thrash static BRI cache hashes.
			const uint32_t cur_xform_hash = _hash_transform_3d(surface->owner->transform);
			if (surface->prev_frame_transform_hash != 0 && surface->prev_frame_transform_hash != cur_xform_hash) {
				surface->dynamic_cooldown_frames = SceneBatcher3D::DYNAMIC_COOLDOWN_FRAMES;
			} else if (surface->dynamic_cooldown_frames > 0) {
				surface->dynamic_cooldown_frames--;
			}
			surface->is_dynamic_frame = (surface->dynamic_cooldown_frames > 0);
			surface->prev_frame_transform_hash = cur_xform_hash;
			surface->last_transform_frame = current_frame;
		}

		const bool is_dynamic = surface->is_dynamic_frame;
		const bool wants_mpi = _should_use_mpi(base_verts, base_indices, instances, is_multimesh, is_strip, is_dynamic, surf_flags);
		const bool can_use_static_lane = (
			bdata.settings_use_single_mesh_draw &&
			get_this()->batch_can_use_single_mesh_draw(surface)
		);
		const bool wants_static_lane = !wants_mpi && _should_use_static_vbo_loop(base_verts, base_indices, instances, is_multimesh, is_strip, surf_flags);

		// Route deformed meshes, particles, extreme AABBs,
		// or unsupported static-lane candidates to RSII bypass.
		if (
			has_deformation ||
			is_particles ||
			has_extreme_bounds ||
			(wants_static_lane && !can_use_static_lane)
		) {
			const float depth = p_transparent ? get_this()->batch_get_item_depth(surface, p_camera_transform) : 0.0f;
			_bypass_surface(surface, depth, p_transparent);
			continue;
		}

		// This is a small prop. Proceed with tracking.
		BSortItem3D *s = bdata.sort_items.request_with_grow();
		if (unlikely(!s)) {
			ERR_PRINT_ONCE("GLES Scene Batcher: Failed to allocate BSortItem. Demoting remaining surfaces to immediate lane.");
			for (int rem = i; rem < p_count; rem++) {
				T_SURFACE *rem_surface = p_surfaces[rem];
				if (unlikely(!rem_surface || !rem_surface->owner || !rem_surface->owner->data)) {
					continue;
				}
				if (bdata.pass_mode == BatcherEnums::PASS_MODE_COLOR && !(rem_surface->flags & T_SURFACE::FLAG_PASS_OPAQUE)) {
					continue;
				}
				const float rem_depth = p_transparent ? get_this()->batch_get_item_depth(rem_surface, p_camera_transform) : 0.0f;
				_bypass_surface(rem_surface, rem_depth, p_transparent);
			}
			break;
		}

		s->item = (void *)surface;
		s->aabb = surface->owner->transformed_aabb;
		
		// Calculate linear depth
		s->depth = get_this()->batch_get_item_depth(surface, p_camera_transform);

		// Generate a state hash.
		s->state_hash = get_this()->batch_get_state_hash(surface);

		// Compute coarse world-space spatial cell ID
		s->spatial_cell_id = _compute_spatial_cell_id(s->aabb);

		// Compute order-independent paired positional light set hash
		s->light_pair_hash = get_this()->batch_get_light_pair_hash(surface);

		// Get mesh ID
		s->mesh_id = surface->surface ? static_cast<uint32_t>((uintptr_t)surface->surface >> 4) : 0;
		s->surface_index = surface->surface_index;
		s->priority = static_cast<int8_t>(surface->sort.priority);
		s->use_static_vbo_loop = wants_static_lane;
		s->use_mpi = wants_mpi;
		s->is_dynamic = is_dynamic;
	}
}

template <typename T_API>
bool RasterizerSceneBatcherCommon<T_API>::_sort_items_match_3d(const BSortItem3D &p_a, const BSortItem3D &p_b) const {
	if (p_a.priority != p_b.priority) {
		return false;
	}
	if ((p_a.state_hash & MASK_ID) != (p_b.state_hash & MASK_ID)) {
		return false;
	}
	if (p_a.use_static_vbo_loop != p_b.use_static_vbo_loop || p_a.use_mpi != p_b.use_mpi) {
		return false;
	}
	if (p_a.use_static_vbo_loop || p_a.use_mpi) {
		return (
			(p_a.state_hash == p_b.state_hash) &&
			(p_a.mesh_id == p_b.mesh_id) &&
			(p_a.surface_index == p_b.surface_index)
		);
	}
	return (
		(p_a.is_dynamic == p_b.is_dynamic) &&
		(p_a.spatial_cell_id == p_b.spatial_cell_id) &&
		(p_a.light_pair_hash == p_b.light_pair_hash)
	);
}

template <typename T_API>
bool RasterizerSceneBatcherCommon<T_API>::sort_items_from_3d(int p_start) {
	// Heuristic look-ahead window for back-to-front sorted 3D items.
	// Scans ahead up to settings_item_reordering_lookahead items when a state break occurs,
	// and swaps a matching future item into the neighbor slot if its world-space AABB
	// does not intersect the second item or any sandwiched items in between.
	if ((p_start + 1) >= bdata.sort_items.size()) {
		return false;
	}

	const BSortItem3D &start = bdata.sort_items[p_start];
	BSortItem3D &second = bdata.sort_items[p_start + 1];

	// If the immediate neighbors already match state, no look-ahead is needed.
	if (_sort_items_match_3d(start, second)) {
		return false;
	}

	// Local cached AABB of the second item.
	const AABB &second_aabb = second.aabb;

	// If the start and 2nd items overlap spatially, we cannot reorder across them.
	if (start.aabb.intersects(second_aabb)) {
		return false;
	}

	// Scan ahead within the look-ahead window for a compatible candidate.
	const int test_last = MIN(
		bdata.sort_items.size(),
		p_start + 2 + bdata.settings_item_reordering_lookahead
	);
	for (int test = p_start + 2; test < test_last; test++) {
		BSortItem3D &test_sort_item = bdata.sort_items[test];

		// If the candidate overlaps the second item, we cannot swap over it at all
		// without risking depth-sorting/alpha-blending artifacts.
		if (second_aabb.intersects(test_sort_item.aabb)) {
			return false;
		}

		// Do their state hashes match?
		if (!_sort_items_match_3d(start, test_sort_item)) {
			continue;
		}

		// We can only swap if there are no AABB overlaps with sandwiched neighbors.
		// Start from p_start + 2 as p_start + 1 (second) was already tested above.
		bool ok = true;
		for (int sn = p_start + 2; sn < test; sn++) {
			const AABB &sandwich_aabb = bdata.sort_items[sn].aabb;

			// Check if the candidate hits the sandwich moving backward,
			// or if the second item hits the sandwich moving forward.
			if (test_sort_item.aabb.intersects(sandwich_aabb) || second_aabb.intersects(sandwich_aabb)) {
				ok = false;
				break;
			}
		}

		if (!ok) {
			continue;
		}

		// Safe to exchange them to merge batches.
		BSortItem3D temp;
		temp.assign(second);
		second.assign(test_sort_item);
		test_sort_item.assign(temp);
		return true;
	}

	return false;
}

template <typename T_API>
void RasterizerSceneBatcherCommon<T_API>::sort_items(bool p_transparent) {
	if (p_transparent) {
		SortArray<BSortItem3D, SortTransparent> sorter{};
		sorter.sort(&bdata.sort_items[0], bdata.sort_items.size());

		// Run heuristic look-ahead pass on transparent items to recover batches
		// broken by strict back-to-front depth ordering when AABBs are disjoint.
		if (bdata.settings_item_reordering_lookahead > 0 && bdata.sort_items.size() > 2) {
			for (int s = 0; s < bdata.sort_items.size() - 2; s++) {
				sort_items_from_3d(s);
			}
		}
	} else {
		SortArray<BSortItem3D, SortOpaque> sorter{};
		sorter.sort(&bdata.sort_items[0], bdata.sort_items.size());
	}
}

template <typename T_API>
template <typename BatcherEnums::PassMode p_pass_mode, class T_SURFACE>
void RasterizerSceneBatcherCommon<T_API>::join_sorted_items(bool p_transparent) {
	// Stage 1 of delayed packing:
	// Iterates over the sorted items and builds lightweight BItemJoined3D groups and BItemRef3D references.
	// Pre-evaluates TransformMode3D, normal cofactor matrices, and required FVF feature flags
	// without touching VBO staging memory.

	// Reset states first.
	_render_item_state.reset();
	bdata.items_joined.reset();
	bdata.item_refs.reset();

	BItemJoined3D *curr_joined = nullptr;

	// =========================
	// Grouping pass
	// =========================
	for (uint32_t i = 0; i < (uint32_t)bdata.sort_items.size(); i++) {
		T_SURFACE *surface = static_cast<T_SURFACE *>(bdata.sort_items[i].item);
		if (!surface || !surface->owner) {
			continue;
		}

		const int saved_joined_count = bdata.items_joined.size();
		const int saved_refs_count = bdata.item_refs.size();
		const BItemJoined3D saved_curr_joined_state = curr_joined ? *curr_joined : BItemJoined3D();
		const bool had_curr_joined = (curr_joined != nullptr);
		bool alloc_failed = false;

		uint32_t base_verts = 0;
		uint32_t base_indices = 0;

		// Determine capacity beforehand
		get_this()->batch_get_instance_geometry_capacity(surface, base_verts, base_indices);

		uint32_t instances = surface->owner->instance_count >= 0 ? surface->owner->instance_count : 1;
		if (instances == 0 || base_verts == 0) {
			continue;
		}

		// Get the surface flags and base modulate
		uint32_t surf_flags = get_this()->batch_get_surface_flags(surface);
		BatchColor surf_modulate = get_this()->batch_get_surface_modulate(surface);
		const bool is_multimesh = (surf_flags & BatcherEnums::BTF_3D_USES_INSTANCING) != 0;

		// Get the item data
		const bool item_uses_static_loop = bdata.sort_items[i].use_static_vbo_loop;
		const bool item_uses_mpi = bdata.sort_items[i].use_mpi;
		const bool item_is_dynamic = bdata.sort_items[i].is_dynamic;

		// Reserve 16 bytes of alignment headroom so 16-byte rounded uploads never exceed max_vbo_bytes.
		uint32_t est_vert_bytes = _get_appropiate_batch_vertex_tier<p_pass_mode>(surf_flags);
		const uint32_t usable_vbo_bytes = (bdata.hardware_limits.max_vbo_bytes > 16U) ? (bdata.hardware_limits.max_vbo_bytes - 16U) : bdata.hardware_limits.max_vbo_bytes;
		const uint32_t max_verts_by_bytes = (usable_vbo_bytes > 0) ? (usable_vbo_bytes / est_vert_bytes) : MAX_VERTICES_32;
		const uint32_t max_safe_verts = MIN(
			MIN((uint32_t)bdata.unit_vertices.max_size(), MAX_VERTICES_32),
			max_verts_by_bytes
		);
		const uint32_t max_ibo_indices = (uint32_t)bdata.indices.max_size();
		
		// Detect stitches
		const bool is_strip = (
			surface->primitive == RS::PRIMITIVE_TRIANGLE_STRIP ||
			surface->primitive == RS::PRIMITIVE_LINE_STRIP
		);

		// Pre-evaluate owner transform mode, handedness, and cofactor once per item
		const Transform3D owner_xform = surface->owner->transform;
		float inv_scale = 1.0f;
		const TransformMode3D owner_xform_mode = _find_transform_mode_3d(owner_xform, &inv_scale);
		const bool owner_flip_winding = (
			owner_xform_mode != TM_3D_NONE &&
			owner_xform_mode != TM_3D_TRANSLATE &&
			owner_xform.basis.determinant() < 0.0f
		);
		Basis owner_cofactor;
		if (owner_xform_mode == TM_3D_UNIFORM_SCALE) {
			owner_cofactor = owner_xform.basis * inv_scale;
		} else if (owner_xform_mode == TM_3D_ALL) {
			owner_cofactor = _compute_normal_cofactor(owner_xform.basis);
			if (owner_flip_winding) {
				owner_cofactor = owner_cofactor * -1.0f;
			}
		}

		uint64_t mm_buffer_version = 0;
		if (is_multimesh && surface->owner->data->base_type == RS::INSTANCE_MULTIMESH) {
			typename T_API::MultiMesh *mm = T_API::MeshStorage::get_singleton()->get_multimesh(surface->owner->data->base);
			if (mm) {
				mm_buffer_version = mm->buffer_version;
			}
		}

		// Calculate max instances per dynamic VBO chunk when expanding MultiMesh into BRI
		uint32_t max_instances_per_chunk = instances;
		if (!item_uses_static_loop && !item_uses_mpi && is_multimesh) {
			const uint32_t max_by_verts = MAX(1U, max_safe_verts / base_verts);
			const uint32_t eff_idx_per_inst = base_indices + (is_strip ? 2U : 0U);
			const uint32_t max_by_inds = eff_idx_per_inst > 0 ? MAX(1U, max_ibo_indices / eff_idx_per_inst) : instances;
			max_instances_per_chunk = MIN(instances, MIN(max_by_verts, max_by_inds));
		}

		uint32_t inst_offset = 0;
		while (inst_offset < instances) {
			const uint32_t chunk_instances = (item_uses_static_loop || item_uses_mpi) ? (instances - inst_offset) : MIN(instances - inst_offset, max_instances_per_chunk);
			const uint32_t internal_stitch_indices = (is_strip && chunk_instances > 1) ? ((chunk_instances - 1) * 2) : 0;
			const uint32_t join_stitch_indices = (curr_joined && is_strip) ? 2 : 0;

			const uint32_t incoming_verts = base_verts * chunk_instances;
			const uint32_t incoming_indices = (base_indices * chunk_instances) + internal_stitch_indices;
			const uint32_t incoming_uniform_vectors = (!is_multimesh) ? (chunk_instances * 3) : 3;

			bool capacity_full = false;
			if (curr_joined && !curr_joined->use_static_vbo_loop && !item_uses_static_loop && !curr_joined->use_mpi && !item_uses_mpi) {
				// Re-evaluate worst-case vertex stride against the combined group flags so FVF promotion
				// in Stage 2 cannot push our aligned vbo bytes past our max vbos.
				const uint32_t combined_flags = curr_joined->flags | surf_flags;
				uint32_t combined_vert_bytes = _get_appropiate_batch_vertex_tier<p_pass_mode>(combined_flags);
				const uint32_t combined_max_verts = MIN(
					max_safe_verts,
					(usable_vbo_bytes > 0) ? (usable_vbo_bytes / combined_vert_bytes) : MAX_VERTICES_32
				);

				// A joined group must break if appending the new item would exceed:
				// - The bounded heterogeneous BRI group vertex/item cap.
				// - The maximum allocated vertex buffer size (capped at 65535 for uint16_t indices).
				// - The maximum allocated index buffer size.
				// - The maximum number of uniforms available on the hardware for matrix palettes.
				if (_exceeds_bri_group_cap(*curr_joined, incoming_verts, is_multimesh) ||
					(curr_joined->total_verts + incoming_verts > combined_max_verts) ||
					(curr_joined->total_indices + incoming_indices + join_stitch_indices > max_ibo_indices) ||
					(_render_item_state.consumed_uniform_vectors + incoming_uniform_vectors > bdata.hardware_limits.max_matrix_palette_vectors)) {
					capacity_full = true;
				}
			}

			bool can_join = false;
			if (
				curr_joined &&
				!capacity_full &&
				(curr_joined->priority == bdata.sort_items[i].priority) &&
				(curr_joined->use_static_vbo_loop == item_uses_static_loop) &&
				(curr_joined->use_mpi == item_uses_mpi)
			) {
				uint64_t masked_item_hash = bdata.sort_items[i].state_hash & MASK_ID;
				uint64_t masked_curr_hash = curr_joined->state_hash & MASK_ID;
				bool curr_is_multimesh = (curr_joined->flags & BatcherEnums::BTF_3D_USES_INSTANCING) != 0;

				if (item_uses_static_loop || item_uses_mpi) {
					const bool same_mesh = (
						bdata.sort_items[i].mesh_id == curr_joined->mesh_id &&
						bdata.sort_items[i].surface_index == curr_joined->surface_index
					);
					if (
						item_uses_mpi &&
						!is_multimesh &&
						!curr_is_multimesh &&
						!is_strip &&

						// Do not break for a 2+ items matching 1rst item's mesh
						(curr_joined->is_heterogeneous_mpi || !same_mesh)
					) {
						// Heterogeneous MPI: allow distinct (and subsequent mixed) small moving meshes
						// sharing identical pipeline state to merge up to the hardware matrix palette capacity.
						const uint32_t hw_mpi_cap = get_this()->_batch_get_mpi_palette_capacity();
						if (
							hw_mpi_cap >= 2 &&
							curr_joined->num_item_refs < hw_mpi_cap &&
							(curr_joined->total_verts + incoming_verts) <= max_safe_verts &&
							(curr_joined->total_indices + incoming_indices) <= max_ibo_indices &&
							surface->primitive == _render_item_state.current_primitive &&
							bdata.sort_items[i].state_hash == curr_joined->state_hash
						) {
							can_join = true;
							curr_joined->is_heterogeneous_mpi = true;
						}
					} else {
						// SMSG and homogeneous MPI require identical mesh_id, surface_index, and state_hash.
						// Homogeneous MPI unifies multimeshes and MeshInstance3D runs sharing the same mesh surface.
						const bool mm_match = item_uses_mpi ? (!curr_joined->is_heterogeneous_mpi) : (is_multimesh == curr_is_multimesh);
						if (
							mm_match &&
							same_mesh &&
							surface->primitive == _render_item_state.current_primitive &&
							bdata.sort_items[i].state_hash == curr_joined->state_hash
						) {
							can_join = true;
						}
					}
				} else {
					// Triangle strips with an odd index count flip winding parity on subsequent strips
					// when stitched with 2 degenerate indices, corrupting front/back face culling.
					bool strip_winding_mismatch = (
						surface->primitive == RS::PRIMITIVE_TRIANGLE_STRIP &&
						(curr_joined->total_indices & 1) != 0
					);

					// (e.g., MODEL_MATRIX, NODE_POSITION_WORLD, VERTEX manipulation) and MultiMesh
					// chunks (which rely on hardware owner transforms for local-space VBO caching)
					// must not join across distinct items.
					bool prevent_join = (
						is_multimesh ||
						curr_is_multimesh ||
						((surf_flags | curr_joined->flags) &
						 (BatcherEnums::BTF_3D_PREVENT_ITEM_JOINING | BatcherEnums::BTF_3D_PREVENT_VERTEX_BAKING)) != 0
					);

					if (
						!strip_winding_mismatch &&
						!prevent_join &&
						item_is_dynamic == curr_joined->is_dynamic &&
						bdata.sort_items[i].spatial_cell_id == curr_joined->spatial_cell_id &&
						bdata.sort_items[i].light_pair_hash == curr_joined->light_pair_hash &&
						surface->primitive == _render_item_state.current_primitive &&
						masked_item_hash == masked_curr_hash
					) {
						can_join = true;
					}
				}
			}

			if (!can_join) {
				// Start a new joined item group
				curr_joined = bdata.items_joined.request_with_grow();
				if (unlikely(!curr_joined)) {
					alloc_failed = true;
					break;
				}
				curr_joined->first_item_ref = bdata.item_refs.size();
				curr_joined->num_item_refs = 0;
				curr_joined->bounding_aabb = bdata.sort_items[i].aabb;
				curr_joined->flags = surf_flags;
				curr_joined->state_hash = bdata.sort_items[i].state_hash;
				curr_joined->spatial_cell_id = bdata.sort_items[i].spatial_cell_id;
				curr_joined->light_pair_hash = bdata.sort_items[i].light_pair_hash;
				curr_joined->mesh_id = bdata.sort_items[i].mesh_id;
				curr_joined->surface_index = bdata.sort_items[i].surface_index;
				curr_joined->priority = bdata.sort_items[i].priority;
				curr_joined->use_static_vbo_loop = item_uses_static_loop;
				curr_joined->use_mpi = item_uses_mpi;
				curr_joined->is_heterogeneous_mpi = false;
				curr_joined->is_dynamic = item_is_dynamic;
				curr_joined->batch_content_hash = (
					item_uses_static_loop ||
					item_uses_mpi ||
					item_is_dynamic
				) ? 0 : _fnv1a_64_mix(FNV1A_64_OFFSET_BASIS, static_cast<uint64_t>(p_pass_mode));
				if (curr_joined->batch_content_hash != 0) {
					curr_joined->batch_content_hash = _fnv1a_64_mix(curr_joined->batch_content_hash, curr_joined->state_hash);
				}
				curr_joined->total_verts = 0;
				curr_joined->total_indices = 0;
				curr_joined->total_instances = 0;
				curr_joined->total_color_changes = 1;

				_render_item_state.current_state_hash = bdata.sort_items[i].state_hash;
				_render_item_state.current_material_data = get_this()->batch_get_material_data(surface);
				_render_item_state.current_primitive = surface->primitive;
				_render_item_state.current_mesh_id = bdata.sort_items[i].mesh_id;
				_render_item_state.current_surface_index = bdata.sort_items[i].surface_index;
				_render_item_state.consumed_uniform_vectors = 0;
				_render_item_state.last_modulate = surf_modulate;
			} else {
				// Extend existing joined item group and accumulate required FVF flags
				curr_joined->bounding_aabb.merge_with(bdata.sort_items[i].aabb);
				curr_joined->flags |= surf_flags;
				if (!curr_joined->use_static_vbo_loop) {
					curr_joined->total_indices += join_stitch_indices;
				}
				if (surf_modulate != _render_item_state.last_modulate) {
					curr_joined->total_color_changes++;
					_render_item_state.last_modulate = surf_modulate;
				}
			}

			BItemRef3D *ref = bdata.item_refs.request_with_grow();
			if (unlikely(!ref)) {
				alloc_failed = true;
				break;
			}

			// Pre-evaluate transform mode and cofactor matrix once per reference
			ref->surface = (void *)surface;
			ref->transform = owner_xform;
			ref->transform_mode = owner_xform_mode;
			ref->flip_winding = owner_flip_winding;
			ref->normal_cofactor = owner_cofactor;
			ref->modulate = surf_modulate;
			ref->base_verts = base_verts;
			ref->base_indices = base_indices;
			ref->instance_offset = inst_offset;
			ref->instance_count = chunk_instances;

			curr_joined->num_item_refs++;

			// Rolling 64-bit content hash for persistent VBO sub-allocation matching across frames
			if (p_pass_mode == BatcherEnums::PASS_MODE_MATERIAL || (is_multimesh && mm_buffer_version == 0)) {
				// Disable cross-frame VBO caching for dynamic MultiMesh/Particles/UV2 passes
				curr_joined->batch_content_hash = 0;
			} else if (curr_joined->batch_content_hash != 0) {
				if (curr_joined->num_item_refs == 2) {
					// Transitioned from single-ref (hardware transform) to multi-ref (CPU baked transform).
					// Retroactively mix the first item's transform hash into the rolling hash.
					const BItemRef3D &first_ref = bdata.item_refs[curr_joined->first_item_ref];
					curr_joined->batch_content_hash = _fnv1a_64_mix(curr_joined->batch_content_hash, _hash_transform_3d(first_ref.transform));
				}

				uint32_t xform_hash = 0U;
				// Separate mirrored from non-mirrored owner transforms
				// in the batch content hash for one item refs
				if (curr_joined->num_item_refs == 1) {
					xform_hash = (owner_flip_winding ? 1U : 0U);
				} else {
					xform_hash = _hash_transform_3d(ref->transform);
				}
				const uint32_t mod_packed = (
					static_cast<uint32_t>(surf_modulate.r) |
					(static_cast<uint32_t>(surf_modulate.g) << 8) |
					(static_cast<uint32_t>(surf_modulate.b) << 16) |
					(static_cast<uint32_t>(surf_modulate.a) << 24)
				);
				// For MultiMesh chunks using hardware owner transforms, hash the shared MultiMesh RID.
				const uint64_t instance_identity = is_multimesh
					? surface->owner->data->base.get_id()
					: static_cast<uint64_t>(reinterpret_cast<uintptr_t>(surface));
				curr_joined->batch_content_hash = _fnv1a_64_mix(curr_joined->batch_content_hash, instance_identity);
				curr_joined->batch_content_hash = _fnv1a_64_mix(curr_joined->batch_content_hash, reinterpret_cast<uintptr_t>(surface->surface));
				curr_joined->batch_content_hash = _fnv1a_64_mix(curr_joined->batch_content_hash, (static_cast<uint64_t>(xform_hash) << 32) | mod_packed);
				curr_joined->batch_content_hash = _fnv1a_64_mix(curr_joined->batch_content_hash, (static_cast<uint64_t>(base_verts) << 32) | base_indices);
				if (is_multimesh) {
					curr_joined->batch_content_hash = _fnv1a_64_mix(curr_joined->batch_content_hash, mm_buffer_version);
					if (surf_flags & BatcherEnums::BTF_3D_PREVENT_VERTEX_BAKING) {
						// Under Tier 4 palette instancing, vertex/index data depends on the chunk instances.
						curr_joined->batch_content_hash = _fnv1a_64_mix(curr_joined->batch_content_hash, chunk_instances);
					} else {
						curr_joined->batch_content_hash = _fnv1a_64_mix(curr_joined->batch_content_hash, (static_cast<uint64_t>(inst_offset) << 32) | chunk_instances);
					}
				}
				if (unlikely(curr_joined->batch_content_hash == 0)) {
					curr_joined->batch_content_hash = 1ULL;
				}
			}
			curr_joined->total_verts += incoming_verts;
			curr_joined->total_indices += incoming_indices;
			curr_joined->total_instances += chunk_instances;
			_render_item_state.consumed_uniform_vectors += incoming_uniform_vectors;

			inst_offset += chunk_instances;
		}

		if (unlikely(alloc_failed)) {
			ERR_PRINT_ONCE("GLES Scene Batcher: Stage 1 pool exhausted. Rolling back partial group and demoting remaining items.");
			bdata.items_joined.truncate(saved_joined_count);
			bdata.item_refs.truncate(saved_refs_count);
			if (had_curr_joined && saved_joined_count > 0) {
				bdata.items_joined[saved_joined_count - 1] = saved_curr_joined_state;
			}
			for (uint32_t rem = i; rem < (uint32_t)bdata.sort_items.size(); rem++) {
				T_SURFACE *rem_surface = static_cast<T_SURFACE *>(bdata.sort_items[rem].item);
				if (rem_surface) {
					_bypass_surface(rem_surface, bdata.sort_items[rem].depth, p_transparent);
				}
			}
			break;
		}
	}
}

template <typename T_API>
template <typename BatcherEnums::PassMode p_pass_mode, class T_SURFACE>
void RasterizerSceneBatcherCommon<T_API>::join_and_flush_sorted_items(bool p_transparent) {
	// Stage 1: Build lightweight BItemJoined3D and BItemRef3D lists
	join_sorted_items<p_pass_mode, T_SURFACE>(p_transparent);

	// Reset the state tracker because join_sorted_items mutated it for CPU grouping.
	_render_item_state.reset();

	// Also resets the batches
	bdata.batches.reset();

	// Stage 2: Delayed VRAM packing and Dynamic FVF Promotion per joined group
	for (uint32_t j = 0; j < (uint32_t)bdata.items_joined.size(); j++) {
		const BItemJoined3D &joined = bdata.items_joined[j];
		if (joined.num_item_refs == 0 || joined.total_verts == 0) {
			continue;
		}

		const BItemRef3D &first_ref = bdata.item_refs[joined.first_item_ref];
		T_SURFACE *first_surface = static_cast<T_SURFACE *>(first_ref.surface);
		if (unlikely(!first_surface)) {
			continue;
		}
		typename T_API::MaterialData *material = get_this()->batch_get_material_data(first_surface);
		RS::PrimitiveType primitive = first_surface->primitive;

		Batch3D *batch = _batch_request_new();
		if (unlikely(!batch)) {
			ERR_PRINT_ONCE("GLES Scene Batcher: Batch3D pool exhausted. Demoting remaining joined groups to immediate lane.");
			for (uint32_t rem = j; rem < (uint32_t)bdata.items_joined.size(); rem++) {
				const BItemJoined3D &rem_joined = bdata.items_joined[rem];
				_demote_item_refs_to_bypass<false, T_SURFACE>(rem_joined.first_item_ref, rem_joined.num_item_refs, p_transparent);
			}
			break;
		}

		batch->first_joined_index = j;
		batch->first_item_ref = joined.first_item_ref;
		batch->num_item_refs = joined.num_item_refs;
		batch->first_vert = 0;
		batch->num_verts = 0;
		batch->first_index = 0;
		batch->num_indices = 0;
		batch->vbo_byte_offset = 0;
		batch->ibo_byte_offset = 0;
		batch->mpi_palette_capacity = 0;
		batch->bounding_aabb = joined.bounding_aabb;
		uint32_t effective_flags = joined.flags;
		bdata.total_color_changes = joined.total_color_changes;

		if (
			!(effective_flags & BatcherEnums::BTF_3D_USES_COLORS) &&
			!(effective_flags & BatcherEnums::BTF_3D_PREVENT_COLOR_BAKING) &&
			joined.num_item_refs > 0
		) {
			if (T_API::FORCE_BAKE_MODULATE && joined.total_color_changes > 1) {
				// When FORCE_BAKE_MODULATE merges distinct material albedos into a single batch,
				// promote to Tier 2 unconditionally so per-item colors are preserved in the VBO.
				effective_flags |= BatcherEnums::BTF_3D_USES_COLORS;
				bdata.use_colored_vertices = true;
			} else {
				float ratio = static_cast<float>(joined.total_color_changes > 0 ? (joined.total_color_changes - 1) : 0) / static_cast<float>(joined.num_item_refs);
				if (ratio >= bdata.settings_colored_vertex_format_threshold) {
					effective_flags |= BatcherEnums::BTF_3D_USES_COLORS;
					bdata.use_colored_vertices = true;
				}
			}
		}

		batch->flags = effective_flags;

		_render_item_state.curr_batch = batch;
		_render_item_state.consumed_uniform_vectors = 0;

		const bool use_hardware_transform = joined.use_hardware_transform();

		if (joined.use_mpi) {
			const bool is_strip = (
				primitive == RS::PRIMITIVE_TRIANGLE_STRIP ||
				primitive == RS::PRIMITIVE_LINE_STRIP
			);
			uint32_t max_palette_cap = _compute_mpi_palette_capacity(first_ref.base_verts, first_ref.base_indices, is_strip);
			if (joined.is_heterogeneous_mpi) {
				max_palette_cap = get_this()->_batch_get_mpi_palette_capacity();
			}
			uint32_t palette_cap = 0;
			if (joined.is_heterogeneous_mpi) {
				palette_cap = MIN(joined.num_item_refs, max_palette_cap);
			} else if (max_palette_cap >= 2) {
				// Bucket template capacity to the smallest power-of-two >= total_instances
				uint32_t bucket = 2;
				while (bucket < joined.total_instances && bucket < max_palette_cap) {
					bucket <<= 1;
				}
				palette_cap = MIN(bucket, max_palette_cap);
			}
			const bool is_isolated_single = (
				joined.num_item_refs == 1 &&
				first_ref.instance_count == 1 &&
				!(effective_flags & BatcherEnums::BTF_3D_USES_INSTANCING)
			);

			if (is_isolated_single && bdata.settings_use_single_mesh_draw && get_this()->batch_can_use_single_mesh_draw(first_surface)) {
				// Isolated single dynamic mesh avoids VBO replication.
				batch->fvf = BatcherEnums::FVF_UNBATCHED;
				batch->num_verts = first_ref.base_verts;
				batch->num_indices = first_ref.base_indices;
				batch->vbo_index = 0xFFFFFFFF;
				flush_render_batches<T_SURFACE>(material, primitive, *batch, p_transparent);
				continue;
			} else if (palette_cap >= 2) {
				// Homogeneous local-space K-instance template VBO
				// with transform-invariant caching.
				BatcherEnums::FVF mpi_fvf = BatcherEnums::FVF_3D_PALETTE_INSTANCED;

				if constexpr (p_pass_mode == BatcherEnums::PASS_MODE_SHADOW || p_pass_mode == BatcherEnums::PASS_MODE_DEPTH) {
					if (effective_flags & BatcherEnums::BTF_3D_USES_ALPHA_CLIP) {
						mpi_fvf = BatcherEnums::FVF_3D_DEPTH_ALPHA_MINIMAL;
					} else {
						mpi_fvf = BatcherEnums::FVF_3D_DEPTH_MINIMAL;
					}
				}

				batch->fvf = mpi_fvf;
				batch->mpi_palette_capacity = palette_cap;
				batch->is_heterogeneous_mpi = joined.is_heterogeneous_mpi;
				bdata.fvf = mpi_fvf;
				_prepare_unit_vertices_for_fvf(mpi_fvf);

				// Only persist depth/shadow MPI templates in the persistent cache for high-instance runs.
				// Small depth runs stream through the transient ring buffer.
				const bool cache_mpi_template = (
					(p_pass_mode != BatcherEnums::PASS_MODE_SHADOW && p_pass_mode != BatcherEnums::PASS_MODE_DEPTH) ||
					joined.total_instances >= 8
				);
				uint64_t mpi_hash = 0;
				if (cache_mpi_template) {
					if (joined.is_heterogeneous_mpi) {
						// Transform-invariant hash over the exact sequence of distinct meshes in this group.
						// Include base_indices, flip_winding, and baked modulate (when FORCE_BAKE_MODULATE is set)
						// so LOD swaps, mirrored transforms, and canonicalized GLES1 albedos never collide.
						mpi_hash = _fnv1a_64_mix(FNV1A_64_OFFSET_BASIS, 0x484D5049ULL); // "HMPI" domain tag
						mpi_hash = _fnv1a_64_mix(mpi_hash, (static_cast<uint64_t>(mpi_fvf) << 32) | effective_flags);
						for (uint32_t r = 0; r < joined.num_item_refs; r++) {
							const BItemRef3D &href = bdata.item_refs[joined.first_item_ref + r];
							const T_SURFACE *hsurf = static_cast<const T_SURFACE *>(href.surface);
							if (hsurf) {
								mpi_hash = _fnv1a_64_mix(mpi_hash, reinterpret_cast<uintptr_t>(hsurf->surface));
								mpi_hash = _fnv1a_64_mix(mpi_hash, static_cast<uint64_t>(hsurf->surface_index));
								mpi_hash = _fnv1a_64_mix(mpi_hash, (static_cast<uint64_t>(href.base_verts) << 32) | href.base_indices);
								if constexpr (T_API::FORCE_BAKE_MODULATE) {
									const uint32_t mod_packed = (
										static_cast<uint32_t>(href.modulate.r) |
										(static_cast<uint32_t>(href.modulate.g) << 8) |
										(static_cast<uint32_t>(href.modulate.b) << 16) |
										(static_cast<uint32_t>(href.modulate.a) << 24)
									);
									mpi_hash = _fnv1a_64_mix(mpi_hash, (static_cast<uint64_t>(mod_packed) << 1) | (href.flip_winding ? 1ULL : 0ULL));
								} else {
									mpi_hash = _fnv1a_64_mix(mpi_hash, href.flip_winding ? 1ULL : 0ULL);
								}
							}
						}
					} else {
						// Transform-invariant and pass-agnostic hash keyed by
						// (mesh surface, surface_index, K, fvf, flags) so compatible passes
						// (e.g. shadow/depth or opaque/transparent) share one persistent VBO template.
						mpi_hash = _fnv1a_64_mix(FNV1A_64_OFFSET_BASIS, 0x4D504935ULL); // "MPI5" domain tag
						mpi_hash = _fnv1a_64_mix(mpi_hash, reinterpret_cast<uintptr_t>(first_surface->surface));
						mpi_hash = _fnv1a_64_mix(mpi_hash, (static_cast<uint64_t>(first_surface->surface_index) << 32) | palette_cap);
						mpi_hash = _fnv1a_64_mix(mpi_hash, (static_cast<uint64_t>(mpi_fvf) << 32) | effective_flags);
					}
					if (unlikely(mpi_hash == 0)) {
						mpi_hash = 1ULL;
					}
				}

				if (mpi_hash != 0 && get_this()->batch_try_reuse_cached_vbo_slot_3d(*batch, mpi_hash)) {
					batch->mpi_palette_capacity = palette_cap;
					batch->is_heterogeneous_mpi = joined.is_heterogeneous_mpi;
					if (unlikely(!get_this()->batch_render_items(material, primitive, *batch, p_transparent))) {
						batch->mpi_palette_capacity = 0;
						batch->is_heterogeneous_mpi = false;
						if (!joined.is_heterogeneous_mpi && bdata.settings_use_single_mesh_draw && get_this()->batch_can_use_single_mesh_draw(first_surface)) {
							batch->fvf = BatcherEnums::FVF_3D_SAME_MESH_LOOP;
							batch->num_verts = first_ref.base_verts;
							batch->num_indices = first_ref.base_indices;
							batch->vbo_index = 0xFFFFFFFF;
							flush_render_batches<T_SURFACE>(material, primitive, *batch, p_transparent);
						} else {
							batch->num_verts = 0;
							batch->num_indices = 0;
							_demote_item_refs_to_bypass<false, T_SURFACE>(joined.first_item_ref, joined.num_item_refs, p_transparent);
						}
					} else {
						_calculate_draw_call_cost_or_flush(*batch, true);
					}
					bdata.reset_flush();
					_render_item_state.consumed_uniform_vectors = 0;
					continue;
				}

				const uint32_t internal_stitches = (!joined.is_heterogeneous_mpi && is_strip && palette_cap > 1) ? ((palette_cap - 1) * 2) : 0;
				const uint32_t template_verts = joined.is_heterogeneous_mpi ? joined.total_verts : (first_ref.base_verts * palette_cap);
				const uint32_t template_indices = joined.is_heterogeneous_mpi ? joined.total_indices : ((first_ref.base_indices * palette_cap) + internal_stitches);

				const bool fits_staging = (
					template_verts <= (uint32_t)bdata.unit_vertices.max_size() &&
					template_indices <= (uint32_t)bdata.indices.max_size()
				);
				uint8_t *dst_bvs = fits_staging ? bdata.unit_vertices.request(template_verts) : nullptr;
				uint16_t *dst_inds = (dst_bvs != nullptr) ? bdata.indices.request(template_indices) : nullptr;
				if (dst_bvs && dst_inds) {
					if (joined.is_heterogeneous_mpi) {
						const uint32_t unit_bytes = bdata.unit_vertices.get_unit_size_bytes();
						uint32_t v_cursor = 0;
						uint32_t i_cursor = 0;
						for (uint32_t r = 0; r < joined.num_item_refs; r++) {
							const BItemRef3D &href = bdata.item_refs[joined.first_item_ref + r];
							if constexpr (p_pass_mode == BatcherEnums::PASS_MODE_SHADOW || p_pass_mode == BatcherEnums::PASS_MODE_DEPTH) {
								get_this()->batch_fill_instance_depth(href, dst_bvs + (v_cursor * unit_bytes), dst_inds + i_cursor, v_cursor, true, r);
							} else {
								get_this()->batch_fill_instance_tiered(href, dst_bvs + (v_cursor * unit_bytes), dst_inds + i_cursor, v_cursor, true, r);
							}
							v_cursor += href.base_verts;
							i_cursor += href.base_indices;
						}
					} else if constexpr (p_pass_mode == BatcherEnums::PASS_MODE_SHADOW || p_pass_mode == BatcherEnums::PASS_MODE_DEPTH) {
						get_this()->batch_fill_mpi_depth_template(first_ref, palette_cap, dst_bvs, dst_inds);
					} else {
						get_this()->batch_fill_mpi_template(first_ref, palette_cap, dst_bvs, dst_inds);
					}
					bdata.total_verts = template_verts;
					bdata.total_indices = template_indices;
					batch->num_verts = template_verts;
					batch->num_indices = template_indices;
					flush_render_batches<T_SURFACE>(material, primitive, *batch, p_transparent, mpi_hash);
				} else {
					bdata.reset_flush();
					batch->mpi_palette_capacity = 0;
					if (bdata.settings_use_single_mesh_draw && get_this()->batch_can_use_single_mesh_draw(first_surface)) {
						batch->fvf = BatcherEnums::FVF_3D_SAME_MESH_LOOP;
						batch->num_verts = first_ref.base_verts;
						batch->num_indices = first_ref.base_indices;
						batch->vbo_index = 0xFFFFFFFF;
						flush_render_batches<T_SURFACE>(material, primitive, *batch, p_transparent);
					} else {
						batch->num_verts = 0;
						batch->num_indices = 0;
						_demote_item_refs_to_bypass<false, T_SURFACE>(joined.first_item_ref, joined.num_item_refs, p_transparent);
					}
				}
				continue;
			} else if (bdata.settings_use_single_mesh_draw && get_this()->batch_can_use_single_mesh_draw(first_surface)) {
				// Fallback when matrix palette hardware is unavailable: demote to SMSG.
				batch->fvf = BatcherEnums::FVF_3D_SAME_MESH_LOOP;
				batch->num_verts = first_ref.base_verts;
				batch->num_indices = first_ref.base_indices;
				batch->vbo_index = 0xFFFFFFFF;
				flush_render_batches<T_SURFACE>(material, primitive, *batch, p_transparent);
				continue;
			}
		}

		if (
			joined.use_static_vbo_loop &&
			bdata.settings_use_single_mesh_draw &&
			get_this()->batch_can_use_single_mesh_draw(first_surface)
		) {
			// Single non-instanced static mesh uses FVF_UNBATCHED;
			// multi-item static mesh runs and all MultiMesh items use FVF_3D_SAME_MESH_LOOP.
			if (joined.num_item_refs == 1 && !(effective_flags & BatcherEnums::BTF_3D_USES_INSTANCING)) {
				batch->fvf = BatcherEnums::FVF_UNBATCHED;
				batch->num_verts = joined.total_verts;
				batch->num_indices = joined.total_indices;
			} else {
				batch->fvf = BatcherEnums::FVF_3D_SAME_MESH_LOOP;
				batch->num_verts = first_ref.base_verts;
				batch->num_indices = first_ref.base_indices;
			}
			batch->vbo_index = 0xFFFFFFFF;
			flush_render_batches<T_SURFACE>(material, primitive, *batch, p_transparent);
			continue;
		}

		// If a joined group contains only a single non-instanced mesh surface (and the driver
		// does not require CPU packing for UV2/material baking), skip copying vertices into
		// unit_vertices and skip dynamic VBO upload. Tag the batch as FVF_UNBATCHED so both
		// the current flush and any subsequent replay passes bind the mesh's native static VBO.
		if (
			bdata.settings_use_single_mesh_draw &&
			use_hardware_transform &&
			!(effective_flags & BatcherEnums::BTF_3D_USES_INSTANCING) &&
			get_this()->batch_can_use_single_mesh_draw(first_surface)
		) {
			batch->fvf = BatcherEnums::FVF_UNBATCHED;
			batch->num_verts = joined.total_verts;
			batch->num_indices = joined.total_indices;
			batch->vbo_index = 0xFFFFFFFF;
			flush_render_batches<T_SURFACE>(material, primitive, *batch, p_transparent);
			continue;
		}

		uint64_t final_content_hash = joined.batch_content_hash;
		if (final_content_hash != 0) {
			final_content_hash = _fnv1a_64_mix(
				final_content_hash,
				(static_cast<uint64_t>(effective_flags) << 32) | static_cast<uint64_t>(joined.num_item_refs)
			);
			if (unlikely(final_content_hash == 0)) {
				final_content_hash = 1ULL;
			}
		}

		// Check if the current VBO pool slot already holds identical geometry from frame N-1
		if (
			final_content_hash != 0 &&
			get_this()->batch_try_reuse_cached_vbo_slot_3d(*batch, final_content_hash)
		) {
			bdata.fvf = batch->fvf;
			_prepare_unit_vertices_for_fvf(batch->fvf, batch->use_quantized_pos);
			if (unlikely(!get_this()->batch_render_items(material, primitive, *batch, p_transparent))) {
				batch->num_verts = 0;
				batch->num_indices = 0;
				_demote_item_refs_to_bypass<false, T_SURFACE>(joined.first_item_ref, joined.num_item_refs, p_transparent);
			} else {
				_calculate_draw_call_cost_or_flush(*batch, true);
			}
			bdata.reset_flush();
			_render_item_state.consumed_uniform_vectors = 0;
			continue;
		}

		// Pre-flight transient ring capacity check: if this batch will upload to the
		// transient ring and the ring is already exhausted for this pass, demote
		// immediately.
		const bool will_use_transient = (
			final_content_hash == 0 ||
			bdata.prev_frame_cache_candidates.find(final_content_hash) == nullptr
		);
		if (will_use_transient) {
			const uint32_t est_vbo_bytes = joined.total_verts * _get_appropiate_batch_vertex_tier<p_pass_mode>(effective_flags);
			const uint32_t est_ibo_bytes = joined.total_indices * static_cast<uint32_t>(sizeof(uint16_t));
			const uint32_t max_ibo_bytes = bdata.hardware_limits.max_indices_per_buffer * static_cast<uint32_t>(sizeof(uint16_t));
			if (unlikely(bdata.is_transient_ring_exhausted_for_pass(est_vbo_bytes, est_ibo_bytes, bdata.hardware_limits.max_vbo_bytes, max_ibo_bytes))) {
				if (final_content_hash != 0) {
					// Keep two-strike admission history warm so static batches can still
					// promote into the persistent pool on the next frame.
					bdata.curr_frame_cache_candidates.insert(final_content_hash, 1);
				}
				bdata.reset_flush();
				_render_item_state.consumed_uniform_vectors = 0;
				_demote_batch_to_static_or_bypass<T_SURFACE>(*batch, material, primitive, p_transparent);
				continue;
			}
		}

		bool prefill_ok = true;
		for (uint32_t i = 0; i < joined.num_item_refs; i++) {
			const BItemRef3D &ref = bdata.item_refs[joined.first_item_ref + i];
			const bool prefill_suceeded = prefill_joined_item<p_pass_mode, T_SURFACE>(ref, use_hardware_transform, i, effective_flags);

			if (unlikely(!prefill_suceeded)) {
				prefill_ok = false;
				break;
			}
		}

		if (unlikely(!prefill_ok)) {
			bdata.reset_flush();
			_render_item_state.consumed_uniform_vectors = 0;
			batch->num_verts = 0;
			batch->num_indices = 0;
			_demote_item_refs_to_bypass<false, T_SURFACE>(joined.first_item_ref, joined.num_item_refs, p_transparent);
			continue;
		}

		// Flush the batch and record its content hash in the VBO slot
		flush_render_batches<T_SURFACE>(material, primitive, *batch, p_transparent, final_content_hash);
	}
}

template <typename T_API>
template <class T_SURFACE>
bool RasterizerSceneBatcherCommon<T_API>::try_join_item(T_SURFACE *p_surface, RenderItemState3D &r_ris) {
	uint64_t item_hash = get_this()->batch_get_state_hash(p_surface);
	bool is_multimesh = (
		p_surface->owner->data->base_type == RS::INSTANCE_MULTIMESH
	);
	
	bool current_is_multimesh = false;
	if (r_ris.curr_batch && r_ris.curr_batch->num_items > 0) {
		T_SURFACE *first_surf = static_cast<T_SURFACE *>(bdata.sort_items[r_ris.curr_batch->first_item_index].item);
		current_is_multimesh = (first_surf->owner->data->base_type == RS::INSTANCE_MULTIMESH);
	}
	
	// Topology switch between instanced and regular
	// always break batches
	if (r_ris.curr_batch && r_ris.curr_batch->num_items > 0 && is_multimesh != current_is_multimesh) {
		return false;
	}

	// Triangle strips with an odd number of indices flip winding order on the next strip
	// unless an extra index is inserted, break batches if the running strip has odd parity.
	if (
		p_surface->primitive == RS::PRIMITIVE_TRIANGLE_STRIP &&
		r_ris.curr_batch &&
		(r_ris.curr_batch->num_indices & 1) != 0
	) {
		return false;
	}

	// 2 or more items that differ in primitives
	// always breaks batches
	if (r_ris.curr_batch && r_ris.curr_batch->num_items > 0 && p_surface->primitive != r_ris.current_primitive) {
		return false;
	}

	// A mesh that has any form of skeletons always breaks batches.
	if (p_surface->owner->data->base_type == RS::INSTANCE_MESH) {
		if (p_surface->owner->skeleton.is_valid() || T_API::MeshStorage::get_singleton()->mesh_get_blend_shape_count(p_surface->owner->data->base) > 0) {
			return false;
		}
	}

	// Mask out bits 16-31
	uint64_t masked_item_hash = item_hash & MASK_ID;
	uint64_t masked_current_hash = r_ris.current_state_hash & MASK_ID;

	if (masked_item_hash != masked_current_hash) {
		return false;
	}

	// Record if FVF colour changed
	BatchColor surf_modulate = get_this()->batch_get_surface_modulate(p_surface);
	if (surf_modulate != r_ris.last_modulate) {
		bdata.total_color_changes++;
		r_ris.last_modulate = surf_modulate;
	}

	return true;
}

template <typename T_API>
template <typename BatcherEnums::PassMode p_pass_mode, class T_SURFACE>
bool RasterizerSceneBatcherCommon<T_API>::prefill_joined_item(const BItemRef3D &p_ref, bool p_use_hardware_transform, uint32_t p_item_index, uint32_t p_joined_flags) {
	T_SURFACE *surface = static_cast<T_SURFACE *>(p_ref.surface);
	if (!surface || p_ref.base_verts == 0) {
		return true;
	}

	const bool is_multimesh = (p_joined_flags & BatcherEnums::BTF_3D_USES_INSTANCING) != 0;
	const bool is_strip = (
		surface->primitive == RS::PRIMITIVE_TRIANGLE_STRIP ||
		surface->primitive == RS::PRIMITIVE_LINE_STRIP
	);
	const uint32_t stitch_count = (is_strip && bdata.total_indices > 0) ? 2 : 0;
	const uint32_t internal_stitch_count = (is_strip && p_ref.instance_count > 1) ? ((p_ref.instance_count - 1) * 2) : 0;

	const uint32_t incoming_verts = p_ref.base_verts * p_ref.instance_count;
	const uint32_t incoming_indices = (p_ref.base_indices * p_ref.instance_count) + internal_stitch_count;
	const uint32_t total_requested_indices = incoming_indices + stitch_count;
	const uint32_t incoming_uniform_vectors = p_ref.instance_count * 3;

	// Evaluate the combined flags of the joined group on the first item
	// and commit to the lowest possible FVF tier that satisfies all members.
	if (bdata.total_verts == 0) {
		// Explicitly call the templated parameter for performance
		// and better DCE. We guarantee that `bdata.pass_mode` is in
		// sync as well.
		if constexpr (p_pass_mode == BatcherEnums::PASS_MODE_SHADOW || p_pass_mode == BatcherEnums::PASS_MODE_DEPTH) {
			if (p_joined_flags & BatcherEnums::BTF_3D_USES_ALPHA_CLIP) {
				bdata.fvf = BatcherEnums::FVF_3D_DEPTH_ALPHA_MINIMAL;
				bdata.unit_vertices.prepare(sizeof(BatchVertex3DDepthAlphaMinimal));
			} else {
				bdata.fvf = BatcherEnums::FVF_3D_DEPTH_MINIMAL;
				bdata.unit_vertices.prepare(sizeof(BatchVertex3DDepthMinimal));
			}
		} else {
			if (
				(p_joined_flags & BatcherEnums::BTF_3D_USES_SKINNING) ||
				get_this()->batch_requires_palette_fvf()
			) {
				bdata.fvf = BatcherEnums::FVF_3D_TIER4_PALETTE;
				bdata.unit_vertices.prepare(sizeof(BatchVertex3DTier4));
			} else if (p_joined_flags & BatcherEnums::BTF_3D_USES_TANGENTS) {
				bdata.fvf = BatcherEnums::FVF_3D_TIER3_TANGENT;
				bdata.unit_vertices.prepare(sizeof(BatchVertex3DTier3));
			} else if (p_joined_flags & (BatcherEnums::BTF_3D_USES_COLORS | BatcherEnums::BTF_3D_USES_UV2)) {
				bdata.fvf = BatcherEnums::FVF_3D_TIER2_COLOR;
				bdata.unit_vertices.prepare(sizeof(BatchVertex3DTier2));
			} else {
				bdata.fvf = BatcherEnums::FVF_3D_TIER1_BASE;
				bdata.unit_vertices.prepare(sizeof(BatchVertex3DTier1));
			}
		}
		_render_item_state.curr_batch->fvf = bdata.fvf;
	}

	const uint32_t start_vert = bdata.total_verts;
	if (
		(start_vert + incoming_verts) > (MAX_VERTICES_32 + 1U)  ||
		(bdata.unit_vertices.size() + static_cast<int>(incoming_verts)) > bdata.unit_vertices.max_size() ||
		(bdata.indices.size() + static_cast<int>(total_requested_indices)) > bdata.indices.max_size()
	) {
		return false;
	}

	uint16_t prev_last_index = (stitch_count > 0) ? bdata.indices[bdata.total_indices - 1] : 0;
	uint8_t *dst_bvs = bdata.unit_vertices.request(incoming_verts);
	if (unlikely(!dst_bvs)) {
		return false;
	}

	uint16_t *raw_inds = total_requested_indices > 0 ? bdata.indices.request(total_requested_indices) : nullptr;
	if (unlikely(total_requested_indices > 0 && !raw_inds)) {
		return false;
	}
	uint16_t *inds = raw_inds ? (raw_inds + stitch_count) : nullptr;

	if constexpr (p_pass_mode == BatcherEnums::PASS_MODE_SHADOW || p_pass_mode == BatcherEnums::PASS_MODE_DEPTH) {
		// Only perform the batch fill for shadow or
		// depth pass modes
		if (is_multimesh) {
			get_this()->batch_fill_multimesh_depth(p_ref, dst_bvs, inds, start_vert, p_use_hardware_transform, p_item_index);
		} else {
			get_this()->batch_fill_instance_depth(p_ref, dst_bvs, inds, start_vert, p_use_hardware_transform, p_item_index);
		}
	} else {
		// Regular batch fill
		// Write directly into unit_vertices at the target FVF stride
		if (is_multimesh) {
			get_this()->batch_fill_multimesh_tiered(p_ref, dst_bvs, inds, start_vert, p_use_hardware_transform, p_item_index);
		} else {
			get_this()->batch_fill_instance_tiered(p_ref, dst_bvs, inds, start_vert, p_use_hardware_transform, p_item_index);
		}
	}

	// Sync stitches counts
	if (stitch_count > 0 && raw_inds && inds) {
		raw_inds[0] = prev_last_index;
		raw_inds[1] = inds[0];
	}

	bdata.total_verts += incoming_verts;
	bdata.total_indices += total_requested_indices;
	_render_item_state.curr_batch->num_verts += incoming_verts;
	_render_item_state.curr_batch->num_indices += total_requested_indices;
	_render_item_state.consumed_uniform_vectors += incoming_uniform_vectors;
	return true;
}

template <typename T_API>
template <class T_SURFACE>
void RasterizerSceneBatcherCommon<T_API>::flush_render_batches(typename T_API::MaterialData *p_material_data, RS::PrimitiveType p_primitive, Batch3D &p_batch, bool p_transparent, uint64_t p_content_hash) {
	if (p_batch.num_verts == 0 || p_primitive == RS::PRIMITIVE_MAX) {
		bdata.reset_flush();
		return;
	}

	// Intercept batches flagged for the single-mesh direct draw fallback or static mesh loop lane.
	if (p_batch.fvf == BatcherEnums::FVF_UNBATCHED || p_batch.fvf == BatcherEnums::FVF_3D_SAME_MESH_LOOP) {
		bdata.fvf = p_batch.fvf;
		if (unlikely(!get_this()->batch_render_items(p_material_data, p_primitive, p_batch, p_transparent))) {
			p_batch.num_verts = 0;
			p_batch.num_indices = 0;
			_demote_item_refs_to_bypass<false, T_SURFACE>(p_batch.first_item_ref, p_batch.num_item_refs, p_transparent);
		} else {
			_calculate_draw_call_cost_or_flush(p_batch);
		}

		bdata.reset_flush();
		_render_item_state.consumed_uniform_vectors = 0;
		return;
	}

	// Compact multi-item BRI vertices to cell-local 16-bit GL_SHORT before upload.
	_compact_quantized_bri_vertices(p_batch);

	// Enforce two-strike admission for BRI batches
	uint64_t upload_hash = p_content_hash;
	if (upload_hash != 0 && p_batch.mpi_palette_capacity < 2) {
		if (!bdata.should_admit_to_persistent_pool(upload_hash)) {
			upload_hash = 0;
		}
	}

	// Upload batched VBOs
	if (unlikely(!get_this()->_batch_upload_buffers_3d(p_batch, upload_hash))) {
		bdata.reset_flush();
		_render_item_state.consumed_uniform_vectors = 0;
		_demote_batch_to_static_or_bypass<T_SURFACE>(p_batch, p_material_data, p_primitive, p_transparent);
		return;
	}

	// Delegate the API-specific state binding and multi-draw dispatching to the driver
	if (unlikely(!get_this()->batch_render_items(p_material_data, p_primitive, p_batch, p_transparent))) {
		p_batch.num_verts = 0;
		p_batch.num_indices = 0;
		p_batch.mpi_palette_capacity = 0;
		_demote_item_refs_to_bypass<false, T_SURFACE>(p_batch.first_item_ref, p_batch.num_item_refs, p_transparent);
	} else {
		_calculate_draw_call_cost_or_flush(p_batch);
	}

	// Reset VBO cursors
	bdata.reset_flush();
	_render_item_state.consumed_uniform_vectors = 0; // Release uniform locks for the next batch
}

template <typename T_API>
template <class T_SURFACE>
void RasterizerSceneBatcherCommon<T_API>::render_bypassed_items(bool p_transparent) {
	// Reset the tracker before bypassing
	_render_item_state.reset();
	bdata.fvf = BatcherEnums::FVF_UNBATCHED;

	if (!p_transparent) {
		for (uint32_t i = 0; i < (uint32_t)bdata.bypassed_opaque_items.size(); i++) {
			get_this()->render_single_item_immediate(static_cast<T_SURFACE *>(bdata.bypassed_opaque_items[i]));
		}
	} else {
		SortArray<BSortItem3D, SortTransparent> sorter{};
		sorter.sort(bdata.bypassed_transparent_items.ptr(), bdata.bypassed_transparent_items.size());

		for (uint32_t i = 0; i < (uint32_t)bdata.bypassed_transparent_items.size(); i++) {
			get_this()->render_single_item_immediate(static_cast<T_SURFACE *>(bdata.bypassed_transparent_items[i].item));
		}
	}
}

template <typename T_API>
template <class T_SURFACE>
void RasterizerSceneBatcherCommon<T_API>::_bypass_surface(T_SURFACE *p_surface, float p_depth, bool p_transparent) {
	if (!p_surface) {
		return;
	}

	// Deduplicate contiguous MultiMesh chunk demotions so RSII never renders
	// the entire MultiMesh multiple times in the same pass.
	if (!p_transparent) {
		if (
			!bdata.bypassed_opaque_items.is_empty() &&
			bdata.bypassed_opaque_items[bdata.bypassed_opaque_items.size() - 1] == (void *)p_surface
		) {
			return;
		}
		bdata.bypassed_opaque_items.push_back((void *)p_surface);
	} else {
		if (
			!bdata.bypassed_transparent_items.is_empty() &&
			bdata.bypassed_transparent_items[bdata.bypassed_transparent_items.size() - 1].item == (void *)p_surface
		) {
			return;
		}
		BSortItem3D bypassed_trans{};
		bypassed_trans.item = (void *)p_surface;
		bypassed_trans.depth = p_depth;
		bypassed_trans.priority = static_cast<int8_t>(p_surface->sort.priority);
		bdata.bypassed_transparent_items.push_back(bypassed_trans);
	}
}

template <typename T_API>
template <bool p_render_now, class T_SURFACE>
void RasterizerSceneBatcherCommon<T_API>::_demote_item_refs_to_bypass(uint32_t p_first_ref, uint32_t p_num_refs, bool p_transparent) {
	if (p_first_ref >= (uint32_t)bdata.item_refs.size()) {
		return;
	}
	const uint32_t end_ref = MIN(p_first_ref + p_num_refs, (uint32_t)bdata.item_refs.size());
	T_SURFACE *last_surface = nullptr;

	for (uint32_t r = p_first_ref; r < end_ref; r++) {
		T_SURFACE *surf = static_cast<T_SURFACE *>(bdata.item_refs[r].surface);
		// MultiMesh chunks share the same surface pointer across contiguous item_refs.
		// RSII draws all instances of the surface, so deduplicate per surface.
		if (!surf || surf == last_surface) {
			continue;
		}
		last_surface = surf;

		if constexpr (p_render_now) {
			get_this()->render_single_item_immediate(surf);
		} else {
			const float depth = (p_transparent && surf->owner) ? surf->owner->depth : 0.0f;
			_bypass_surface(surf, depth, p_transparent);
		}
	}
}

template <typename T_API>
template <class T_SURFACE>
void RasterizerSceneBatcherCommon<T_API>::_demote_batch_to_static_or_bypass(Batch3D &p_batch, typename T_API::MaterialData *p_material_data, RS::PrimitiveType p_primitive, bool p_transparent) {
	if (p_batch.first_item_ref >= (uint32_t)bdata.item_refs.size()) {
		p_batch.num_verts = 0;
		p_batch.num_indices = 0;
		return;
	}

	const BItemRef3D &first_ref = bdata.item_refs[p_batch.first_item_ref];
	T_SURFACE *first_surface = static_cast<T_SURFACE *>(first_ref.surface);

	if (p_batch.mpi_palette_capacity >= 2) {
		p_batch.mpi_palette_capacity = 0;
		if (first_surface && bdata.settings_use_single_mesh_draw && get_this()->batch_can_use_single_mesh_draw(first_surface)) {
			p_batch.fvf = BatcherEnums::FVF_3D_SAME_MESH_LOOP;
			p_batch.num_verts = first_ref.base_verts;
			p_batch.num_indices = first_ref.base_indices;
			p_batch.vbo_index = 0xFFFFFFFF;
			bdata.fvf = p_batch.fvf;
			_render_item_state.curr_batch = &p_batch;
			if (likely(get_this()->batch_render_items(p_material_data, p_primitive, p_batch, p_transparent))) {
				return;
			}
		}
	}

	// Demote individual surfaces to SMDD/SMSG (zero extra VRAM) when eligible.
	// Reserve RSII strictly for surfaces that cannot use static buffers.
	const uint32_t end_ref = MIN(p_batch.first_item_ref + p_batch.num_item_refs, (uint32_t)bdata.item_refs.size());
	Batch3D *saved_curr_batch = _render_item_state.curr_batch;
	for (uint32_t r = p_batch.first_item_ref; r < end_ref; r++) {
		const BItemRef3D &ref = bdata.item_refs[r];
		T_SURFACE *surf = static_cast<T_SURFACE *>(ref.surface);
		if (!surf || !surf->owner) {
			continue;
		}
		if (bdata.settings_use_single_mesh_draw && get_this()->batch_can_use_single_mesh_draw(surf)) {
			Batch3D static_batch{};
			static_batch.first_item_ref = r;
			static_batch.num_item_refs = 1;
			static_batch.num_verts = ref.base_verts;
			static_batch.num_indices = ref.base_indices;
			static_batch.vbo_index = 0xFFFFFFFF;
			static_batch.flags = p_batch.flags;
			static_batch.bounding_aabb = surf->owner->transformed_aabb;
			if (ref.instance_count > 1 || (p_batch.flags & BatcherEnums::BTF_3D_USES_INSTANCING)) {
				static_batch.fvf = BatcherEnums::FVF_3D_SAME_MESH_LOOP;
			} else {
				static_batch.fvf = BatcherEnums::FVF_UNBATCHED;
			}
			bdata.fvf = static_batch.fvf;
			_render_item_state.curr_batch = &static_batch;
			typename T_API::MaterialData *surf_mat = get_this()->batch_get_material_data(surf);
			if (likely(get_this()->batch_render_items(surf_mat, surf->primitive, static_batch, p_transparent))) {
				if (
					unlikely(batcher_debugger.is_enabled()) &&
					(bdata.pass_mode == BatcherEnums::PASS_MODE_COLOR || bdata.pass_mode == BatcherEnums::PASS_MODE_COLOR_TRANSPARENT)
				) {
					SceneBatcher3D::DebugLane3D demoted_lane = SceneBatcher3D::LANE_SMSG;
					if (static_batch.fvf == BatcherEnums::FVF_UNBATCHED) {
						demoted_lane = SceneBatcher3D::LANE_SMDD;
					}
					batcher_debugger.record_surface<T_SURFACE>(
						surf,
						demoted_lane,
						RSG::rasterizer->get_frame_number(),
						OS::get_singleton()->get_ticks_usec()
					);
				}
				continue;
			}
		}
		const float depth = (p_transparent && surf->owner) ? surf->owner->depth : 0.0f;
		_bypass_surface(surf, depth, p_transparent);
	}
	_render_item_state.curr_batch = saved_curr_batch;
	p_batch.num_verts = 0;
	p_batch.num_indices = 0;
}

template <typename T_API>
void RasterizerSceneBatcherCommon<T_API>::_software_transform_vertex(BatchVector3 &r_v, const Transform3D &p_tr) const {
	Vector3 vc(r_v.x, r_v.y, r_v.z);
	vc = p_tr.xform(vc);
	r_v.set(vc);
}

template <typename T_API>
void RasterizerSceneBatcherCommon<T_API>::_software_transform_normal(BatchNormal &r_n, const Transform3D &p_tr) const {
	const Basis cofactor = _compute_normal_cofactor(p_tr.basis);
	_software_transform_normal_precomputed(r_n, cofactor);
}

template <typename T_API>
void RasterizerSceneBatcherCommon<T_API>::_software_transform_normal_precomputed(BatchNormal &r_n, const Basis &p_cofactor) const {
	Vector3 nc;
	r_n.to(nc);
	nc = p_cofactor.xform(nc).normalized();
	r_n.set(nc);
}

template <typename T_API>
uint32_t RasterizerSceneBatcherCommon<T_API>::_get_effective_dynamic_vertex_limit() const {
	const bool is_depth_pass = (
		bdata.pass_mode == BatcherEnums::PASS_MODE_SHADOW ||
		bdata.pass_mode == BatcherEnums::PASS_MODE_DEPTH
	);
	const uint32_t limit = is_depth_pass
		? (bdata.settings_dynamic_vertex_limit * 4U)
		: bdata.settings_dynamic_vertex_limit;
	const uint32_t max_safe_verts = MIN((uint32_t)bdata.unit_vertices.max_size(), MAX_VERTICES_32);
	return MIN(limit, max_safe_verts);
}

template <typename T_API>
bool RasterizerSceneBatcherCommon<T_API>::_should_use_static_vbo_loop(uint32_t p_base_verts, uint32_t p_base_indices, uint32_t p_instances, bool p_is_multimesh, bool p_is_strip, uint32_t p_surf_flags) const {
	const uint32_t effective_limit = _get_effective_dynamic_vertex_limit();
	if (p_base_verts > effective_limit) {
		return true;
	}
	if (!p_is_multimesh) {
		return false;
	}

	if ((p_surf_flags & BatcherEnums::BTF_3D_PREVENT_VERTEX_BAKING) != 0) {
		return true;
	}

	const uint64_t max_safe_verts = MIN(static_cast<uint64_t>(bdata.unit_vertices.max_size()), MAX_VERTICES_64);
	if (
		static_cast<uint64_t>(p_base_verts) > max_safe_verts ||
		static_cast<uint64_t>(p_base_indices) > static_cast<uint64_t>(bdata.indices.max_size())
	) {
		return true;
	}

	// Route high-instance MultiMeshes directly to SMSG when MPI is unavailable.
	const uint64_t expanded_verts = static_cast<uint64_t>(p_base_verts) * static_cast<uint64_t>(p_instances);
	if (expanded_verts > static_cast<uint64_t>(bdata.settings_max_bri_group_verts)) {
		return true;
	}

	// Triangle strips with odd per-instance index counts flip
	// winding parity across stitched instances.
	if (p_is_strip && p_instances > 1 && (p_base_indices & 1U) != 0U) {
		return true;
	}

	return false;
}

template <typename T_API>
uint32_t RasterizerSceneBatcherCommon<T_API>::_compute_mpi_palette_capacity(uint32_t p_base_verts, uint32_t p_base_indices, bool p_is_strip) const {
	const uint32_t hw_cap = get_this()->_batch_get_mpi_palette_capacity();
	if (hw_cap < 2 || p_base_verts == 0) {
		return 0;
	}

	const uint32_t max_safe_verts = MIN(static_cast<uint32_t>(bdata.unit_vertices.max_size()), MAX_VERTICES_32);
	const uint32_t max_ibo_indices = static_cast<uint32_t>(bdata.indices.max_size());
	const uint32_t max_by_verts = max_safe_verts / p_base_verts;
	const uint32_t eff_idx_per_inst = p_base_indices + (p_is_strip ? 2U : 0U);
	const uint32_t max_by_inds = eff_idx_per_inst > 0 ? (max_ibo_indices / eff_idx_per_inst) : hw_cap;

	return MIN(hw_cap, MIN(max_by_verts, max_by_inds));
}

template <typename T_API>
bool RasterizerSceneBatcherCommon<T_API>::_should_use_mpi(uint32_t p_base_verts, uint32_t p_base_indices, uint32_t p_instances, bool p_is_multimesh, bool p_is_strip, bool p_is_dynamic, uint32_t p_surf_flags) const {
	// UV2 lightmap baking requires CPU UV2->position remapping and cannot use this.
	if (bdata.pass_mode == BatcherEnums::PASS_MODE_MATERIAL) {
		return false;
	}
	if (p_base_verts > _get_effective_dynamic_vertex_limit()) {
		return false;
	}
	// Triangle strips with odd per-instance index counts
	// flip winding parity across stitched instances.
	if (p_is_strip && (p_base_indices & 1U) != 0U) {
		return false;
	}
	if constexpr (!T_API::MPI_SUPPORTS_PER_INSTANCE_COLORS) {
		// MultiMeshes with per-instance colors require per-instance
		// color variation not carried in the matrix palette.
		if (p_is_multimesh && (p_surf_flags & BatcherEnums::BTF_3D_USES_COLORS) != 0) {
			return false;
		}
	}
	if (_compute_mpi_palette_capacity(p_base_verts, p_base_indices, p_is_strip) < 2) {
		return false;
	}

	// Route MultiMesh, PREVENT_VERTEX_BAKING, and dynamic small/medium meshes.
	return (
		p_is_multimesh ||
		p_is_dynamic ||
		((p_surf_flags & BatcherEnums::BTF_3D_PREVENT_VERTEX_BAKING) != 0)
	);
}

template <typename T_API>
void RasterizerSceneBatcherCommon<T_API>::_calculate_draw_call_cost_or_flush(Batch3D &p_batch, bool p_was_cached_vbo) const {
	if (
		p_was_cached_vbo ||
		p_batch.fvf == BatcherEnums::FVF_UNBATCHED ||
		p_batch.fvf == BatcherEnums::FVF_3D_SAME_MESH_LOOP
	) {
		// Cached VBO slots and static mesh draws do not upload dynamic staging data.
		return;
	}

	RasterizerSceneBatcherCommon<T_API> *self = const_cast<RasterizerSceneBatcherCommon<T_API> *>(this);

	// Calculate the cost of this call
	// and verify if we can keep it in the GPU "inventory."
	self->bdata.dynamic_upload_accumulator += (
		p_batch.num_verts * self->bdata.unit_vertices.get_unit_size_bytes()
	) + (p_batch.num_indices * sizeof(uint16_t));
	
	// Always increment,
	self->bdata.draw_call_accumulator++;

	if (
		(self->bdata.dynamic_upload_threshold_bytes > 0 && self->bdata.dynamic_upload_accumulator >= self->bdata.dynamic_upload_threshold_bytes) ||
		(self->bdata.max_batch_draw_call_count > 0 && self->bdata.draw_call_accumulator >= self->bdata.max_batch_draw_call_count)
	) {
		// It is safer to manually flush and drop
		// the inventory from the GPU than to keep it.
		self->get_this()->batch_threshold_flush();
		self->bdata.dynamic_upload_accumulator = 0;
		self->bdata.draw_call_accumulator = 0;
	}
}

template <typename T_API>
_FORCE_INLINE_ uint64_t RasterizerSceneBatcherCommon<T_API>::_compute_spatial_cell_id(const AABB &p_aabb) const {
	const Vector3 center = p_aabb.position + (p_aabb.size * 0.5f);
	const int32_t cx = static_cast<int32_t>(Math::floor(center.x * bdata.settings_bri_spatial_cell_inv_size));
	const int32_t cz = static_cast<int32_t>(Math::floor(center.z * bdata.settings_bri_spatial_cell_inv_size));
	uint64_t h = FNV1A_64_OFFSET_BASIS;
	h = _fnv1a_64_mix(h, static_cast<uint64_t>(static_cast<uint32_t>(cx)));
	h = _fnv1a_64_mix(h, static_cast<uint64_t>(static_cast<uint32_t>(cz)));
	return h;
}

template <typename T_API>
_FORCE_INLINE_ bool RasterizerSceneBatcherCommon<T_API>::_exceeds_bri_group_cap(const BItemJoined3D &p_joined, uint32_t p_incoming_verts, bool p_is_multimesh) const {
	if (p_is_multimesh || (p_joined.flags & BatcherEnums::BTF_3D_USES_INSTANCING) != 0) {
		return false;
	}
	return (
		p_joined.num_item_refs >= MAX_BRI_GROUP_ITEMS ||
		(p_joined.total_verts + p_incoming_verts) > bdata.settings_max_bri_group_verts
	);
}

template <typename T_API>
_FORCE_INLINE_ bool RasterizerSceneBatcherCommon<T_API>::_compact_quantized_bri_vertices(Batch3D &r_batch) {
	if (
		bdata.pass_mode == BatcherEnums::PASS_MODE_MATERIAL ||
		r_batch.num_item_refs <= 1 ||
		r_batch.mpi_palette_capacity >= 2 ||
		bdata.total_verts == 0
	) {
		return false;
	}

	const uint32_t src_stride = bdata.unit_vertices.get_unit_size_bytes();
	if (src_stride <= sizeof(BatchVector3)) {
		return false;
	}
	const uint32_t dst_stride = src_stride - QUANT_POS_BYTE_DELTA;
	const uint32_t tail_bytes = src_stride - static_cast<uint32_t>(sizeof(BatchVector3));

	const Vector3 half_extents = r_batch.bounding_aabb.size * 0.5f;
	const Vector3 center = r_batch.bounding_aabb.position + half_extents;
	const float max_extent = MAX(Math::abs(half_extents.x), MAX(Math::abs(half_extents.y), Math::abs(half_extents.z)));
	if (!Math::is_finite(max_extent) || max_extent <= 1e-4f || max_extent > 512.0f) {
		return false;
	}

	const float scale = max_extent / 32767.0f;
	const float inv_scale = 32767.0f / max_extent;

	uint8_t *base = const_cast<uint8_t *>(bdata.unit_vertices.get_data());
	for (uint32_t i = 0; i < bdata.total_verts; i++) {
		const uint8_t *src = base + (i * src_stride);
		uint8_t *dst = base + (i * dst_stride);

		const BatchVector3 src_pos = unaligned_read<BatchVector3>(src);

		const float qx = CLAMP((src_pos.x - center.x) * inv_scale, -32767.0f, 32767.0f);
		const float qy = CLAMP((src_pos.y - center.y) * inv_scale, -32767.0f, 32767.0f);
		const float qz = CLAMP((src_pos.z - center.z) * inv_scale, -32767.0f, 32767.0f);

		BatchVector3Q q_pos{};
		q_pos.x = static_cast<int16_t>(qx >= 0.0f ? (qx + 0.5f) : (qx - 0.5f));
		q_pos.y = static_cast<int16_t>(qy >= 0.0f ? (qy + 0.5f) : (qy - 0.5f));
		q_pos.z = static_cast<int16_t>(qz >= 0.0f ? (qz + 0.5f) : (qz - 0.5f));
		q_pos.pad = 0;

		// Copy tail attributes before overwriting when i == 0 so overlapping
		// source and destination ranges never clobber unread fields.
		memmove(dst + sizeof(BatchVector3Q), src + sizeof(BatchVector3), tail_bytes);
		memcpy(dst, &q_pos, sizeof(BatchVector3Q));
	}

	r_batch.use_quantized_pos = true;
	r_batch.quant_origin = center;
	r_batch.quant_scale = scale;
	bdata.unit_vertices.prepare(dst_stride);
	return true;
}

template <typename T_API>
_FORCE_INLINE_ void RasterizerSceneBatcherCommon<T_API>::_prepare_unit_vertices_for_fvf(BatcherEnums::FVF p_fvf, bool p_quantized) {
	const uint32_t q_delta = p_quantized ? QUANT_POS_BYTE_DELTA : 0U;
	switch (p_fvf) {
		case BatcherEnums::FVF_UNBATCHED:
		case BatcherEnums::FVF_3D_SAME_MESH_LOOP:
			break;
		case BatcherEnums::FVF_3D_DEPTH_MINIMAL:
		case BatcherEnums::FVF_DEPTH_ONLY:
			bdata.unit_vertices.prepare(sizeof(BatchVertex3DDepthMinimal) - q_delta);
			break;
		case BatcherEnums::FVF_3D_DEPTH_ALPHA_MINIMAL:
		case BatcherEnums::FVF_DEPTH_ALPHA:
			bdata.unit_vertices.prepare(sizeof(BatchVertex3DDepthAlphaMinimal) - q_delta);
			break;
		case BatcherEnums::FVF_3D_TIER1_BASE:
			bdata.unit_vertices.prepare(sizeof(BatchVertex3DTier1) - q_delta);
			break;
		case BatcherEnums::FVF_3D_TIER2_COLOR:
			bdata.unit_vertices.prepare(sizeof(BatchVertex3DTier2) - q_delta);
			break;
		case BatcherEnums::FVF_3D_TIER3_TANGENT:
			bdata.unit_vertices.prepare(sizeof(BatchVertex3DTier3) - q_delta);
			break;
		case BatcherEnums::FVF_3D_TIER4_PALETTE:
		case BatcherEnums::FVF_3D_PALETTE_INSTANCED:
		case BatcherEnums::FVF_INSTANCED:
		case BatcherEnums::FVF_REGULAR:
		default:
			bdata.unit_vertices.prepare(sizeof(BatchVertex3DTier4) - q_delta);
			break;
	}
}

template <typename T_API>
template <BatcherEnums::PassMode p_pass_mode>
_FORCE_INLINE_ uint32_t RasterizerSceneBatcherCommon<T_API>::_get_appropiate_batch_vertex_tier(uint32_t p_surf_flags) {
	uint32_t appropiate_batch_tier = sizeof(BatchVertex3DTier1);
	if constexpr (p_pass_mode == BatcherEnums::PASS_MODE_SHADOW || p_pass_mode == BatcherEnums::PASS_MODE_DEPTH) {
		if (p_surf_flags & BatcherEnums::BTF_3D_USES_ALPHA_CLIP) {
			appropiate_batch_tier = sizeof(BatchVertex3DDepthAlphaMinimal);
		} else {
			appropiate_batch_tier = sizeof(BatchVertex3DDepthMinimal);
		}
	} else if ((p_surf_flags & BatcherEnums::BTF_3D_USES_SKINNING) || get_this()->batch_requires_palette_fvf()) {
		appropiate_batch_tier = sizeof(BatchVertex3DTier4);
	} else if (p_surf_flags & BatcherEnums::BTF_3D_USES_TANGENTS) {
		appropiate_batch_tier = sizeof(BatchVertex3DTier3);
	} else if ((p_surf_flags & (BatcherEnums::BTF_3D_USES_COLORS | BatcherEnums::BTF_3D_USES_UV2)) || T_API::FORCE_BAKE_MODULATE) {
		appropiate_batch_tier = sizeof(BatchVertex3DTier2);
	}
	return appropiate_batch_tier;
}

template <typename T_API>
typename RasterizerSceneBatcherCommon<T_API>::Batch3D *RasterizerSceneBatcherCommon<T_API>::_batch_request_new(bool p_blank) {
	Batch3D *batch = bdata.batches.request();
	if (!batch) {
		bdata.batches.grow();
		batch = bdata.batches.request();
		if (unlikely(!batch)) {
			return nullptr;
		}
	}
	if (p_blank) {
		*batch = Batch3D();
	}
	return batch;
}
