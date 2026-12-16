/**************************************************************************/
/*  rasterizer_canvas_batcher_types.h                                     */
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

#ifndef RASTERIZER_CANVAS_BATCHER_TYPES_H
#define RASTERIZER_CANVAS_BATCHER_TYPES_H

#include "core/math/color.h"
#include "core/math/rect2.h"
#include "core/math/vector2.h"
#include "core/templates/local_vector.h"
#include "core/templates/rid.h"
#include "core/templates/vector.h"
#include "core/typedefs.h"
#include "drivers/rasterizer_common/batch/rasterizer_batcher_enum.h"
#include "servers/rendering/renderer_canvas_render.h"

#if defined(TOOLS_ENABLED) && defined(DEBUG_ENABLED)
#include "core/string/ustring.h"
#endif

// API-independent data types and vertex FVF payloads shared across 2D canvas batcher drivers.
namespace CanvasBatcher2D {

// used to determine whether we use hardware transform (none)
// software transform all verts, or software transform just a translate
// (no rotate or scale)
enum TransformMode {
	TM_NONE,
	TM_ALL,
	TM_TRANSLATE,
};

// pod versions of vector and color and RID, need to be 32 bit for vertex format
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
	void to(Vector2 &r_o) const {
		r_o.x = x;
		r_o.y = y;
	}
};

// Updated from `float`s
// to `uint8_t`s for performance.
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

// simplest FVF - local or baked position
struct BatchVertex {
	// must be 32 bit pod
	BatchVector2 pos;
	BatchVector2 uv;
};

// simple FVF but also incorporating baked color
struct BatchVertexColored {
	BatchVector2 pos;
	BatchVector2 uv;

	// must be 32-bit pod
	BatchColor col;
};

// if we are using normal mapping, we need light angles to be sent
struct BatchVertexLightAngled {
	BatchVector2 pos;
	BatchVector2 uv;
	BatchColor col;

	// must be pod
	float light_angle;
};

// CUSTOM SHADER vertex formats. These are larger but will probably
// be needed with custom shaders in order to have the data accessible in the shader.

// if we are using COLOR in vertex shader but not position (VERTEX)
struct BatchVertexModulated {
	BatchVector2 pos;
	BatchVector2 uv;
	BatchColor col;
	BatchColor modulate;
};

struct BatchTransform {
	BatchVector2 translate;
	BatchVector2 basis[2];
};

// last resort, specially for custom shader, we put everything possible into a huge FVF
// not very efficient, but better than no batching at all.
struct BatchVertexLarge {
	BatchVector2 pos;
	BatchVector2 uv;
	BatchColor col;
	BatchColor modulate;

	// must be pod
	BatchTransform transform;
};

// Batch should be as small as possible, and ideally nicely aligned (is 32 bytes at the moment)
struct Batch {
	BatcherEnums::BatchType type; // should be 16 bit
	uint16_t batch_texture_id;

	// also item reference number
	RendererCanvasRender::Item::Command *first_command;

	// in the case of DEFAULT, this is num commands.
	// with rects, is number of command and rects.
	// with lines, is number of lines
	uint32_t num_commands;

	// first vertex of this batch in the vertex lists
	uint32_t first_vert;

	BatchColor color;

	const RendererCanvasRender::Item *item;
};

struct BatchTex {
	// TODO: update this. Right now we only handle texture and normal, which should be merged into a single canvas texture
	//			we should also switch to RS::CanvasItemTextureFilter and RS::CanvasItemTextureRepeat

	enum TileMode : uint32_t {
		TILE_OFF,
		TILE_NORMAL,
		TILE_FORCE_REPEAT,
	};
	RID RID_texture;
	RID RID_normal;
	TileMode tile_mode;
	BatchVector2 tex_pixel_size;
	uint32_t flags;
};

// items in a list to be sorted prior to joining
struct BSortItem {
	// have a function to keep as pod, rather than operator
	void assign(const BSortItem &o) {
		item = o.item;
		z_index = o.z_index;
	}
	RendererCanvasRender::Item *item;
	int z_index;
};

// batch item may represent 1 or more items
struct BItemJoined {
	uint32_t first_item_ref;
	uint32_t num_item_refs;

	Rect2 bounding_rect;

	// note the z_index  may only be correct for the first of the joined item references
	// this has implications for light culling with z ranged lights.
	int16_t z_index;

	// these are defined in BatcherEnums::BatchFlags
	uint16_t flags;

	// we are always splitting items with lots of commands,
	// and items with unhandled primitives (default)
	bool use_hardware_transform() const { return num_item_refs == 1; }
};

struct BItemRef {
	RendererCanvasRender::Item *item;
	Color final_modulate;
};

struct BLightRegion {
	void reset() {
		light_bitfield = 0;
		shadow_bitfield = 0;
		too_many_lights = false;
	}
	uint64_t light_bitfield;
	uint64_t shadow_bitfield;
	bool too_many_lights; // we can only do light region optimization if there are 64 or less lights
};

struct PolyData {
	LocalVector<int> indices;
	LocalVector<Point2> points;
	LocalVector<Color> colors;
	LocalVector<Point2> uvs;
	Vector<int> bones;
	Vector<float> weights;
};

struct PolygonBuffers {
	uint32_t vertex_buffer = 0;
	uint32_t index_buffer = 0;
	uint32_t count = 0;
	bool color_disabled = false;
	Color color;

	// Cached layout offsets required for dynamic binding during drawing
	uint32_t stride = 0;
	uint32_t color_offset = 0;
	uint32_t uv_offset = 0;
	uint32_t bones_offset = 0;
	uint32_t weights_offset = 0;

	bool has_colors = false;
	bool has_uvs = false;
	bool has_bones = false;
};

static constexpr float QUAD_VERTICES[8] = {
	0.0f, 0.0f,
	0.0f, 1.0f,
	1.0f, 1.0f,
	1.0f, 0.0f
};

#define _CANVAS_NINEPATCH_EIDX(y, x) ((y) * 4 + (x))
static constexpr uint8_t NINEPATCH_ELEMENTS[3 * 2 * 9] = {
	// first row
	_CANVAS_NINEPATCH_EIDX(0, 0), _CANVAS_NINEPATCH_EIDX(0, 1), _CANVAS_NINEPATCH_EIDX(1, 1),
	_CANVAS_NINEPATCH_EIDX(1, 1), _CANVAS_NINEPATCH_EIDX(1, 0), _CANVAS_NINEPATCH_EIDX(0, 0),

	_CANVAS_NINEPATCH_EIDX(0, 1), _CANVAS_NINEPATCH_EIDX(0, 2), _CANVAS_NINEPATCH_EIDX(1, 2),
	_CANVAS_NINEPATCH_EIDX(1, 2), _CANVAS_NINEPATCH_EIDX(1, 1), _CANVAS_NINEPATCH_EIDX(0, 1),

	_CANVAS_NINEPATCH_EIDX(0, 2), _CANVAS_NINEPATCH_EIDX(0, 3), _CANVAS_NINEPATCH_EIDX(1, 3),
	_CANVAS_NINEPATCH_EIDX(1, 3), _CANVAS_NINEPATCH_EIDX(1, 2), _CANVAS_NINEPATCH_EIDX(0, 2),

	// second row
	_CANVAS_NINEPATCH_EIDX(1, 0), _CANVAS_NINEPATCH_EIDX(1, 1), _CANVAS_NINEPATCH_EIDX(2, 1),
	_CANVAS_NINEPATCH_EIDX(2, 1), _CANVAS_NINEPATCH_EIDX(2, 0), _CANVAS_NINEPATCH_EIDX(1, 0),

	// center field
	_CANVAS_NINEPATCH_EIDX(1, 2), _CANVAS_NINEPATCH_EIDX(1, 3), _CANVAS_NINEPATCH_EIDX(2, 3),
	_CANVAS_NINEPATCH_EIDX(2, 3), _CANVAS_NINEPATCH_EIDX(2, 2), _CANVAS_NINEPATCH_EIDX(1, 2),

	// third row
	_CANVAS_NINEPATCH_EIDX(2, 0), _CANVAS_NINEPATCH_EIDX(2, 1), _CANVAS_NINEPATCH_EIDX(3, 1),
	_CANVAS_NINEPATCH_EIDX(3, 1), _CANVAS_NINEPATCH_EIDX(3, 0), _CANVAS_NINEPATCH_EIDX(2, 0),

	_CANVAS_NINEPATCH_EIDX(2, 1), _CANVAS_NINEPATCH_EIDX(2, 2), _CANVAS_NINEPATCH_EIDX(3, 2),
	_CANVAS_NINEPATCH_EIDX(3, 2), _CANVAS_NINEPATCH_EIDX(3, 1), _CANVAS_NINEPATCH_EIDX(2, 1),

	_CANVAS_NINEPATCH_EIDX(2, 2), _CANVAS_NINEPATCH_EIDX(2, 3), _CANVAS_NINEPATCH_EIDX(3, 3),
	_CANVAS_NINEPATCH_EIDX(3, 3), _CANVAS_NINEPATCH_EIDX(3, 2), _CANVAS_NINEPATCH_EIDX(2, 2),

	// center field
	_CANVAS_NINEPATCH_EIDX(1, 1), _CANVAS_NINEPATCH_EIDX(1, 2), _CANVAS_NINEPATCH_EIDX(2, 2),
	_CANVAS_NINEPATCH_EIDX(2, 2), _CANVAS_NINEPATCH_EIDX(2, 1), _CANVAS_NINEPATCH_EIDX(1, 1)
};
#undef _CANVAS_NINEPATCH_EIDX

} // namespace CanvasBatcher2D

#endif // RASTERIZER_CANVAS_BATCHER_TYPES_H
