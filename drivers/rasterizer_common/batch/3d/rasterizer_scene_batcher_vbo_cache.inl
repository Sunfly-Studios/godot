/**************************************************************************/
/*  rasterizer_scene_batcher_vbo_cache.inl                                */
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

#ifndef RASTERIZER_SCENE_BATCHER_VBO_CACHE_INL
#define RASTERIZER_SCENE_BATCHER_VBO_CACHE_INL

namespace SceneBatcher3D {

inline uint32_t BatchVBOCache3D::compute_transient_tier_bytes(uint32_t p_required_bytes, uint32_t p_initial_bytes, uint32_t p_max_bytes) {
	uint32_t tier = MIN(p_initial_bytes, p_max_bytes);
	while (tier < p_required_bytes && tier < p_max_bytes) {
		if (tier > (p_max_bytes >> 1)) {
			tier = p_max_bytes;
			break;
		}
		tier <<= 1;
	}
	return MIN(tier, p_max_bytes);
}

inline void BatchVBOCache3D::advance_transient_ring() {
	transient_ring_frame_index = (transient_ring_frame_index + 1U) % TRANSIENT_RING_SIZE;
	transient_vbo_byte_offset = 0;
	transient_ibo_byte_offset = 0;
}

inline bool BatchVBOCache3D::should_admit_to_persistent_pool(uint64_t p_content_hash) {
	if (p_content_hash == 0) {
		return false;
	}
	curr_frame_cache_candidates.insert(p_content_hash, 1);
	return prev_frame_cache_candidates.find(p_content_hash) != nullptr;
}

inline void BatchVBOCache3D::advance_persistent_admission_frame() {
	// Rotates candidate sets at frame end so frame N's candidates become frame N+1's history.
	SWAP(prev_frame_cache_candidates, curr_frame_cache_candidates);
	curr_frame_cache_candidates.clear();
}

inline int BatchVBOCache3D::find_stale_vbo_pool(uint64_t p_current_frame) const {
	int lru_idx = -1;
	uint64_t oldest_frame = UINT64_MAX;
	for (uint32_t i = 0; i < vbo_pool.size(); i++) {
		if (
			vbo_pool[i].gl_vertex_buffer != 0 &&
			vbo_pool[i].gl_index_buffer != 0 &&
			p_current_frame > vbo_pool[i].last_used_frame &&
			(p_current_frame - vbo_pool[i].last_used_frame) >= PERSISTENT_POOL_EVICT_AGE_FRAMES &&
			vbo_pool[i].last_used_frame < oldest_frame
		) {
			oldest_frame = vbo_pool[i].last_used_frame;
			lru_idx = static_cast<int>(i);
		}
	}
	return lru_idx;
}

inline int BatchVBOCache3D::find_lru_vbo_pool_prev_frame(uint64_t p_current_frame) const {
	int lru_idx = -1;
	uint64_t oldest_frame = UINT64_MAX;
	for (uint32_t i = 0; i < vbo_pool.size(); i++) {
		if (
			vbo_pool[i].gl_vertex_buffer != 0 &&
			vbo_pool[i].gl_index_buffer != 0 &&
			vbo_pool[i].last_used_frame < p_current_frame &&
			vbo_pool[i].last_used_frame < oldest_frame
		) {
			oldest_frame = vbo_pool[i].last_used_frame;
			lru_idx = static_cast<int>(i);
		}
	}
	return lru_idx;
}

inline void BatchVBOCache3D::clear_pool_cached_slots(uint32_t p_pool_index, uint32_t p_from_slot) {
	if (p_pool_index >= vbo_pool.size()) {
		return;
	}
	LocalVector<CachedBatchSlot3D> &slots = vbo_pool[p_pool_index].cached_slots;
	if (p_from_slot >= slots.size()) {
		return;
	}
	for (uint32_t s = p_from_slot; s < slots.size(); s++) {
		const uint64_t h = slots[s].content_hash;
		if (h != 0) {
			const CachedSlotLocation3D *loc = vbo_slot_lookup.find(h);
			if (loc && loc->pool_index == p_pool_index && loc->slot_index == s) {
				vbo_slot_lookup.erase(h);
			}
		}
	}

	if (p_from_slot == 0) {
		slots.clear();
		vbo_pool[p_pool_index].free_vbo_blocks.clear();
		vbo_pool[p_pool_index].free_ibo_blocks.clear();
		vbo_pool[p_pool_index].vbo_bump_offset = 0;
		vbo_pool[p_pool_index].ibo_bump_offset = 0;
	} else {
		slots.resize(p_from_slot);
	}
}

// Evicts individual slots in a slab whose age exceeds PERSISTENT_POOL_EVICT_AGE_FRAMES
// and returns their VBO/IBO byte ranges to the slab's free-lists for in-place reuse.
inline void BatchVBOCache3D::evict_stale_slots_in_pool(uint32_t p_pool_index, uint64_t p_current_frame) {
	if (p_pool_index >= vbo_pool.size()) {
		return;
	}
	VBOPool &pool = vbo_pool[p_pool_index];
	for (uint32_t s = 0; s < pool.cached_slots.size(); s++) {
		CachedBatchSlot3D &slot = pool.cached_slots[s];
		if (
			slot.content_hash != 0 &&
			p_current_frame > slot.last_used_frame &&
			(p_current_frame - slot.last_used_frame) >= PERSISTENT_POOL_EVICT_AGE_FRAMES
		) {
			const CachedSlotLocation3D *loc = vbo_slot_lookup.find(slot.content_hash);
			if (loc && loc->pool_index == p_pool_index && loc->slot_index == s) {
				vbo_slot_lookup.erase(slot.content_hash);
			}
			if (slot.aligned_vbo_bytes > 0) {
				pool.free_vbo_blocks.push_back(FreeBlock3D{ slot.vbo_byte_offset, slot.aligned_vbo_bytes });
			}
			if (slot.aligned_ibo_bytes > 0) {
				pool.free_ibo_blocks.push_back(FreeBlock3D{ slot.ibo_byte_offset, slot.aligned_ibo_bytes });
			}
			slot.content_hash = 0;
		}
	}
}

// Attempts best-fit allocation from a slab's reclaimed VBO and IBO free-lists.
inline bool BatchVBOCache3D::try_alloc_from_pool_freelist(uint32_t p_pool_index, uint32_t p_vbo_bytes, uint32_t p_ibo_bytes, uint32_t &r_vbo_ofs, uint32_t &r_ibo_ofs, uint32_t &r_slot_idx) {
	if (p_pool_index >= vbo_pool.size()) {
		return false;
	}
	VBOPool &pool = vbo_pool[p_pool_index];
	if (pool.gl_vertex_buffer == 0 || pool.gl_index_buffer == 0) {
		return false;
	}
	if (pool.free_vbo_blocks.is_empty() || pool.free_ibo_blocks.is_empty()) {
		return false;
	}

	int best_v = -1;
	uint32_t best_v_size = UINT32_MAX;
	for (uint32_t i = 0; i < pool.free_vbo_blocks.size(); i++) {
		const uint32_t sz = pool.free_vbo_blocks[i].size;
		if (sz >= p_vbo_bytes && sz < best_v_size) {
			best_v_size = sz;
			best_v = static_cast<int>(i);
		}
	}
	if (best_v < 0) {
		return false;
	}

	int best_i = -1;
	uint32_t best_i_size = UINT32_MAX;
	for (uint32_t i = 0; i < pool.free_ibo_blocks.size(); i++) {
		const uint32_t sz = pool.free_ibo_blocks[i].size;
		if (sz >= p_ibo_bytes && sz < best_i_size) {
			best_i_size = sz;
			best_i = static_cast<int>(i);
		}
	}
	if (best_i < 0) {
		return false;
	}

	// Commit VBO block (split remainder if >= 64 bytes).
	FreeBlock3D &vb = pool.free_vbo_blocks[best_v];
	r_vbo_ofs = vb.offset;
	if ((vb.size - p_vbo_bytes) >= 64U) {
		vb.offset += p_vbo_bytes;
		vb.size -= p_vbo_bytes;
	} else {
		pool.free_vbo_blocks.remove_at_unordered(best_v);
	}

	// Commit IBO block (split remainder if >= 16 bytes).
	FreeBlock3D &ib = pool.free_ibo_blocks[best_i];
	r_ibo_ofs = ib.offset;
	if ((ib.size - p_ibo_bytes) >= 16U) {
		ib.offset += p_ibo_bytes;
		ib.size -= p_ibo_bytes;
	} else {
		pool.free_ibo_blocks.remove_at_unordered(best_i);
	}

	// Reuse an evicted slot index if available, otherwise append.
	r_slot_idx = find_reusable_slot_index(p_pool_index);
	return true;
}

inline uint32_t BatchVBOCache3D::find_reusable_slot_index(uint32_t p_pool_index) const {
	if (p_pool_index >= vbo_pool.size()) {
		return 0;
	}
	const LocalVector<CachedBatchSlot3D> &slots = vbo_pool[p_pool_index].cached_slots;
	for (uint32_t s = 0; s < slots.size(); s++) {
		if (slots[s].content_hash == 0) {
			return s;
		}
	}
	return slots.size();
}

inline bool BatchVBOCache3D::is_transient_ring_exhausted_for_pass(uint32_t p_vbo_bytes, uint32_t p_ibo_bytes, uint32_t p_max_vbo_bytes, uint32_t p_max_ibo_bytes) const {
	// If the ring has already advanced across all other slabs in this pass,
	// any upload that does not fit in the current slab would wrap and clobber
	// geometry queued earlier in the same pass.
	if (transient_ring_advances_in_pass < (TRANSIENT_RING_SIZE - 1U)) {
		return false;
	}
	const bool vbo_overflow = (p_vbo_bytes > p_max_vbo_bytes) || ((transient_vbo_byte_offset + p_vbo_bytes) > p_max_vbo_bytes);
	const bool ibo_overflow = (p_ibo_bytes > p_max_ibo_bytes) || ((transient_ibo_byte_offset + p_ibo_bytes) > p_max_ibo_bytes);
	return vbo_overflow || ibo_overflow;
}

inline void BatchVBOCache3D::reset_transient_pass_counters() {
	transient_ring_advances_in_pass = 0;
	transient_pass_vbo_bytes = 0;
	transient_pass_ibo_bytes = 0;
}

inline void BatchVBOCache3D::invalidate_vbo_cache_pools() {
	for (uint32_t i = 0; i < vbo_pool.size(); i++) {
		vbo_pool[i].cached_slots.clear();
		vbo_pool[i].free_vbo_blocks.clear();
		vbo_pool[i].free_ibo_blocks.clear();
		vbo_pool[i].vbo_bump_offset = 0;
		vbo_pool[i].ibo_bump_offset = 0;
	}
	current_vbo_index = 0;
	current_vbo_byte_offset = 0;
	current_ibo_byte_offset = 0;
	current_vbo_slot_index = 0;
	vbo_slot_lookup.clear();
	prev_frame_cache_candidates.clear();
	curr_frame_cache_candidates.clear();
}

} // namespace SceneBatcher3D

#endif // RASTERIZER_SCENE_BATCHER_VBO_CACHE_INL
