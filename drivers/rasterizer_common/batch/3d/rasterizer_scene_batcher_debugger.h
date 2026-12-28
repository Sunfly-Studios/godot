/**************************************************************************/
/*  rasterizer_scene_batcher_debugger.h                                   */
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

#ifndef RASTERIZER_SCENE_BATCHER_DEBUGGER_H
#define RASTERIZER_SCENE_BATCHER_DEBUGGER_H

#include "core/config/project_settings.h"
#include "core/math/aabb.h"
#include "core/math/color.h"
#include "core/os/os.h"
#include "core/templates/flat_map.h"
#include "core/templates/local_vector.h"
#include "servers/rendering_server.h"
#include "rasterizer_scene_batcher_data.h"
#include "rasterizer_scene_batcher_types.h"

namespace SceneBatcher3D {

enum DebugLane3D : uint8_t {
	// Must be in sync with the main 3D batcher implementation
	LANE_BRI = 0,
	LANE_SMDD = 1,
	LANE_RSII = 2,
	LANE_SMSG = 3,
	LANE_MPI_HOMOGENEOUS = 4,
	LANE_MPI_HETEROGENEOUS = 5,
	LANE_MAX = 6,
};

struct DebugEntry3D {
	uintptr_t surface_key = 0;
	AABB aabb;
	DebugLane3D displayed_lane = LANE_RSII;
	uint64_t last_lane_change_usec = 0;
	uint64_t last_seen_frame = 0;
};

struct DebugBox3D {
	AABB aabb;
	BatchColor color;
};

// API-independent 3D batcher visual debugger state collector.
// Accumulates per-surface lane assignments across opaque and transparent color passes,
// updates world-space AABBs every frame, and applies a configurable hysteresis interval
// to lane color transitions.
class RasterizerSceneBatcherDebugger {
public:
	static constexpr float MIN_INTERVAL_SECONDS = 0.5f;
	static constexpr float MAX_INTERVAL_SECONDS = 4.0f;
	static constexpr float DEFAULT_INTERVAL_SECONDS = 1.48f;
	static constexpr uint64_t STALE_ENTRY_AGE_FRAMES = 60ULL;
	// Visibility layers 20..31 are reserved for editor overlays, gizmos, and debug grids.
	static constexpr uint32_t EDITOR_ONLY_LAYERS_MASK = 0xFFF00000U;

private:
	bool enabled = false;
	bool group_by_batch = false;
	uint64_t interval_usec = static_cast<uint64_t>(DEFAULT_INTERVAL_SECONDS * 1000000.0);
	uint64_t last_settings_frame = UINT64_MAX;
	BatchColor lane_colors[LANE_MAX];

	LocalVector<DebugEntry3D> entries;
	FlatMap<uintptr_t, uint32_t> entry_lookup;

	_FORCE_INLINE_ static bool _is_valid_aabb(const AABB &p_aabb);
	_FORCE_INLINE_ static DebugLane3D _classify_batch_lane(const Batch3D &p_batch);

	template <class T_SURFACE>
	_FORCE_INLINE_ static bool _is_debuggable_surface(const T_SURFACE *p_surface);

	void _record_entry(uintptr_t p_key, const AABB &p_aabb, DebugLane3D p_lane, uint64_t p_frame_number, uint64_t p_now_usec);

public:
	RasterizerSceneBatcherDebugger();

	void refresh_settings(uint64_t p_frame_number);
	void clear();

	_FORCE_INLINE_ bool is_enabled() const {
		return enabled;
	}

	template <class T_SURFACE>
	void record_surface(const T_SURFACE *p_surface, DebugLane3D p_lane, uint64_t p_frame_number, uint64_t p_now_usec);

	template <class T_SURFACE>
	void capture_pass(const BatchData3D &p_bdata, bool p_transparent, uint64_t p_frame_number);

	template <BatcherEnums::PassMode p_pass_mode, class T_SURFACE>
	void record_immediate_pass(T_SURFACE **p_surfaces, int p_count, uint64_t p_frame_number);

	void build_frame_boxes(uint64_t p_frame_number, LocalVector<DebugBox3D> &r_boxes);
};

} // namespace SceneBatcher3D

#include "rasterizer_scene_batcher_debugger.inc"

#endif // RASTERIZER_SCENE_BATCHER_DEBUGGER_H
