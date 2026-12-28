/**************************************************************************/
/*  rasterizer_scene_batcher_debugger_gles1.cpp                           */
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

#include "rasterizer_scene_batcher_debugger_gles1.h"

#ifdef GLES1_ENABLED

#include "drivers/gles_common/common_defines.h"
#include "drivers/gles_common/common_math.h"
#include "drivers/gles_common/error_macros.h"
#include "rasterizer_scene_scopes_gles1.h"

static constexpr uint8_t AABB_EDGE_INDICES[24] = {
	0, 1, 1, 3, 3, 2, 2, 0, // Bottom face
	4, 5, 5, 7, 7, 6, 6, 4, // Top face
	0, 4, 1, 5, 2, 6, 3, 7, // Vertical pillars
};

void RasterizerSceneBatcherDebuggerGLES1::render(
	SceneBatcher3D::RasterizerSceneBatcherDebugger &r_debugger,
	const Projection &p_cam_projection,
	const Transform3D &p_inv_cam_transform,
	bool p_flip_y,
	uint64_t p_frame_number
) {
	if (!r_debugger.is_enabled()) {
		return;
	}

	r_debugger.build_frame_boxes(p_frame_number, frame_boxes);
	const uint32_t box_count = frame_boxes.size();
	if (box_count == 0U) {
		return;
	}

	const uint32_t total_verts = box_count * 24U;
	const bool use_fixed = (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl);

	if (use_fixed) {
		line_vertices_x.resize(total_verts * 3U);
	} else {
		line_vertices_f.resize(total_verts * 3U);
	}
	line_colors.resize(total_verts * 4U);

	bool needs_blend = false;
	float *dst_f = use_fixed ? nullptr : line_vertices_f.ptr();
	GLES1::GLfixed_t *dst_x = use_fixed ? line_vertices_x.ptr() : nullptr;
	uint8_t *dst_c = line_colors.ptr();

	// Inflate AABBs slightly outward so wireframe edges do not Z-fight against flush mesh faces.
	static constexpr float AABB_INFLATE_EPS = 0.002f;

	for (uint32_t b = 0; b < box_count; b++) {
		const SceneBatcher3D::DebugBox3D &box = frame_boxes[b];
		const Vector3 &p = box.aabb.position;
		const Vector3 &s = box.aabb.size;
		const float x0 = static_cast<float>(p.x) - AABB_INFLATE_EPS;
		const float y0 = static_cast<float>(p.y) - AABB_INFLATE_EPS;
		const float z0 = static_cast<float>(p.z) - AABB_INFLATE_EPS;
		const float x1 = static_cast<float>(p.x + s.x) + AABB_INFLATE_EPS;
		const float y1 = static_cast<float>(p.y + s.y) + AABB_INFLATE_EPS;
		const float z1 = static_cast<float>(p.z + s.z) + AABB_INFLATE_EPS;

		const float corners[8][3] = {
			{ x0, y0, z0 },
			{ x1, y0, z0 },
			{ x0, y0, z1 },
			{ x1, y0, z1 },
			{ x0, y1, z0 },
			{ x1, y1, z0 },
			{ x0, y1, z1 },
			{ x1, y1, z1 },
		};

		if (box.color.a < 255U) {
			needs_blend = true;
		}

		const uint32_t v_base = b * 24U;
		for (uint32_t e = 0; e < 24U; e++) {
			const uint8_t ci = AABB_EDGE_INDICES[e];
			const uint32_t v_ofs = (v_base + e) * 3U;
			if (use_fixed) {
				dst_x[v_ofs + 0U] = _gl_float_to_fixed16(corners[ci][0]);
				dst_x[v_ofs + 1U] = _gl_float_to_fixed16(corners[ci][1]);
				dst_x[v_ofs + 2U] = _gl_float_to_fixed16(corners[ci][2]);
			} else {
				dst_f[v_ofs + 0U] = corners[ci][0];
				dst_f[v_ofs + 1U] = corners[ci][1];
				dst_f[v_ofs + 2U] = corners[ci][2];
			}

			const uint32_t c_ofs = (v_base + e) * 4U;
			dst_c[c_ofs + 0U] = box.color.r;
			dst_c[c_ofs + 1U] = box.color.g;
			dst_c[c_ofs + 2U] = box.color.b;
			dst_c[c_ofs + 3U] = box.color.a;
		}
	}

	// Preserve projection and modelview stacks across the overlay pass.
	GLES1Scene::GLMatrixScope proj_scope(GL_PROJECTION);
	GLES1Scene::GLMatrixScope mod_scope(GL_MODELVIEW);

	Projection correction;
	correction.set_depth_correction(p_flip_y, true, false);
	Projection projection = correction * p_cam_projection;

	glMatrixMode(GL_PROJECTION);
	GLES1::Router::load_matrix(_gl_load_projection(projection));
	GL_CHECK_ERROR("GLES1::RasterizerSceneBatcherDebuggerGLES1::render: load projection");

	glMatrixMode(GL_MODELVIEW);
	GLES1::Router::load_matrix(_gl_load_transform(p_inv_cam_transform));
	GL_CHECK_ERROR("GLES1::RasterizerSceneBatcherDebuggerGLES1::render: load modelview");

	// Depth-test wireframe AABBs against the Reverse-Z scene depth buffer without writing depth.
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_GEQUAL);
	glDepthMask(GL_FALSE);
	glDisable(GL_CULL_FACE);
	glDisable(GL_LIGHTING);
	glDisable(GL_FOG);
	glDisable(GL_COLOR_MATERIAL);
	glDisable(GL_SCISSOR_TEST);
	if (GLES1_CONFIG->support_alpha_test) {
		glDisable(GL_ALPHA_TEST);
	}
	if (GLES1_CONFIG->support_matrix_palette) {
		glDisable(GL_MATRIX_PALETTE_OES);
		glDisableClientState(GL_MATRIX_INDEX_ARRAY_OES);
		glDisableClientState(GL_WEIGHT_ARRAY_OES);
	}
	GLES1Scene::_gl_scrub_texture_units(0, false, true);
	GL_CHECK_ERROR("GLES1::RasterizerSceneBatcherDebuggerGLES1::render: state setup");

	if (needs_blend) {
		glEnable(GL_BLEND);
		if (GLES1_CONFIG->support_blend_subtract) {
			glBlendEquationOES(GL_FUNC_ADD_OES);
		}
		if (GLES1_CONFIG->support_blend_func_separate) {
			glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
		} else {
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		}
		GL_CHECK_ERROR("GLES1::RasterizerSceneBatcherDebuggerGLES1::render: blend setup");
	} else {
		glDisable(GL_BLEND);
	}

	GLES1::Router::line_width(2.0f);
	GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);

	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		GL_CHECK_ERROR("GLES1::RasterizerSceneBatcherDebuggerGLES1::render: unbind VBOs");
	}

	GLES1Scene::_gl_set_client_states(GLES1Scene::GL_CLIENT_STATE_VERTEX | GLES1Scene::GL_CLIENT_STATE_COLOR);
	if (use_fixed) {
		glVertexPointer(3, GL_FIXED, 0, dst_x);
	} else {
		glVertexPointer(3, GL_FLOAT, 0, dst_f);
	}
	glColorPointer(4, GL_UNSIGNED_BYTE, 0, dst_c);
	GL_CHECK_ERROR("GLES1::RasterizerSceneBatcherDebuggerGLES1::render: vertex and color pointers");

	glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(total_verts));
	GL_CHECK_ERROR("GLES1::RasterizerSceneBatcherDebuggerGLES1::render: glDrawArrays");

	// Restore modified GL states to prevent state leaks into subsequent passes.
	GLES1Scene::_gl_set_client_states(0);
	GLES1::Router::line_width(1.0f);
	GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);
	if (needs_blend) {
		glDisable(GL_BLEND);
	}
	glDepthMask(GL_TRUE);
	glDepthFunc(GL_GEQUAL);
	GL_CHECK_ERROR("GLES1::RasterizerSceneBatcherDebuggerGLES1::render: cleanup");
}

#endif // GLES1_ENABLED
