/**************************************************************************/
/*  rasterizer_canvas_batcher_math.h                                      */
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

#ifndef RASTERIZER_CANVAS_BATCHER_MATH_H
#define RASTERIZER_CANVAS_BATCHER_MATH_H

#include "core/math/math_funcs.h"
#include "core/math/rect2.h"
#include "core/math/transform_2d.h"
#include "core/math/transform_3d.h"
#include "core/math/vector2.h"
#include "core/templates/vector.h"
#include "rasterizer_canvas_batcher_types.h"
#include "servers/rendering/renderer_canvas_render.h"

namespace CanvasBatcher2D {

_FORCE_INLINE_ void _update_transform_2d_to_mat4(const Transform2D &p_transform, float *p_mat4) {
	p_mat4[0] = p_transform.columns[0][0];
	p_mat4[1] = p_transform.columns[0][1];
	p_mat4[2] = 0;
	p_mat4[3] = 0;
	p_mat4[4] = p_transform.columns[1][0];
	p_mat4[5] = p_transform.columns[1][1];
	p_mat4[6] = 0;
	p_mat4[7] = 0;
	p_mat4[8] = 0;
	p_mat4[9] = 0;
	p_mat4[10] = 1;
	p_mat4[11] = 0;
	p_mat4[12] = p_transform.columns[2][0];
	p_mat4[13] = p_transform.columns[2][1];
	p_mat4[14] = 0;
	p_mat4[15] = 1;
}

_FORCE_INLINE_ void _update_transform_2d_to_mat2x4(const Transform2D &p_transform, float *p_mat2x4) {
	p_mat2x4[0] = p_transform.columns[0][0];
	p_mat2x4[1] = p_transform.columns[1][0];
	p_mat2x4[2] = 0;
	p_mat2x4[3] = p_transform.columns[2][0];

	p_mat2x4[4] = p_transform.columns[0][1];
	p_mat2x4[5] = p_transform.columns[1][1];
	p_mat2x4[6] = 0;
	p_mat2x4[7] = p_transform.columns[2][1];
}

_FORCE_INLINE_ void _update_transform_2d_to_mat2x3(const Transform2D &p_transform, float *p_mat2x3) {
	p_mat2x3[0] = p_transform.columns[0][0];
	p_mat2x3[1] = p_transform.columns[0][1];
	p_mat2x3[2] = p_transform.columns[1][0];
	p_mat2x3[3] = p_transform.columns[1][1];
	p_mat2x3[4] = p_transform.columns[2][0];
	p_mat2x3[5] = p_transform.columns[2][1];
}

_FORCE_INLINE_ void _update_transform_to_mat4(const Transform3D &p_transform, float *p_mat4) {
	p_mat4[0] = p_transform.basis.rows[0][0];
	p_mat4[1] = p_transform.basis.rows[1][0];
	p_mat4[2] = p_transform.basis.rows[2][0];
	p_mat4[3] = 0;
	p_mat4[4] = p_transform.basis.rows[0][1];
	p_mat4[5] = p_transform.basis.rows[1][1];
	p_mat4[6] = p_transform.basis.rows[2][1];
	p_mat4[7] = 0;
	p_mat4[8] = p_transform.basis.rows[0][2];
	p_mat4[9] = p_transform.basis.rows[1][2];
	p_mat4[10] = p_transform.basis.rows[2][2];
	p_mat4[11] = 0;
	p_mat4[12] = p_transform.origin.x;
	p_mat4[13] = p_transform.origin.y;
	p_mat4[14] = p_transform.origin.z;
	p_mat4[15] = 1;
}

// Normalises destination/source rect coordinates for immediate TYPE_RECT and TYPE_MULTIRECT draws.
_FORCE_INLINE_ void _resolve_rect_draw_coords(const Rect2 &p_rect, const Rect2 &p_source, uint32_t p_flags, const Size2 &p_texpixel_size, bool p_valid_tex, bool p_apply_flip_v, Rect2 &r_src_rect, Rect2 &r_dst_rect) {
	r_dst_rect = Rect2(p_rect.position, p_rect.size);
	if (r_dst_rect.size.width < 0) {
		r_dst_rect.position.x += r_dst_rect.size.width;
		r_dst_rect.size.width *= -1;
	}
	if (r_dst_rect.size.height < 0) {
		r_dst_rect.position.y += r_dst_rect.size.height;
		r_dst_rect.size.height *= -1;
	}

	if (!p_valid_tex) {
		r_src_rect = Rect2(0, 0, 1, 1);
		return;
	}

	r_src_rect = (p_flags & RendererCanvasRender::CANVAS_RECT_REGION)
			? Rect2(p_source.position * p_texpixel_size, p_source.size * p_texpixel_size)
			: Rect2(0, 0, 1, 1);

	if (p_flags & RendererCanvasRender::CANVAS_RECT_FLIP_H) {
		// Shift origin right, then flip.
		r_src_rect.position.x += r_src_rect.size.x;
		r_src_rect.size.x *= -1;
	}

	if (p_apply_flip_v && (p_flags & RendererCanvasRender::CANVAS_RECT_FLIP_V)) {
		// Shift origin down, then flip.
		r_src_rect.position.y += r_src_rect.size.y;
		r_src_rect.size.y *= -1;
	}

	if (p_flags & RendererCanvasRender::CANVAS_RECT_TRANSPOSE) {
		r_dst_rect.size.x *= -1; // Encoded into DST_RECT.z for the shader to interpret
	}
}

// Builds the 16-vertex interleaved (x, y, u, v) buffer for an immediate NinePatch draw.
_FORCE_INLINE_ void _build_ninepatch_vertex_buffer(const RendererCanvasRender::Item::CommandNinePatch *p_np, const Size2 &p_texpixel_size, const Size2i &p_texture_size, int p_ninepatch_mode, float r_buffer[64]) {
	Rect2 source = p_np->source;
	if (source.size.x == 0 && source.size.y == 0) {
		source.size.x = p_texture_size.x;
		source.size.y = p_texture_size.y;
	}

	float screen_scale = 1.0f;
	if ((p_ninepatch_mode == 1) && !Math::is_zero_approx(source.size.x) && !Math::is_zero_approx(source.size.y)) {
		screen_scale = MIN(p_np->rect.size.x / source.size.x, p_np->rect.size.y / source.size.y);
		screen_scale = MIN(1.0f, screen_scale);
	}

	// Margin clamping
	float draw_margin_left = p_np->margin[SIDE_LEFT] * screen_scale;
	float draw_margin_right = p_np->margin[SIDE_RIGHT] * screen_scale;
	float draw_margin_top = p_np->margin[SIDE_TOP] * screen_scale;
	float draw_margin_bottom = p_np->margin[SIDE_BOTTOM] * screen_scale;

	if (draw_margin_left + draw_margin_right > p_np->rect.size.x) {
		float ratio = p_np->rect.size.x / (draw_margin_left + draw_margin_right);
		draw_margin_left *= ratio;
		draw_margin_right *= ratio;
	}

	if (draw_margin_top + draw_margin_bottom > p_np->rect.size.y) {
		float ratio = p_np->rect.size.y / (draw_margin_top + draw_margin_bottom);
		draw_margin_top *= ratio;
		draw_margin_bottom *= ratio;
	}

	float tex_margin_left = p_np->margin[SIDE_LEFT];
	float tex_margin_right = p_np->margin[SIDE_RIGHT];
	float tex_margin_top = p_np->margin[SIDE_TOP];
	float tex_margin_bottom = p_np->margin[SIDE_BOTTOM];

	// NPOT bleed inset
	constexpr float EPS = 0.01f;
	float u[4] = {
		static_cast<float>(source.position.x),
		static_cast<float>(source.position.x + tex_margin_left + (tex_margin_left > 0 ? EPS : 0)),
		static_cast<float>(source.position.x + source.size.x - tex_margin_right - (tex_margin_right > 0 ? EPS : 0)),
		static_cast<float>(source.position.x + source.size.x)
	};
	float v[4] = {
		static_cast<float>(source.position.y),
		static_cast<float>(source.position.y + tex_margin_top + (tex_margin_top > 0 ? EPS : 0)),
		static_cast<float>(source.position.y + source.size.y - tex_margin_bottom - (tex_margin_bottom > 0 ? EPS : 0)),
		static_cast<float>(source.position.y + source.size.y)
	};
	float x[4] = {
		static_cast<float>(p_np->rect.position.x),
		static_cast<float>(p_np->rect.position.x + draw_margin_left),
		static_cast<float>(p_np->rect.position.x + p_np->rect.size.x - draw_margin_right),
		static_cast<float>(p_np->rect.position.x + p_np->rect.size.x)
	};
	float y[4] = {
		static_cast<float>(p_np->rect.position.y),
		static_cast<float>(p_np->rect.position.y + draw_margin_top),
		static_cast<float>(p_np->rect.position.y + p_np->rect.size.y - draw_margin_bottom),
		static_cast<float>(p_np->rect.position.y + p_np->rect.size.y)
	};

	for (int row = 0; row < 4; row++) {
		for (int col = 0; col < 4; col++) {
			int idx = (row * 4 + col) * 4;
			r_buffer[idx + 0] = x[col];
			r_buffer[idx + 1] = y[row];
			r_buffer[idx + 2] = u[col] * static_cast<float>(p_texpixel_size.x);
			r_buffer[idx + 3] = v[row] * static_cast<float>(p_texpixel_size.y);
		}
	}
}

// Interleaves polygon vertex attributes (positions, colors, UVs, bones, weights) and uint16 indices.
_FORCE_INLINE_ bool _pack_polygon_buffers(
	const Vector<int> &p_indices,
	const Vector<Point2> &p_points,
	const Vector<Color> &p_colors,
	const Vector<Point2> &p_uvs,
	const Vector<int> &p_bones,
	const Vector<float> &p_weights,
	PolygonBuffers &r_pb,
	Vector<uint8_t> &r_vertex_data,
	Vector<uint8_t> &r_index_data
) {
	uint32_t vertex_count = p_points.size();
	uint32_t stride = 2; // 2 floats for position
	if ((uint32_t)p_colors.size() == vertex_count) {
		stride += 4;
	}
	if ((uint32_t)p_uvs.size() == vertex_count) {
		stride += 2;
	}
	if ((uint32_t)p_bones.size() == vertex_count * 4 && (uint32_t)p_weights.size() == vertex_count * 4) {
		stride += 4; // 2 floats (8 bytes) for bones + 2 floats (8 bytes) for weights
	}

	r_pb.count = vertex_count;
	uint32_t buffer_size = stride * vertex_count;
	r_vertex_data.resize(buffer_size * sizeof(float));

	uint8_t *r = r_vertex_data.ptrw();
	uint32_t base_offset = 0;

	{
		// Vertex positions (2 floats)
		const Vector2 *points_ptr = p_points.ptr();
		for (uint32_t i = 0; i < vertex_count; i++) {
			uint8_t *dst = &r[(base_offset + i * stride) * sizeof(float)];
			unaligned_write<float>(dst, static_cast<float>(points_ptr[i].x));
			unaligned_write<float>(dst + sizeof(float), static_cast<float>(points_ptr[i].y));
		}
		base_offset += 2;
	}

	// Colors (4 floats)
	if ((uint32_t)p_colors.size() == vertex_count) {
		const Color *color_ptr = p_colors.ptr();
		for (uint32_t i = 0; i < vertex_count; i++) {
			uint8_t *dst = &r[(base_offset + i * stride) * sizeof(float)];
			unaligned_write<float>(dst, color_ptr[i].r);
			unaligned_write<float>(dst + sizeof(float), color_ptr[i].g);
			unaligned_write<float>(dst + 2 * sizeof(float), color_ptr[i].b);
			unaligned_write<float>(dst + 3 * sizeof(float), color_ptr[i].a);
		}
		base_offset += 4;
	} else {
		r_pb.color_disabled = true;
		r_pb.color = p_colors.size() == 1 ? p_colors[0] : Color(1.0, 1.0, 1.0, 1.0);
	}

	// UVs (2 floats)
	if ((uint32_t)p_uvs.size() == vertex_count) {
		const Vector2 *uv_ptr = p_uvs.ptr();
		for (uint32_t i = 0; i < vertex_count; i++) {
			uint8_t *dst = &r[(base_offset + i * stride) * sizeof(float)];
			unaligned_write<float>(dst, static_cast<float>(uv_ptr[i].x));
			unaligned_write<float>(dst + sizeof(float), static_cast<float>(uv_ptr[i].y));
		}
		base_offset += 2;
	}

	// Bones (4x uint16_t = 8 bytes)
	if ((uint32_t)p_bones.size() == vertex_count * 4 && (uint32_t)p_weights.size() == vertex_count * 4) {
		const int *bone_ptr = p_bones.ptr();
		for (uint32_t i = 0; i < vertex_count; i++) {
			uint8_t *dst = &r[(base_offset + i * stride) * sizeof(float)];
			unaligned_write<uint16_t>(dst, static_cast<uint16_t>(bone_ptr[i * 4 + 0]));
			unaligned_write<uint16_t>(dst + sizeof(uint16_t), static_cast<uint16_t>(bone_ptr[i * 4 + 1]));
			unaligned_write<uint16_t>(dst + 2 * sizeof(uint16_t), static_cast<uint16_t>(bone_ptr[i * 4 + 2]));
			unaligned_write<uint16_t>(dst + 3 * sizeof(uint16_t), static_cast<uint16_t>(bone_ptr[i * 4 + 3]));
		}
		base_offset += 2;
	}

	// Weights (4x uint16_t = 8 bytes)
	if ((uint32_t)p_weights.size() == vertex_count * 4) {
		const float *weight_ptr = p_weights.ptr();
		for (uint32_t i = 0; i < vertex_count; i++) {
			uint8_t *dst = &r[(base_offset + i * stride) * sizeof(float)];
			unaligned_write<uint16_t>(dst, static_cast<uint16_t>(CLAMP(weight_ptr[i * 4 + 0] * 65535, 0, 65535)));
			unaligned_write<uint16_t>(dst + sizeof(uint16_t), static_cast<uint16_t>(CLAMP(weight_ptr[i * 4 + 1] * 65535, 0, 65535)));
			unaligned_write<uint16_t>(dst + 2 * sizeof(uint16_t), static_cast<uint16_t>(CLAMP(weight_ptr[i * 4 + 2] * 65535, 0, 65535)));
			unaligned_write<uint16_t>(dst + 3 * sizeof(uint16_t), static_cast<uint16_t>(CLAMP(weight_ptr[i * 4 + 3] * 65535, 0, 65535)));
		}
		base_offset += 2;
	}

	ERR_FAIL_COND_V(base_offset != stride, false);

	if (p_indices.size()) {
		r_index_data.resize(p_indices.size() * sizeof(uint16_t));
		uint8_t *w = r_index_data.ptrw();
		const int32_t *indices_ptr = p_indices.ptr();
		for (int i = 0; i < p_indices.size(); i++) {
			unaligned_write<uint16_t>(w + i * sizeof(uint16_t), static_cast<uint16_t>(indices_ptr[i]));
		}
		r_pb.count = p_indices.size();
	}

	return true;
}

} // namespace CanvasBatcher2D

#endif // RASTERIZER_CANVAS_BATCHER_MATH_H
