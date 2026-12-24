/**************************************************************************/
/*  rasterizer_scene_batcher_debugger_gles2.h                             */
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

#ifndef RASTERIZER_SCENE_BATCHER_DEBUGGER_GLES2_H
#define RASTERIZER_SCENE_BATCHER_DEBUGGER_GLES2_H

#ifdef GLES2_ENABLED

#include "core/math/projection.h"
#include "core/math/transform_3d.h"
#include "core/templates/local_vector.h"
#include "drivers/gles2/shaders/batcher_debugger_3d.glsl.gen.h"
#include "drivers/rasterizer_common/batch/3d/rasterizer_scene_batcher_debugger.h"
#include "polyfill_gles2.h"

class RasterizerSceneBatcherDebuggerGLES2 {
private:
	BatcherDebugger3DShaderGLES2 shader;
	RID shader_version;
	bool initialized = false;

	LocalVector<SceneBatcher3D::DebugBox3D> frame_boxes;
	LocalVector<float> line_vertices;
	LocalVector<uint8_t> line_colors;

	bool _ensure_shader();

public:
	void render(
		SceneBatcher3D::RasterizerSceneBatcherDebugger &r_debugger,
		const Projection &p_cam_projection,
		const Transform3D &p_inv_cam_transform,
		bool p_flip_y,
		uint64_t p_frame_number
	);

	void cleanup();
};

#endif // GLES2_ENABLED

#endif // RASTERIZER_SCENE_BATCHER_DEBUGGER_GLES2_H
