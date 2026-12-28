/**************************************************************************/
/*  rasterizer_scene_batcher_debugger.inc                                 */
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

namespace SceneBatcher3D {

inline RasterizerSceneBatcherDebugger::RasterizerSceneBatcherDebugger() {
	// Default colours
	lane_colors[LANE_BRI].set(0.2f, 0.5f, 1.0f, 1.0f); // Blue
	lane_colors[LANE_SMDD].set(0.2f, 0.75f, 0.8f, 1.0f); // Cyan
	lane_colors[LANE_RSII].set(0.2f, 0.9f, 0.3f, 1.0f); // Green
	lane_colors[LANE_SMSG].set(0.7f, 0.25f, 1.0f, 1.0f); // Purple
	lane_colors[LANE_MPI_HOMOGENEOUS].set(1.0f, 0.4f, 0.75f, 1.0f); // Pink
	lane_colors[LANE_MPI_HETEROGENEOUS].set(1.0f, 1.0f, 1.0f, 1.0f); // White
}

_FORCE_INLINE_ bool RasterizerSceneBatcherDebugger::_is_valid_aabb(const AABB &p_aabb) {
	return (
		Math::is_finite(p_aabb.position.x) && Math::is_finite(p_aabb.position.y) && Math::is_finite(p_aabb.position.z) &&
		Math::is_finite(p_aabb.size.x) && Math::is_finite(p_aabb.size.y) && Math::is_finite(p_aabb.size.z) &&
		p_aabb.size.x >= 0.0f && p_aabb.size.y >= 0.0f && p_aabb.size.z >= 0.0f &&
		p_aabb.size.length_squared() > 1e-6f
	);
}

template <class T_SURFACE>
_FORCE_INLINE_ bool RasterizerSceneBatcherDebugger::_is_debuggable_surface(const T_SURFACE *p_surface) {
	if (!p_surface || !p_surface->owner || !p_surface->owner->data) {
		return false;
	}
	if ((p_surface->owner->layer_mask & EDITOR_ONLY_LAYERS_MASK) != 0U) {
		return false;
	}

	// Exclude wireframe/line/point debug primitives such as hitboxes and collision shapes.
	if (
		p_surface->primitive == RS::PRIMITIVE_LINES ||
		p_surface->primitive == RS::PRIMITIVE_LINE_STRIP ||
		p_surface->primitive == RS::PRIMITIVE_POINTS
	) {
		return false;
	}
	return true;
}

_FORCE_INLINE_ DebugLane3D RasterizerSceneBatcherDebugger::_classify_batch_lane(const Batch3D &p_batch) {
	if (p_batch.fvf == BatcherEnums::FVF_UNBATCHED) {
		return LANE_SMDD;
	}
	if (p_batch.fvf == BatcherEnums::FVF_3D_SAME_MESH_LOOP) {
		return LANE_SMSG;
	}
	if (p_batch.fvf == BatcherEnums::FVF_3D_PALETTE_INSTANCED || p_batch.mpi_palette_capacity >= 2U) {
		return p_batch.is_heterogeneous_mpi ? LANE_MPI_HETEROGENEOUS : LANE_MPI_HOMOGENEOUS;
	}
	return LANE_BRI;
}

inline void RasterizerSceneBatcherDebugger::refresh_settings(uint64_t p_frame_number) {
	if (last_settings_frame == p_frame_number) {
		return;
	}
	last_settings_frame = p_frame_number;

	const bool next_enabled = static_cast<bool>(GLOBAL_GET("rendering/batching/debug/enable_3d_batcher_debugger"));
	if (!next_enabled) {
		if (enabled) {
			clear();
		}
		enabled = false;
		return;
	}

	enabled = true;

	const bool next_group_by_batch = static_cast<bool>(GLOBAL_GET("rendering/batching/debug/group_by_batch"));
	if (next_group_by_batch != group_by_batch) {
		group_by_batch = next_group_by_batch;
		clear();
	}

	const float interval_sec = CLAMP(
		static_cast<float>(GLOBAL_GET("rendering/batching/debug/lane_switch_interval_seconds")),
		MIN_INTERVAL_SECONDS,
		MAX_INTERVAL_SECONDS
	);
	interval_usec = static_cast<uint64_t>(static_cast<double>(interval_sec) * 1000000.0);

	lane_colors[LANE_BRI].set(static_cast<Color>(GLOBAL_GET("rendering/batching/debug/color_bri")));
	lane_colors[LANE_SMDD].set(static_cast<Color>(GLOBAL_GET("rendering/batching/debug/color_smdd")));
	lane_colors[LANE_RSII].set(static_cast<Color>(GLOBAL_GET("rendering/batching/debug/color_rsii")));
	lane_colors[LANE_SMSG].set(static_cast<Color>(GLOBAL_GET("rendering/batching/debug/color_smsg")));
	lane_colors[LANE_MPI_HOMOGENEOUS].set(static_cast<Color>(GLOBAL_GET("rendering/batching/debug/color_mpi_homogeneous")));
	lane_colors[LANE_MPI_HETEROGENEOUS].set(static_cast<Color>(GLOBAL_GET("rendering/batching/debug/color_mpi_heterogeneous")));
}

inline void RasterizerSceneBatcherDebugger::clear() {
	entries.clear();
	entry_lookup.clear();
}

inline void RasterizerSceneBatcherDebugger::_record_entry(uintptr_t p_key, const AABB &p_aabb, DebugLane3D p_lane, uint64_t p_frame_number, uint64_t p_now_usec) {
	if (!enabled || !_is_valid_aabb(p_aabb)) {
		return;
	}

	uint32_t *existing_idx = entry_lookup.find(p_key);
	if (existing_idx && *existing_idx < entries.size()) {
		DebugEntry3D &entry = entries[*existing_idx];
		// Skip duplicate submissions for the same owner/batch within the same frame.
		if (entry.last_seen_frame == p_frame_number) {
			return;
		}
		// Always refresh the world-space AABB every frame so moving objects never leave ghost boxes.
		entry.aabb = p_aabb;
		entry.last_seen_frame = p_frame_number;

		if (entry.displayed_lane != p_lane && p_now_usec >= entry.last_lane_change_usec) {
			if ((p_now_usec - entry.last_lane_change_usec) >= interval_usec) {
				entry.displayed_lane = p_lane;
				entry.last_lane_change_usec = p_now_usec;
			}
		}
		return;
	}

	DebugEntry3D new_entry{};
	new_entry.surface_key = p_key;
	new_entry.aabb = p_aabb;
	new_entry.displayed_lane = p_lane;
	new_entry.last_lane_change_usec = p_now_usec;
	new_entry.last_seen_frame = p_frame_number;

	const uint32_t new_idx = entries.size();
	entries.push_back(new_entry);
	entry_lookup.insert(p_key, new_idx);
}

template <class T_SURFACE>
inline void RasterizerSceneBatcherDebugger::record_surface(const T_SURFACE *p_surface, DebugLane3D p_lane, uint64_t p_frame_number, uint64_t p_now_usec) {
	if (!enabled || !_is_debuggable_surface(p_surface)) {
		return;
	}

	// Key by GeometryInstance owner so multi-surface meshes and material overlays emit a single AABB.
	const uintptr_t owner_key = reinterpret_cast<uintptr_t>(p_surface->owner);
	_record_entry(owner_key, p_surface->owner->transformed_aabb, p_lane, p_frame_number, p_now_usec);
}

template <BatcherEnums::PassMode p_pass_mode, class T_SURFACE>
inline void RasterizerSceneBatcherDebugger::record_immediate_pass(T_SURFACE **p_surfaces, int p_count, uint64_t p_frame_number) {
	if constexpr (p_pass_mode != BatcherEnums::PASS_MODE_COLOR && p_pass_mode != BatcherEnums::PASS_MODE_COLOR_TRANSPARENT) {
		return;
	}

	refresh_settings(p_frame_number);
	if (likely(!enabled) || !p_surfaces || p_count <= 0) {
		return;
	}

	const uint64_t now_usec = OS::get_singleton()->get_ticks_usec();
	for (int i = 0; i < p_count; i++) {
		const T_SURFACE *surf = p_surfaces[i];
		if (unlikely(!surf || !surf->owner)) {
			continue;
		}
		if constexpr (p_pass_mode == BatcherEnums::PASS_MODE_COLOR) {
			if (!(surf->flags & T_SURFACE::FLAG_PASS_OPAQUE)) {
				continue;
			}
		}
		record_surface<T_SURFACE>(surf, LANE_RSII, p_frame_number, now_usec);
	}
}

template <class T_SURFACE>
inline void RasterizerSceneBatcherDebugger::capture_pass(const BatchData3D &p_bdata, bool p_transparent, uint64_t p_frame_number) {
	if (!enabled) {
		return;
	}

	const uint64_t now_usec = OS::get_singleton()->get_ticks_usec();
	const uint32_t batch_count = static_cast<uint32_t>(p_bdata.batches.size());
	const uint32_t total_refs = static_cast<uint32_t>(p_bdata.item_refs.size());

	for (uint32_t b = 0; b < batch_count; b++) {
		const Batch3D &batch = p_bdata.batches[b];
		if (batch.num_verts == 0 || batch.first_item_ref >= total_refs) {
			continue;
		}

		const DebugLane3D lane = _classify_batch_lane(batch);
		const uint32_t end_ref = MIN(batch.first_item_ref + batch.num_item_refs, total_refs);

		const bool is_merged_lane = (
			lane == LANE_BRI ||
			lane == LANE_SMSG ||
			lane == LANE_MPI_HOMOGENEOUS ||
			lane == LANE_MPI_HETEROGENEOUS
		);

		if (group_by_batch && is_merged_lane && batch.num_item_refs > 1U) {
			AABB merged_aabb;
			bool has_valid_member = false;
			uintptr_t batch_key = static_cast<uintptr_t>(FNV1A_64_OFFSET_BASIS);
			batch_key ^= static_cast<uintptr_t>(lane) | (static_cast<uintptr_t>(p_transparent ? 1U : 0U) << 8);
			batch_key *= static_cast<uintptr_t>(FNV1A_64_PRIME);

			for (uint32_t r = batch.first_item_ref; r < end_ref; r++) {
				const T_SURFACE *surf = static_cast<const T_SURFACE *>(p_bdata.item_refs[r].surface);
				if (!_is_debuggable_surface(surf)) {
					continue;
				}
				const AABB &surf_aabb = surf->owner->transformed_aabb;
				if (!_is_valid_aabb(surf_aabb)) {
					continue;
				}
				if (!has_valid_member) {
					merged_aabb = surf_aabb;
					has_valid_member = true;
				} else {
					merged_aabb.merge_with(surf_aabb);
				}
				batch_key ^= reinterpret_cast<uintptr_t>(surf->owner);
				batch_key *= static_cast<uintptr_t>(FNV1A_64_PRIME);
			}

			if (has_valid_member) {
				// Tag LSB to keep merged batch keys disjoint from pointer-aligned owner keys.
				batch_key |= static_cast<uintptr_t>(1U);
				_record_entry(batch_key, merged_aabb, lane, p_frame_number, now_usec);
			}
			continue;
		}

		for (uint32_t r = batch.first_item_ref; r < end_ref; r++) {
			const T_SURFACE *surf = static_cast<const T_SURFACE *>(p_bdata.item_refs[r].surface);
			record_surface<T_SURFACE>(surf, lane, p_frame_number, now_usec);
		}
	}

	if (!p_transparent) {
		const uint32_t bypassed_count = p_bdata.bypassed_opaque_items.size();
		for (uint32_t i = 0; i < bypassed_count; i++) {
			const T_SURFACE *surf = static_cast<const T_SURFACE *>(p_bdata.bypassed_opaque_items[i]);
			record_surface<T_SURFACE>(surf, LANE_RSII, p_frame_number, now_usec);
		}
	} else {
		const uint32_t bypassed_count = p_bdata.bypassed_transparent_items.size();
		for (uint32_t i = 0; i < bypassed_count; i++) {
			const T_SURFACE *surf = static_cast<const T_SURFACE *>(p_bdata.bypassed_transparent_items[i].item);
			record_surface<T_SURFACE>(surf, LANE_RSII, p_frame_number, now_usec);
		}
	}
}

inline void RasterizerSceneBatcherDebugger::build_frame_boxes(uint64_t p_frame_number, LocalVector<DebugBox3D> &r_boxes) {
	r_boxes.clear();
	if (!enabled || entries.is_empty()) {
		return;
	}

	r_boxes.reserve(entries.size());

	uint32_t i = 0;
	while (i < entries.size()) {
		const DebugEntry3D &entry = entries[i];
		if (entry.last_seen_frame == p_frame_number) {
			DebugBox3D box{};
			box.aabb = entry.aabb;
			box.color = lane_colors[entry.displayed_lane];
			r_boxes.push_back(box);
			i++;
			continue;
		}

		if (p_frame_number > entry.last_seen_frame && (p_frame_number - entry.last_seen_frame) >= STALE_ENTRY_AGE_FRAMES) {
			const uint32_t last_idx = entries.size() - 1U;
			entry_lookup.erase(entry.surface_key);
			if (i != last_idx) {
				entries[i] = entries[last_idx];
				uint32_t *moved_idx = entry_lookup.find(entries[i].surface_key);
				if (moved_idx) {
					*moved_idx = i;
				} else {
					entry_lookup.insert(entries[i].surface_key, i);
				}
			}
			entries.resize(last_idx);
			continue;
		}

		i++;
	}
}

} // namespace SceneBatcher3D
