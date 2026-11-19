/**************************************************************************/
/*  polyfill_gles2.h                                                      */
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

#ifndef POLYFILL_GLES2_H
#define POLYFILL_GLES2_H

// This polyfill handles function resolution
// between Desktop, OES, and EXT contexts transparently
// in the background. Since one, OR the other, OR the other
// may be available at any given time.
//
// !!! NOTE !!!
// When using a new GLES2 function that isn't
// here, ADD IT HERE AND ROUTE IT. Otherwise it may crash
// with nullptr exceptions.

#include "platform_gl.h"

namespace GLES2 {
	struct Polyfill {
		// Framebuffer extensions
		static PFNGLBINDBUFFERBASEPROC bindBufferBase;
		static PFNGLBEGINTRANSFORMFEEDBACKPROC beginTransformFeedback;
		static PFNGLENDTRANSFORMFEEDBACKPROC endTransformFeedback;
		static PFNGLBINDBUFFERRANGEPROC bindBufferRange;
		static PFNGLTRANSFORMFEEDBACKVARYINGSPROC transformFeedbackVaryings;
		static PFNGLBINDVERTEXARRAYPROC bindVertexArray;
		static PFNGLGENVERTEXARRAYSPROC genVertexArrays;
		static PFNGLDELETEVERTEXARRAYSPROC deleteVertexArrays;

#if !defined(WEB_ENABLED)
		static PFNGLUNMAPBUFFERPROC unmapBuffer;
		static PFNGLMAPBUFFERPROC mapBuffer;
		static void *map_buffer(GLenum p_target, GLenum p_access);
#endif

		Polyfill();
		~Polyfill() = default;
	};
}

// The engine code needs the macros to point to these,
// but our polyfill needs the macros to point to the
// original GLAD pointers.
//
// The solution to this is to #undef the GLAD macros in the header,
// but hide that part from the implementation file.
#ifndef POLYFILL_GLES2_IMPL

// =========================================
// Constants
// =========================================
#ifndef GL_MAX_VARYING_FLOATS
#define GL_MAX_VARYING_FLOATS 0x8B4B
#endif

#ifndef GL_TRANSFORM_FEEDBACK_BUFFER_EXT
#define GL_TRANSFORM_FEEDBACK_BUFFER_EXT 0x8C8E
#endif

#ifndef GL_INTERLEAVED_ATTRIBS_EXT
#define GL_INTERLEAVED_ATTRIBS_EXT 0x8C8C
#endif

#ifndef GL_RASTERIZER_DISCARD_EXT
#define GL_RASTERIZER_DISCARD_EXT 0x8C89
#endif

#ifndef GL_GPU_DISJOINT_EXT
#define GL_GPU_DISJOINT_EXT 0x8FBB
#endif

// =========================================
// Functions
// =========================================
#undef glBindBufferBaseEXT
#define glBindBufferBaseEXT(target, index, buffer)                  \
	do {                                                            \
		if (likely(GLES2::Polyfill::bindBufferBase))                \
			GLES2::Polyfill::bindBufferBase(target, index, buffer); \
	} while (0)

#undef glBeginTransformFeedbackEXT
#define glBeginTransformFeedbackEXT(primitiveMode)                      \
	do {                                                                \
		if (likely(GLES2::Polyfill::beginTransformFeedback))            \
			GLES2::Polyfill::beginTransformFeedback(primitiveMode);     \
	} while (0)

#undef glEndTransformFeedbackEXT
#define glEndTransformFeedbackEXT()                        \
	do {                                                   \
		if (likely(GLES2::Polyfill::endTransformFeedback)) \
			GLES2::Polyfill::endTransformFeedback();       \
	} while (0)

#undef glBindBufferRangeEXT
#define glBindBufferRangeEXT(target, index, buffer, offset, size)                  \
	do {                                                                           \
		if (likely(GLES2::Polyfill::bindBufferRange))                              \
			GLES2::Polyfill::bindBufferRange(target, index, buffer, offset, size); \
	} while (0)

#undef glTransformFeedbackVaryingsEXT
#define glTransformFeedbackVaryingsEXT(program, count, varyings, bufferMode)                  \
	do {                                                                                      \
		if (likely(GLES2::Polyfill::transformFeedbackVaryings))                               \
			GLES2::Polyfill::transformFeedbackVaryings(program, count, varyings, bufferMode); \
	} while (0)

#undef glBindVertexArray
#define glBindVertexArray(array)                      \
	do {                                              \
		if (likely(GLES2::Polyfill::bindVertexArray)) \
			GLES2::Polyfill::bindVertexArray(array);  \
	} while (0)

#undef glGenVertexArrays
#define glGenVertexArrays(n, arrays)                      \
	do {                                                  \
		if (likely(GLES2::Polyfill::genVertexArrays))     \
			GLES2::Polyfill::genVertexArrays(n, arrays);  \
	} while (0)

#undef glDeleteVertexArrays
#define glDeleteVertexArrays(n, arrays)                     \
	do {                                                    \
		if (likely(GLES2::Polyfill::deleteVertexArrays))    \
			GLES2::Polyfill::deleteVertexArrays(n, arrays); \
	} while (0)

#if !defined(WEB_ENABLED)

#undef glMapBufferOES
#define glMapBufferOES(target, access) GLES2::Polyfill::map_buffer(target, access)

#undef glMapBuffer
#define glMapBuffer(target, access) GLES2::Polyfill::map_buffer(target, access)

#undef glUnmapBufferOES
#define glUnmapBufferOES(target)                  \
	do {                                          \
		if (likely(GLES2::Polyfill::unmapBuffer)) \
			GLES2::Polyfill::unmapBuffer(target); \
	} while (0)

#undef glUnmapBuffer
#define glUnmapBuffer(target)                     \
	do {                                          \
		if (likely(GLES2::Polyfill::unmapBuffer)) \
			GLES2::Polyfill::unmapBuffer(target); \
	} while (0)

#endif // !WEB_ENABLED

#endif // POLYFILL_GLES2_IMPL

#endif // POLYFILL_GLES2_H
