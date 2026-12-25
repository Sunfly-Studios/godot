/**************************************************************************/
/*  polyfill_gles1.h                                                      */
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

#ifndef POLYFILL_GLES1_H
#define POLYFILL_GLES1_H

// This polyfill handles function resolution
// between Desktop, OES, and EXT contexts transparently
// in the background. Since one, OR the other, OR the other
// may be available in any given platform.

#include "platform_gl.h"
#include "polyfill_types_gles1.h"

namespace GLES1 {
	struct Polyfill {
		// Framebuffer extensions
		static PFNGLBINDFRAMEBUFFERPROC bindFramebuffer;
		static PFNGLISFRAMEBUFFERPROC isFramebuffer;
		static PFNGLCHECKFRAMEBUFFERSTATUSPROC checkFrameBufferStatus;
		static PFNGLDELETEFRAMEBUFFERSPROC deleteFrameBuffers;
		static PFNGLGENFRAMEBUFFERSPROC genFrameBuffers;
		static PFNGLGENRENDERBUFFERSPROC genRenderBuffers;
		static PFNGLFRAMEBUFFERTEXTURE2DPROC framebufferTexture2D;
		static PFNGLBINDRENDERBUFFERPROC bindRenderBuffer;
		static PFNGLRENDERBUFFERSTORAGEPROC renderBufferStorage;
		static PFNGLFRAMEBUFFERRENDERBUFFERPROC frameBufferRenderBuffer;
		static PFNGLDELETERENDERBUFFERSPROC deleteRenderBuffers;
		static PFNGLGENERATEMIPMAPPROC generateMipMap;
		static PFNGLDRAWBUFFERPROC drawBuffer;
		static PFNGLREADBUFFERPROC readBuffer;

		// Typed DepthRange entry points
		static PFNGLDEPTHRANGEPROC depthRange;
		static PFNGLDEPTHRANGEFPROC depthRangef;
		static PFNGLDEPTHRANGEXPROC depthRangex;

		// Blend extensions
		static PFNGLBLENDEQUATIONPROC blendEquation;
		static PFNGLBLENDFUNCSEPARATEPROC blendFuncSeparate;

		// Buffer (VBO) extensions
		static PFNGLGENBUFFERSPROC genBuffers;
		static PFNGLBINDBUFFERPROC bindBuffer;
		static PFNGLBUFFERDATAPROC bufferData;
		static PFNGLBUFFERSUBDATAPROC bufferSubData;
		static PFNGLDELETEBUFFERSPROC deleteBuffers;
		static PFNGLISBUFFERPROC isBuffer;

		// Multitexture extensions
		static PFNGLACTIVETEXTUREPROC activeTexture;
		static PFNGLCLIENTACTIVETEXTUREPROC clientActiveTexture;
		static PFNGLMULTITEXCOORD4FPROC multiTexCoord4f;
		static PFNGLMULTITEXCOORD4XPROC multiTexCoord4x;

		// Texture compression extensions
		static PFNGLCOMPRESSEDTEXIMAGE2DPROC compressedTexImage2D;

		// ES-CL fixed-point (*x) entry points
		static PFNGLCLEARDEPTHXPROC clearDepthx;
		static PFNGLCLEARCOLORXPROC clearColorx;
		static PFNGLCOLOR4XPROC color4x;
		static PFNGLNORMAL3XPROC normal3x;
		static PFNGLLOADMATRIXXPROC loadMatrixx;
		static PFNGLMULTMATRIXXPROC multMatrixx;
		static PFNGLTRANSLATEXPROC translatex;
		static PFNGLSCALEXPROC scalex;
		static PFNGLROTATEXPROC rotatex;
		static PFNGLALPHAFUNCXPROC alphaFuncx;
		static PFNGLCLIPPLANEXPROC clipPlanex;
		static PFNGLLIGHTXPROC lightx;
		static PFNGLLIGHTXVPROC lightxv;
		static PFNGLLIGHTMODELXPROC lightModelx;
		static PFNGLLIGHTMODELXVPROC lightModelxv;
		static PFNGLMATERIALXPROC materialx;
		static PFNGLMATERIALXVPROC materialxv;
		static PFNGLFOGXPROC fogx;
		static PFNGLFOGXVPROC fogxv;
		static PFNGLTEXPARAMETERXPROC texParameterx;
		static PFNGLTEXENVXPROC texEnvx;
		static PFNGLTEXENVXVPROC texEnvxv;
		static PFNGLPOLYGONOFFSETXPROC polygonOffsetx;
		static PFNGLLINEWIDTHXPROC lineWidthx;
		static PFNGLPOINTSIZEXPROC pointSizex;
		static PFNGLGETFIXEDVPROC getFixedv;
		static PFNGLGETTEXENVXVPROC getTexEnvxv;

		// ProcAddress override
		static GLProcAddressFunc proc_address_override;
		static void *resolve_symbol(const char *p_name);

		Polyfill();
		~Polyfill() = default;
	};
} //namespace GLES1

#ifndef POLYFILL_GLES1_IMPL

// =========================================
// Constants
// =========================================
#ifndef GL_FRAMEBUFFER_SRGB_EXT
#define GL_FRAMEBUFFER_SRGB_EXT 0x8DB9
#endif

#ifndef GL_NONE
#define GL_NONE 0
#endif

#ifndef GL_CLAMP_TO_BORDER
#define GL_CLAMP_TO_BORDER 0x812D
#endif

#ifndef GL_TEXTURE_BORDER_COLOR
#define GL_TEXTURE_BORDER_COLOR 0x1004
#endif

#ifndef GL_SRC0_RGB
#define GL_SRC0_RGB 0x8580
#endif

#ifndef GL_SRC1_RGB
#define GL_SRC1_RGB 0x8581
#endif

#ifndef GL_SRC0_ALPHA
#define GL_SRC0_ALPHA 0x8588
#endif

// =========================================
// FBO Macros
// =========================================
#undef glBindFramebufferOES
#define glBindFramebufferOES(target, framebuffer)                  \
	do {                                                           \
		if (likely(GLES1::Polyfill::bindFramebuffer))              \
			GLES1::Polyfill::bindFramebuffer(target, framebuffer); \
	} while (0)

#undef glGenFramebuffersOES
#define glGenFramebuffersOES(n, framebuffers)                  \
	do {                                                       \
		if (likely(GLES1::Polyfill::genFrameBuffers))          \
			GLES1::Polyfill::genFrameBuffers(n, framebuffers); \
	} while (0)

#undef glDeleteFramebuffersOES
#define glDeleteFramebuffersOES(n, framebuffers)                  \
	do {                                                          \
		if (likely(GLES1::Polyfill::deleteFrameBuffers))          \
			GLES1::Polyfill::deleteFrameBuffers(n, framebuffers); \
	} while (0)

#undef glFramebufferTexture2DOES
#define glFramebufferTexture2DOES(target, attachment, textarget, texture, level)                  \
	do {                                                                                          \
		if (likely(GLES1::Polyfill::framebufferTexture2D))                                        \
			GLES1::Polyfill::framebufferTexture2D(target, attachment, textarget, texture, level); \
	} while (0)

#undef glGenRenderbuffersOES
#define glGenRenderbuffersOES(n, renderbuffers)                  \
	do {                                                         \
		if (likely(GLES1::Polyfill::genRenderBuffers))           \
			GLES1::Polyfill::genRenderBuffers(n, renderbuffers); \
	} while (0)

#undef glBindRenderbufferOES
#define glBindRenderbufferOES(target, renderbuffer)                  \
	do {                                                             \
		if (likely(GLES1::Polyfill::bindRenderBuffer))               \
			GLES1::Polyfill::bindRenderBuffer(target, renderbuffer); \
	} while (0)

#undef glRenderbufferStorageOES
#define glRenderbufferStorageOES(target, internalformat, width, height)                  \
	do {                                                                                 \
		if (likely(GLES1::Polyfill::renderBufferStorage))                                \
			GLES1::Polyfill::renderBufferStorage(target, internalformat, width, height); \
	} while (0)

#undef glFramebufferRenderbufferOES
#define glFramebufferRenderbufferOES(target, attachment, renderbuffertarget, renderbuffer)                  \
	do {                                                                                                    \
		if (likely(GLES1::Polyfill::frameBufferRenderBuffer))                                               \
			GLES1::Polyfill::frameBufferRenderBuffer(target, attachment, renderbuffertarget, renderbuffer); \
	} while (0)

#undef glDeleteRenderbuffersOES
#define glDeleteRenderbuffersOES(n, renderbuffers)                  \
	do {                                                            \
		if (likely(GLES1::Polyfill::deleteRenderBuffers))           \
			GLES1::Polyfill::deleteRenderBuffers(n, renderbuffers); \
	} while (0)

#undef glBlendFuncSeparateOES
#define glBlendFuncSeparateOES(srcRGB, dstRGB, srcAlpha, dstAlpha)                  \
	do {                                                                            \
		if (likely(GLES1::Polyfill::blendFuncSeparate))                             \
			GLES1::Polyfill::blendFuncSeparate(srcRGB, dstRGB, srcAlpha, dstAlpha); \
	} while (0)

#undef glIsFramebufferOES
#define glIsFramebufferOES(framebuffer) \
	(likely(GLES1::Polyfill::isFramebuffer) ? GLES1::Polyfill::isFramebuffer(framebuffer) : GL_FALSE)

#undef glCheckFramebufferStatusOES
#define glCheckFramebufferStatusOES(target) \
	(likely(GLES1::Polyfill::checkFrameBufferStatus) ? GLES1::Polyfill::checkFrameBufferStatus(target) : 0)

#undef glDepthRange
#define glDepthRange(near, far)                     \
	do {                                            \
		if (likely(GLES1::Polyfill::depthRange))    \
			GLES1::Polyfill::depthRange(near, far); \
	} while (0)

#undef glDepthRangef
#define glDepthRangef(near, far)                     \
	do {                                             \
		if (likely(GLES1::Polyfill::depthRangef))    \
			GLES1::Polyfill::depthRangef(near, far); \
	} while (0)

#undef glDepthRangex
#define glDepthRangex(near, far)                     \
	do {                                             \
		if (likely(GLES1::Polyfill::depthRangex))    \
			GLES1::Polyfill::depthRangex(near, far); \
	} while (0)

#undef glBlendEquationOES
#define glBlendEquationOES(mode)                     \
	do {                                             \
		if (likely(GLES1::Polyfill::blendEquation))  \
			GLES1::Polyfill::blendEquation(mode);    \
	} while (0)

#undef glGenerateMipmapOES
#define glGenerateMipmapOES(texture)                    \
	do {                                                \
		if (likely(GLES1::Polyfill::generateMipMap))    \
			GLES1::Polyfill::generateMipMap(texture);   \
	} while (0)

#undef glDrawBuffer
#define glDrawBuffer(mode)                       \
	do {                                         \
		if (likely(GLES1::Polyfill::drawBuffer)) \
			GLES1::Polyfill::drawBuffer(mode);   \
	} while (0)

#undef glReadBuffer
#define glReadBuffer(mode)                       \
	do {                                         \
		if (likely(GLES1::Polyfill::readBuffer)) \
			GLES1::Polyfill::readBuffer(mode);   \
	} while (0)

// =========================================
// VBO Macros (Overrides Core calls too)
// =========================================
#undef glGenBuffers
#define glGenBuffers(n, buffers)                     \
	do {                                             \
		if (likely(GLES1::Polyfill::genBuffers))     \
			GLES1::Polyfill::genBuffers(n, buffers); \
	} while (0)

#undef glBindBuffer
#define glBindBuffer(target, buffer)                     \
	do {                                                 \
		if (likely(GLES1::Polyfill::bindBuffer))         \
			GLES1::Polyfill::bindBuffer(target, buffer); \
	} while (0)

#undef glBufferData
#define glBufferData(target, size, data, usage)                     \
	do {                                                            \
		if (likely(GLES1::Polyfill::bufferData))                    \
			GLES1::Polyfill::bufferData(target, size, data, usage); \
	} while (0)

#undef glBufferSubData
#define glBufferSubData(target, offset, size, data)                     \
	do {                                                                \
		if (likely(GLES1::Polyfill::bufferSubData))                     \
			GLES1::Polyfill::bufferSubData(target, offset, size, data); \
	} while (0)

#undef glDeleteBuffers
#define glDeleteBuffers(n, buffers)                     \
	do {                                                \
		if (likely(GLES1::Polyfill::deleteBuffers))     \
			GLES1::Polyfill::deleteBuffers(n, buffers); \
	} while (0)

#undef glIsBuffer
#define glIsBuffer(buffer) \
	(likely(GLES1::Polyfill::isBuffer) ? GLES1::Polyfill::isBuffer(buffer) : GL_FALSE)

// =========================================
// Multitexture Macros
// =========================================
#undef glActiveTexture
#define glActiveTexture(texture)                     \
	do {                                             \
		if (likely(GLES1::Polyfill::activeTexture))  \
			GLES1::Polyfill::activeTexture(texture); \
	} while (0)

#undef glClientActiveTexture
#define glClientActiveTexture(texture)                     \
	do {                                                   \
		if (likely(GLES1::Polyfill::clientActiveTexture))  \
			GLES1::Polyfill::clientActiveTexture(texture); \
	} while (0)

#undef glMultiTexCoord4f
#define glMultiTexCoord4f(target, s, t, r, q)                     \
	do {                                                          \
		if (likely(GLES1::Polyfill::multiTexCoord4f))             \
			GLES1::Polyfill::multiTexCoord4f(target, s, t, r, q); \
	} while (0)

#undef glCompressedTexImage2D
#define glCompressedTexImage2D(target, level, internalformat, width, height, border, imageSize, data)                     \
	do {                                                                                                                  \
		if (likely(GLES1::Polyfill::compressedTexImage2D))                                                                \
			GLES1::Polyfill::compressedTexImage2D(target, level, internalformat, width, height, border, imageSize, data); \
	} while (0)

#endif // POLYFILL_GLES1_IMPL

#endif // POLYFILL_GLES1_H
