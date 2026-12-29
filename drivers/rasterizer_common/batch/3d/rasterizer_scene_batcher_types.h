/**************************************************************************/
/*  rasterizer_scene_batcher_types.h                                      */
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

#ifndef RASTERIZER_SCENE_BATCHER_TYPES_H
#define RASTERIZER_SCENE_BATCHER_TYPES_H

#include "core/math/aabb.h"
#include "core/math/basis.h"
#include "core/math/color.h"
#include "core/math/transform_3d.h"
#include "core/math/vector2.h"
#include "core/math/vector3.h"
#include "core/templates/local_vector.h"
#include "core/typedefs.h"
#include "drivers/rasterizer_common/batch/rasterizer_batcher_enum.h"
#include "servers/rendering_server.h"

#if defined(TOOLS_ENABLED) && defined(DEBUG_ENABLED)
#include "core/string/ustring.h"
#endif

// API-independent data types, vertex FVF payloads, and sizing constants shared across 3D scene batcher drivers.
namespace SceneBatcher3D {

// 3D and 2D POD Vector
struct BatchVector3 {
	float x, y, z;
	void set(float xx, float yy, float zz) {
		x = xx;
		y = yy;
		z = zz;
	}
	void set(const Vector3 &p_o) {
		x = p_o.x;
		y = p_o.y;
		z = p_o.z;
	}
	void to(Vector3 &r_o) const {
		r_o.x = x;
		r_o.y = y;
		r_o.z = z;
	}
};

struct BatchVector4 {
	float x, y, z, w;
	void set(float xx, float yy, float zz, float ww) {
		x = xx;
		y = yy;
		z = zz;
		w = ww;
	}
};

struct BatchVector2 {
	float x, y;
	void set(float xx, float yy) {
		x = xx;
		y = yy;
	}
	void set(const Vector2 &p_o) {
		x = p_o.x;
		y = p_o.y;
	}
};

// 32-bit color
struct BatchColor {
	uint8_t r, g, b, a;

	void set_white() {
		r = 255;
		g = 255;
		b = 255;
		a = 255;
	}
	void set(const Color &p_c) {
		r = (uint8_t)CLAMP(p_c.r * 255.0f, 0.0f, 255.0f);
		g = (uint8_t)CLAMP(p_c.g * 255.0f, 0.0f, 255.0f);
		b = (uint8_t)CLAMP(p_c.b * 255.0f, 0.0f, 255.0f);
		a = (uint8_t)CLAMP(p_c.a * 255.0f, 0.0f, 255.0f);
	}
	void set(float rr, float gg, float bb, float aa) {
		r = (uint8_t)CLAMP(rr * 255.0f, 0.0f, 255.0f);
		g = (uint8_t)CLAMP(gg * 255.0f, 0.0f, 255.0f);
		b = (uint8_t)CLAMP(bb * 255.0f, 0.0f, 255.0f);
		a = (uint8_t)CLAMP(aa * 255.0f, 0.0f, 255.0f);
	}
	bool operator==(const BatchColor &p_c) const {
		return (r == p_c.r) && (g == p_c.g) && (b == p_c.b) && (a == p_c.a);
	}
	bool operator!=(const BatchColor &p_c) const { return !(*this == p_c); }
	bool equals(const Color &p_c) const {
		return (r == (uint8_t)CLAMP(p_c.r * 255.0f, 0.0f, 255.0f)) &&
				(g == (uint8_t)CLAMP(p_c.g * 255.0f, 0.0f, 255.0f)) &&
				(b == (uint8_t)CLAMP(p_c.b * 255.0f, 0.0f, 255.0f)) &&
				(a == (uint8_t)CLAMP(p_c.a * 255.0f, 0.0f, 255.0f));
	}
	const uint8_t *get_data() const { return &r; }

#if defined(TOOLS_ENABLED) && defined(DEBUG_ENABLED)
	String to_string() const {
		return "{" + itos(r) + " " + itos(g) + " " + itos(b) + " " + itos(a) + "}";
	}
#endif
};

// Quantised 32-bit signed normalized normal (GL_BYTE)
struct BatchNormal {
	int8_t x, y, z, pad;

	_FORCE_INLINE_ static int8_t _quantize_snorm8(float p_v) {
		float c = CLAMP(p_v, -1.0f, 1.0f);
		return static_cast<int8_t>(c >= 0.0f ? (c * 127.0f + 0.5f) : (c * 127.0f - 0.5f));
	}

	void set(float xx, float yy, float zz) {
		x = _quantize_snorm8(xx);
		y = _quantize_snorm8(yy);
		z = _quantize_snorm8(zz);
		pad = 0;
	}
	void set(const Vector3 &p_o) {
		set(p_o.x, p_o.y, p_o.z);
	}
	void to(Vector3 &r_o) const {
		r_o.x = static_cast<float>(x) * (1.0f / 127.0f);
		r_o.y = static_cast<float>(y) * (1.0f / 127.0f);
		r_o.z = static_cast<float>(z) * (1.0f / 127.0f);
	}
};
static_assert(sizeof(BatchNormal) == 4, "BatchNormal must be 4 bytes.");

// Quantised 32-bit signed normalized tangent (GL_BYTE)
struct BatchTangent {
	int8_t x, y, z, w;

	void set(float xx, float yy, float zz, float ww) {
		x = BatchNormal::_quantize_snorm8(xx);
		y = BatchNormal::_quantize_snorm8(yy);
		z = BatchNormal::_quantize_snorm8(zz);
		w = BatchNormal::_quantize_snorm8(ww);
	}
};
static_assert(sizeof(BatchTangent) == 4, "BatchTangent must be 4 bytes.");

// Quantised 16-bit cell-local position (8 bytes aligned for GL_SHORT).
struct alignas(4) BatchVector3Q {
	int16_t x, y, z, pad;
};
static_assert(sizeof(BatchVector3Q) == 8, "BatchVector3Q must be 8 bytes.");

// CONSTANTS

// ID magic number that masks out bits 16-30 (instance base type) while preserving
// bit 31 (texture presence flag) so distinct meshes with identical materials can join.
static constexpr uint64_t MASK_ID = 0xFFFFFFFF8000FFFFULL;

// FNV-1a hash magic numbers
static constexpr uint64_t FNV1A_64_OFFSET_BASIS = 14695981039346656037ULL;
static constexpr uint32_t FNV1A_32_OFFSET_BASIS = 2166136261U;
static constexpr uint64_t FNV1A_64_PRIME = 1099511628211ULL;
static constexpr uint32_t FNV1A_32_PRIME = 16777619U;

// Maximum number of vertices
static constexpr uint32_t MAX_VERTICES_32 = 65535U;
static constexpr uint64_t MAX_VERTICES_64 = 65535ULL;

// World-space 2D (XZ) grid size (in metres) used to bucket static BRI groups
// so frustum-boundary membership churn stays localised.
static constexpr float BRI_SPATIAL_CELL_SIZE = 64.0f;
static constexpr float BRI_SPATIAL_CELL_INV_SIZE = 1.0f / BRI_SPATIAL_CELL_SIZE;

// Per-group vertex and item caps for heterogeneous BRI batches to bound
// worst-case CPU repack and GPU upload cost on frustum-edge misses.
static constexpr uint32_t MAX_BRI_GROUP_VERTS = 8192U;
static constexpr uint32_t MAX_BRI_GROUP_ITEMS = 64U;

// Number of stationary frames a moving surface must remain still before
// returning to static BRI cells.
static constexpr uint8_t DYNAMIC_COOLDOWN_FRAMES = 15U;

static constexpr uint32_t QUANT_POS_BYTE_DELTA = static_cast<uint32_t>(sizeof(BatchVector3) - sizeof(BatchVector3Q));

// ENUMS

// Used to determine whether we use hardware transform (none),
// software transform just a translate (no rotate or scale),
// or software transform all verts (full 3x3 basis + origin).
enum TransformMode3D : uint8_t {
	TM_3D_NONE = 0,
	TM_3D_TRANSLATE = 1,
	TM_3D_ORTHOGONAL = 2,
	TM_3D_UNIFORM_SCALE = 3,
	TM_3D_ALL = 4,
};

// FVF

// Simplest 3D FVF (Tier 1 - 24 bytes):
// local or baked position, quantized normal, and primary UV.
// This is always written to initially during prefill, and can be promoted
// to larger tiered FVFs during flush if secondary attributes are required.
struct alignas(4) BatchVertex3DTier1 {
	BatchVector3 pos;
	BatchNormal normal;
	BatchVector2 uv;
};
static_assert(sizeof(BatchVertex3DTier1) == 24, "BatchVertex3DTier1 must be 24 bytes.");

// Tier 2 (Colored - 36 bytes):
// incorporates baked vertex/albedo color and secondary UV2.
struct alignas(4) BatchVertex3DTier2 {
	BatchVector3 pos;
	BatchColor color;
	BatchNormal normal;
	BatchVector2 uv;
	BatchVector2 uv2;
};
static_assert(sizeof(BatchVertex3DTier2) == 36, "BatchVertex3DTier2 must be 36 bytes.");

// Tier 3 (Tangent - 40 bytes):
// adds quantized tangent vectors for normal-mapped surfaces.
struct alignas(4) BatchVertex3DTier3 {
	BatchVector3 pos;
	BatchColor color;
	BatchNormal normal;
	BatchTangent tangent;
	BatchVector2 uv;
	BatchVector2 uv2;
};
static_assert(sizeof(BatchVertex3DTier3) == 40, "BatchVertex3DTier3 must be 40 bytes.");

// Tier 4 (Skinned/Palette/Instanced - 64 bytes)
// Incorporates blend weights and matrix palette indices for hardware palette skinning or instancing.
struct alignas(GODOT_MIN_STACK_ALIGN) BatchVertex3DTier4 {
	BatchVector3 pos;
	BatchColor color;
	BatchNormal normal;
	BatchTangent tangent;
	uint8_t matrix_index[4];
	uint32_t pad0;
	BatchVector2 uv;
	BatchVector2 uv2;
	BatchVector4 weights;
};
static_assert(sizeof(BatchVertex3DTier4) == 64, "BatchVertex3DTier4 must be 64 bytes.");
static_assert(sizeof(BatchVertex3DTier4) % GODOT_MIN_STACK_ALIGN == 0, "BatchVertex3DTier4 alignment mismatch.");

// Minimal depth-only FVF (16 bytes)
struct alignas(GODOT_MIN_STACK_ALIGN) BatchVertex3DDepthMinimal {
	BatchVector3 pos;
	uint8_t matrix_index[4];
};
static_assert(sizeof(BatchVertex3DDepthMinimal) == 16, "BatchVertex3DDepthMinimal must be 16 bytes.");

// Minimal alpha-tested depth FVF (32 bytes)
// adds primary UV and weight for alpha scissor passes.
struct alignas(GODOT_MIN_STACK_ALIGN) BatchVertex3DDepthAlphaMinimal {
	BatchVector3 pos;
	uint8_t matrix_index[4];
	BatchVector2 uv;
	float weight;
	BatchColor color;
};
static_assert(sizeof(BatchVertex3DDepthAlphaMinimal) == 32, "BatchVertex3DDepthAlphaMinimal must be 32 bytes.");

// Legacy aliases for driver compatibility
using BatchVertex3D = BatchVertex3DTier4;
using BatchVertex3DInstanced = BatchVertex3DTier4;
using BatchVertex3DDepth = BatchVertex3DDepthMinimal;
using BatchVertex3DDepthAlpha = BatchVertex3DDepthAlphaMinimal;

// Represents a single draw call of aggregated geometry after two-stage packing.
struct Batch3D {
	uint32_t first_joined_index;
	uint32_t first_item_ref;
	uint32_t num_item_refs;
	uint32_t first_vert;
	uint32_t num_verts;
	uint32_t first_index;
	uint32_t num_indices;
	uint32_t vbo_index;
	uint32_t vbo_byte_offset;
	uint32_t ibo_byte_offset;
	// Maximum instances packed into the cached local-space MPI VBO template.
	uint32_t mpi_palette_capacity;
	BatcherEnums::FVF fvf;
	uint32_t flags;
	bool use_transient_vbo = false;
	bool use_quantized_pos = false;
	bool is_heterogeneous_mpi = false;
	Vector3 quant_origin;
	float quant_scale = 1.0f;
	AABB bounding_aabb;
};

// Items in a list to be sorted prior to joining.
// Caches world-space AABB for 3D heuristic look-ahead reordering.
struct BSortItem3D {
	// Have a function to keep as POD, rather than operator
	void assign(const BSortItem3D &o) {
		item = o.item;
		aabb = o.aabb;
		depth = o.depth;
		state_hash = o.state_hash;
		spatial_cell_id = o.spatial_cell_id;
		light_pair_hash = o.light_pair_hash;
		mesh_id = o.mesh_id;
		surface_index = o.surface_index;
		priority = o.priority;
		use_static_vbo_loop = o.use_static_vbo_loop;
		use_mpi = o.use_mpi;
		is_dynamic = o.is_dynamic;
	}
	void *item;
	AABB aabb;
	float depth;
	uint64_t state_hash;
	uint64_t spatial_cell_id;
	uint64_t light_pair_hash;
	uint32_t mesh_id;
	uint32_t surface_index;
	int8_t priority;
	bool use_static_vbo_loop;
	bool use_mpi;
	bool is_dynamic;
};

// Batch joined item may represent 1 or more surfaces sharing compatible render state.
// Separates logical grouping from physical VBO packing until the final flush.
struct BItemJoined3D {
	uint32_t first_item_ref;
	uint32_t num_item_refs;
	AABB bounding_aabb;

	// Bitmask defined in BatcherEnums::BatchFlags3D
	uint32_t flags;
	uint64_t state_hash;
	uint64_t spatial_cell_id;
	uint64_t light_pair_hash;
	uint64_t batch_content_hash;
	uint32_t mesh_id;
	uint32_t surface_index;
	uint32_t total_verts;
	uint32_t total_indices;
	uint32_t total_instances;
	uint32_t total_color_changes;
	int8_t priority;
	bool use_static_vbo_loop;
	bool use_mpi;
	bool is_heterogeneous_mpi;
	bool is_dynamic;

	// Single non-instanced items (or items that explicitly forbid CPU vertex baking)
	// use the GPU modelview matrix directly rather than paying CPU software-transform overhead.
	_FORCE_INLINE_ bool use_hardware_transform() const {
		return (
			use_static_vbo_loop ||
			(num_item_refs == 1) ||
			((flags & BatcherEnums::BTF_3D_PREVENT_VERTEX_BAKING) != 0 && !(flags & BatcherEnums::BTF_3D_USES_INSTANCING))
		);
	}
};

// Lightweight middleman holding pre-evaluated transform state and surface capacity
// so the downstream software transform knows exactly how much math to skip.
struct BItemRef3D {
	void *surface;
	Transform3D transform;
	Basis normal_cofactor;
	BatchColor modulate;
	TransformMode3D transform_mode;
	bool flip_winding;
	uint32_t base_verts;
	uint32_t base_indices;
	uint32_t instance_offset;
	uint32_t instance_count;
};

// Holds a batch candidate for joining with other batches.
struct BJoinCandidate3D {
	const BSortItem3D *sort_item = nullptr;
	RS::PrimitiveType primitive = RS::PRIMITIVE_MAX;
	uint32_t surf_flags = 0;
	bool is_multimesh = false;
	bool is_strip = false;
	uint32_t incoming_verts = 0;
	uint32_t incoming_indices = 0;
	uint32_t join_stitch_indices = 0;
	uint32_t max_safe_verts = 0;
	uint32_t usable_vbo_bytes = 0;
	uint32_t max_ibo_indices = 0;
};

// Limits for the 3D batcher
struct BatchLimits {
	uint32_t max_vertices_per_buffer = MAX_VERTICES_32;
	uint32_t max_indices_per_buffer = 131072U;
	uint32_t max_vbo_bytes = 2U * 1024U * 1024U;
};

// Struct for static cache batching
struct CachedBatchSlot3D {
	uint64_t content_hash = 0;
	uint32_t vbo_byte_offset = 0;
	uint32_t ibo_byte_offset = 0;
	uint32_t aligned_vbo_bytes = 0;
	uint32_t aligned_ibo_bytes = 0;
	uint32_t num_verts = 0;
	uint32_t num_indices = 0;
	BatcherEnums::FVF fvf = BatcherEnums::FVF_3D_TIER1_BASE;
	uint32_t flags = 0;
	bool use_quantized_pos = false;
	Vector3 quant_origin;
	float quant_scale = 1.0f;
	uint64_t last_used_frame = 0;
};

// Compact locator for cache VBO slot lookup
struct CachedSlotLocation3D {
	uint32_t pool_index = 0;
	uint32_t slot_index = 0;
};

// Reclaimed byte range inside a persistent VBO or IBO slab.
struct FreeBlock3D {
	uint32_t offset = 0;
	uint32_t size = 0;
};

// Tracker for VBOs
struct VBOPool {
	uint32_t gl_vertex_buffer = 0;
	uint32_t gl_index_buffer = 0;
	uint32_t vbo_capacity_bytes = 0;
	uint32_t ibo_capacity_bytes = 0;
	uint32_t vbo_bump_offset = 0;
	uint32_t ibo_bump_offset = 0;
	uint64_t last_used_frame = 0;
	LocalVector<CachedBatchSlot3D> cached_slots;
	LocalVector<FreeBlock3D> free_vbo_blocks;
	LocalVector<FreeBlock3D> free_ibo_blocks;
};

// Precomputed world-space culling volume for omni (sphere) and spot (sphere + cone) positional lights.
struct PositionalLightCullData {
	Vector3 position;
	Vector3 direction; // Normalised forward emission axis (spot lights only).
	float radius = 0.0f;
	float radius_sq = 0.0f;
	float cos_angle = -1.0f;
	float sin_angle = 0.0f;
	bool is_spot = false;
};

} // namespace SceneBatcher3D

#endif // RASTERIZER_SCENE_BATCHER_TYPES_H
