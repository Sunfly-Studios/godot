/**************************************************************************/
/*  rasterizer_scene_batcher_vbo_cache.h                                  */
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

#ifndef RASTERIZER_SCENE_BATCHER_VBO_CACHE_H
#define RASTERIZER_SCENE_BATCHER_VBO_CACHE_H

#include "core/templates/flat_map.h"
#include "core/templates/local_vector.h"
#include "rasterizer_scene_batcher_types.h"

namespace SceneBatcher3D {

// Persistent VBO/IBO slab cache, two-strike admission tracker, and tiered transient ring state.
struct BatchVBOCache3D {
	static constexpr uint32_t TRANSIENT_RING_SIZE = 6;
	static constexpr uint32_t SOFT_PERSISTENT_VBO_POOLS = 32; // in slab count
	static constexpr uint32_t HARD_PERSISTENT_VBO_POOLS = 96; // in slab count
	static constexpr uint32_t TRANSIENT_INITIAL_VBO_BYTES = 64U * 1024U;
	static constexpr uint32_t TRANSIENT_INITIAL_IBO_BYTES = 16U * 1024U;
	static constexpr uint64_t PERSISTENT_POOL_EVICT_AGE_FRAMES = 30;

	VBOPool transient_vbo_ring[TRANSIENT_RING_SIZE];
	uint32_t transient_ring_frame_index = 0;
	uint32_t transient_ring_advances_in_pass = 0;
	uint32_t transient_vbo_byte_offset = 0;
	uint32_t transient_ibo_byte_offset = 0;
	uint32_t transient_pass_vbo_bytes = 0;
	uint32_t transient_pass_ibo_bytes = 0;
	uint32_t transient_high_water_vbo_bytes = 0;
	uint32_t transient_high_water_ibo_bytes = 0;

	LocalVector<VBOPool> vbo_pool;
	FlatMap<uint64_t, CachedSlotLocation3D> vbo_slot_lookup;
	// Admission trackers: a BRI batch hash must appear in two
	// consecutive frames before being admitted into the persistent pool.
	FlatMap<uint64_t, uint8_t> prev_frame_cache_candidates;
	FlatMap<uint64_t, uint8_t> curr_frame_cache_candidates;
	uint32_t current_vbo_index = 0;
	uint32_t current_vbo_byte_offset = 0;
	uint32_t current_ibo_byte_offset = 0;
	uint32_t current_vbo_slot_index = 0;

	static uint32_t compute_transient_tier_bytes(uint32_t p_required_bytes, uint32_t p_initial_bytes, uint32_t p_max_bytes);
	void advance_transient_ring();
	bool should_admit_to_persistent_pool(uint64_t p_content_hash);
	void advance_persistent_admission_frame();
	int find_stale_vbo_pool(uint64_t p_current_frame) const;
	int find_lru_vbo_pool_prev_frame(uint64_t p_current_frame) const;
	void clear_pool_cached_slots(uint32_t p_pool_index, uint32_t p_from_slot = 0);
	void evict_stale_slots_in_pool(uint32_t p_pool_index, uint64_t p_current_frame);
	bool try_alloc_from_pool_freelist(uint32_t p_pool_index, uint32_t p_vbo_bytes, uint32_t p_ibo_bytes, uint32_t &r_vbo_ofs, uint32_t &r_ibo_ofs, uint32_t &r_slot_idx);
	uint32_t find_reusable_slot_index(uint32_t p_pool_index) const;
	bool is_transient_ring_exhausted_for_pass(uint32_t p_vbo_bytes, uint32_t p_ibo_bytes, uint32_t p_max_vbo_bytes, uint32_t p_max_ibo_bytes) const;
	void reset_transient_pass_counters();
	void invalidate_vbo_cache_pools();
};

} // namespace SceneBatcher3D

#include "rasterizer_scene_batcher_vbo_cache.inl"

#endif // RASTERIZER_SCENE_BATCHER_VBO_CACHE_H
