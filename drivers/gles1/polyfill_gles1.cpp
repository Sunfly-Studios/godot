/**************************************************************************/
/*  polyfill_gles1.cpp                                                    */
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

#define POLYFILL_GLES1_IMPL
#include "polyfill_gles1.h"
#include "rasterizer_gles1.h"
#include "drivers/gles_common/common_math.h"

#ifdef ANDROID_ENABLED
#include <dlfcn.h>
#endif

#if defined(ANDROID_ENABLED) || defined(IOS_ENABLED)
#include "drivers/gles1/functions/mobile_fixed_functions.h"
#else
#include "drivers/gles1/functions/desktop_fixed_functions.h"
#endif // ANDROID_ENABLED || IOS_ENABLED

#ifdef GLES1_ENABLED

namespace GLES1 {
	GLProcAddressFunc Polyfill::proc_address_override = nullptr;

	// FBOs
	PFNGLBINDFRAMEBUFFERPROC Polyfill::bindFramebuffer = nullptr;
	PFNGLISFRAMEBUFFERPROC Polyfill::isFramebuffer = nullptr;
	PFNGLBLENDEQUATIONPROC Polyfill::blendEquation = nullptr;
	PFNGLBLENDFUNCSEPARATEPROC Polyfill::blendFuncSeparate = nullptr;
	PFNGLCHECKFRAMEBUFFERSTATUSPROC Polyfill::checkFrameBufferStatus = nullptr;
	PFNGLDELETEFRAMEBUFFERSPROC Polyfill::deleteFrameBuffers = nullptr;
	PFNGLGENFRAMEBUFFERSPROC Polyfill::genFrameBuffers = nullptr;
	PFNGLGENRENDERBUFFERSPROC Polyfill::genRenderBuffers = nullptr;
	PFNGLFRAMEBUFFERTEXTURE2DPROC Polyfill::framebufferTexture2D = nullptr;
	PFNGLBINDRENDERBUFFERPROC Polyfill::bindRenderBuffer = nullptr;
	PFNGLRENDERBUFFERSTORAGEPROC Polyfill::renderBufferStorage = nullptr;
	PFNGLFRAMEBUFFERRENDERBUFFERPROC Polyfill::frameBufferRenderBuffer = nullptr;
	PFNGLDELETERENDERBUFFERSPROC Polyfill::deleteRenderBuffers = nullptr;
	PFNGLGENERATEMIPMAPPROC Polyfill::generateMipMap = nullptr;
	PFNGLDRAWBUFFERPROC Polyfill::drawBuffer = nullptr;
	PFNGLREADBUFFERPROC Polyfill::readBuffer = nullptr;

	// Typed DepthRange
	PFNGLDEPTHRANGEPROC Polyfill::depthRange = nullptr;
	PFNGLDEPTHRANGEFPROC Polyfill::depthRangef = nullptr;
	PFNGLDEPTHRANGEXPROC Polyfill::depthRangex = nullptr;

	// VBOs
	PFNGLGENBUFFERSPROC Polyfill::genBuffers = nullptr;
	PFNGLBINDBUFFERPROC Polyfill::bindBuffer = nullptr;
	PFNGLBUFFERDATAPROC Polyfill::bufferData = nullptr;
	PFNGLBUFFERSUBDATAPROC Polyfill::bufferSubData = nullptr;
	PFNGLDELETEBUFFERSPROC Polyfill::deleteBuffers = nullptr;
	PFNGLISBUFFERPROC Polyfill::isBuffer = nullptr;

	// Multitexture
	PFNGLACTIVETEXTUREPROC Polyfill::activeTexture = nullptr;
	PFNGLCLIENTACTIVETEXTUREPROC Polyfill::clientActiveTexture = nullptr;
	PFNGLMULTITEXCOORD4FPROC Polyfill::multiTexCoord4f = nullptr;
	PFNGLMULTITEXCOORD4XPROC Polyfill::multiTexCoord4x = nullptr;

	// Texture compression
	PFNGLCOMPRESSEDTEXIMAGE2DPROC Polyfill::compressedTexImage2D = nullptr;

	// ES-CL fixed-point (*x) entry points
	PFNGLCLEARDEPTHXPROC Polyfill::clearDepthx = nullptr;
	PFNGLCLEARCOLORXPROC Polyfill::clearColorx = nullptr;
	PFNGLCOLOR4XPROC Polyfill::color4x = nullptr;
	PFNGLNORMAL3XPROC Polyfill::normal3x = nullptr;
	PFNGLLOADMATRIXXPROC Polyfill::loadMatrixx = nullptr;
	PFNGLMULTMATRIXXPROC Polyfill::multMatrixx = nullptr;
	PFNGLTRANSLATEXPROC Polyfill::translatex = nullptr;
	PFNGLSCALEXPROC Polyfill::scalex = nullptr;
	PFNGLROTATEXPROC Polyfill::rotatex = nullptr;
	PFNGLALPHAFUNCXPROC Polyfill::alphaFuncx = nullptr;
	PFNGLCLIPPLANEXPROC Polyfill::clipPlanex = nullptr;
	PFNGLLIGHTXPROC Polyfill::lightx = nullptr;
	PFNGLLIGHTXVPROC Polyfill::lightxv = nullptr;
	PFNGLLIGHTMODELXPROC Polyfill::lightModelx = nullptr;
	PFNGLLIGHTMODELXVPROC Polyfill::lightModelxv = nullptr;
	PFNGLMATERIALXPROC Polyfill::materialx = nullptr;
	PFNGLMATERIALXVPROC Polyfill::materialxv = nullptr;
	PFNGLFOGXPROC Polyfill::fogx = nullptr;
	PFNGLFOGXVPROC Polyfill::fogxv = nullptr;
	PFNGLTEXPARAMETERXPROC Polyfill::texParameterx = nullptr;
	PFNGLTEXENVXPROC Polyfill::texEnvx = nullptr;
	PFNGLTEXENVXVPROC Polyfill::texEnvxv = nullptr;
	PFNGLPOLYGONOFFSETXPROC Polyfill::polygonOffsetx = nullptr;
	PFNGLLINEWIDTHXPROC Polyfill::lineWidthx = nullptr;
	PFNGLPOINTSIZEXPROC Polyfill::pointSizex = nullptr;
	PFNGLGETFIXEDVPROC Polyfill::getFixedv = nullptr;
	PFNGLGETTEXENVXVPROC Polyfill::getTexEnvxv = nullptr;

void *Polyfill::resolve_symbol(const char *p_name) {
	if (!p_name) {
		return nullptr;
	}
	if (proc_address_override != nullptr) {
		return proc_address_override(p_name);
	}
#ifdef ANDROID_ENABLED
	void *ptr = nullptr;
	static void *gles_cm_dll = dlopen("libGLESv1_CM.so", RTLD_LOCAL | RTLD_LAZY);
	if (gles_cm_dll) {
		ptr = dlsym(gles_cm_dll, p_name);
	}
	if (!ptr) {
		static void *gles_cl_dll = dlopen("libGLESv1_CL.so", RTLD_LOCAL | RTLD_LAZY);
		if (gles_cl_dll) {
			ptr = dlsym(gles_cl_dll, p_name);
		}
	}
	if (ptr) {
		return ptr;
	}
#endif
#ifdef EGL_ENABLED
	if (eglGetProcAddress != nullptr) {
		return reinterpret_cast<void *>(eglGetProcAddress(p_name));
	}
#endif
	return nullptr;
}

Polyfill::Polyfill() {
#if defined(IOS_ENABLED)
	// ===============================
	// iOS Static Assignment (ES 1.1 CM)
	// ===============================
	bindFramebuffer = (PFNGLBINDFRAMEBUFFERPROC)glBindFramebufferOES;
	isFramebuffer = (PFNGLISFRAMEBUFFERPROC)glIsFramebufferOES;
	blendFuncSeparate = (PFNGLBLENDFUNCSEPARATEPROC)glBlendFuncSeparateOES;
	checkFrameBufferStatus = (PFNGLCHECKFRAMEBUFFERSTATUSPROC)glCheckFramebufferStatusOES;
	deleteFrameBuffers = (PFNGLDELETEFRAMEBUFFERSPROC)glDeleteFramebuffersOES;
	genFrameBuffers = (PFNGLGENFRAMEBUFFERSPROC)glGenFramebuffersOES;
	genRenderBuffers = (PFNGLGENRENDERBUFFERSPROC)glGenRenderbuffersOES;
	renderBufferStorage = (PFNGLRENDERBUFFERSTORAGEPROC)glRenderbufferStorageOES;
	deleteRenderBuffers = (PFNGLDELETERENDERBUFFERSPROC)glDeleteRenderbuffersOES;
	bindRenderBuffer = (PFNGLBINDRENDERBUFFERPROC)glBindRenderbufferOES;
	frameBufferRenderBuffer = (PFNGLFRAMEBUFFERRENDERBUFFERPROC)glFramebufferRenderbufferOES;
	framebufferTexture2D = (PFNGLFRAMEBUFFERTEXTURE2DPROC)glFramebufferTexture2DOES;
	depthRangef = (PFNGLDEPTHRANGEFPROC)glDepthRangef;
	depthRangex = (PFNGLDEPTHRANGEXPROC)glDepthRangex;
	blendEquation = (PFNGLBLENDEQUATIONPROC)glBlendEquationOES;
	generateMipMap = (PFNGLGENERATEMIPMAPPROC)glGenerateMipmapOES;

	genBuffers = glGenBuffers;
	bindBuffer = glBindBuffer;
	bufferData = glBufferData;
	bufferSubData = glBufferSubData;
	deleteBuffers = glDeleteBuffers;
	isBuffer = glIsBuffer;

	activeTexture = glActiveTexture;
	clientActiveTexture = glClientActiveTexture;
	multiTexCoord4x = (PFNGLMULTITEXCOORD4XPROC)glMultiTexCoord4x;
	multiTexCoord4f = mobile_glMultiTexCoord4f;
	compressedTexImage2D = glCompressedTexImage2D;

	clearDepthx = glClearDepthx;
	clearColorx = glClearColorx;
	color4x = glColor4x;
	normal3x = glNormal3x;
	loadMatrixx = glLoadMatrixx;
	multMatrixx = glMultMatrixx;
	translatex = glTranslatex;
	scalex = glScalex;
	rotatex = glRotatex;
	alphaFuncx = glAlphaFuncx;
	clipPlanex = glClipPlanex;
	lightx = glLightx;
	lightxv = glLightxv;
	lightModelx = glLightModelx;
	lightModelxv = glLightModelxv;
	materialx = glMaterialx;
	materialxv = glMaterialxv;
	fogx = glFogx;
	fogxv = glFogxv;
	texParameterx = glTexParameterx;
	texEnvx = glTexEnvx;
	texEnvxv = glTexEnvxv;
	polygonOffsetx = glPolygonOffsetx;
	lineWidthx = glLineWidthx;
	pointSizex = glPointSizex;
	getFixedv = glGetFixedv;
	getTexEnvxv = glGetTexEnvxv;
#else
	if (!RasterizerGLES1::is_gles_over_gl()) {
		// ===============================
		// Dynamic Resolution (ES 1.0 / 1.1, CM & CL - Android, ANGLE, Vincent, EGL)
		// ===============================
#define RESOLVE_GLES1(ptr, type, primary, fallback)     \
	do {                                                \
		void *_sym = Polyfill::resolve_symbol(primary); \
		if (!_sym) {                                    \
			_sym = Polyfill::resolve_symbol(fallback);  \
		}                                               \
		ptr = reinterpret_cast<type>(_sym);             \
	} while (0)

		// FBOs (OES extensions)
		RESOLVE_GLES1(bindFramebuffer, PFNGLBINDFRAMEBUFFERPROC, "glBindFramebufferOES", nullptr);
		RESOLVE_GLES1(isFramebuffer, PFNGLISFRAMEBUFFERPROC, "glIsFramebufferOES", nullptr);
		RESOLVE_GLES1(blendFuncSeparate, PFNGLBLENDFUNCSEPARATEPROC, "glBlendFuncSeparateOES", nullptr);
		RESOLVE_GLES1(checkFrameBufferStatus, PFNGLCHECKFRAMEBUFFERSTATUSPROC, "glCheckFramebufferStatusOES", nullptr);
		RESOLVE_GLES1(deleteFrameBuffers, PFNGLDELETEFRAMEBUFFERSPROC, "glDeleteFramebuffersOES", nullptr);
		RESOLVE_GLES1(genFrameBuffers, PFNGLGENFRAMEBUFFERSPROC, "glGenFramebuffersOES", nullptr);
		RESOLVE_GLES1(genRenderBuffers, PFNGLGENRENDERBUFFERSPROC, "glGenRenderbuffersOES", nullptr);
		RESOLVE_GLES1(renderBufferStorage, PFNGLRENDERBUFFERSTORAGEPROC, "glRenderbufferStorageOES", nullptr);
		RESOLVE_GLES1(deleteRenderBuffers, PFNGLDELETERENDERBUFFERSPROC, "glDeleteRenderbuffersOES", nullptr);
		RESOLVE_GLES1(bindRenderBuffer, PFNGLBINDRENDERBUFFERPROC, "glBindRenderbufferOES", nullptr);
		RESOLVE_GLES1(frameBufferRenderBuffer, PFNGLFRAMEBUFFERRENDERBUFFERPROC, "glFramebufferRenderbufferOES", nullptr);
		RESOLVE_GLES1(framebufferTexture2D, PFNGLFRAMEBUFFERTEXTURE2DPROC, "glFramebufferTexture2DOES", nullptr);
		RESOLVE_GLES1(blendEquation, PFNGLBLENDEQUATIONPROC, "glBlendEquationOES", nullptr);
		RESOLVE_GLES1(generateMipMap, PFNGLGENERATEMIPMAPPROC, "glGenerateMipmapOES", nullptr);

		// DepthRange
		RESOLVE_GLES1(depthRangef, PFNGLDEPTHRANGEFPROC, "glDepthRangef", "glDepthRangefOES");
		RESOLVE_GLES1(depthRangex, PFNGLDEPTHRANGEXPROC, "glDepthRangex", "glDepthRangexOES");

		// VBOs
		RESOLVE_GLES1(genBuffers, PFNGLGENBUFFERSPROC, "glGenBuffers", "glGenBuffersOES");
		RESOLVE_GLES1(bindBuffer, PFNGLBINDBUFFERPROC, "glBindBuffer", "glBindBufferOES");
		RESOLVE_GLES1(bufferData, PFNGLBUFFERDATAPROC, "glBufferData", "glBufferDataOES");
		RESOLVE_GLES1(bufferSubData, PFNGLBUFFERSUBDATAPROC, "glBufferSubData", "glBufferSubDataOES");
		RESOLVE_GLES1(deleteBuffers, PFNGLDELETEBUFFERSPROC, "glDeleteBuffers", "glDeleteBuffersOES");
		RESOLVE_GLES1(isBuffer, PFNGLISBUFFERPROC, "glIsBuffer", "glIsBufferOES");

		// Multitexture & Compression
		RESOLVE_GLES1(activeTexture, PFNGLACTIVETEXTUREPROC, "glActiveTexture", nullptr);
		RESOLVE_GLES1(clientActiveTexture, PFNGLCLIENTACTIVETEXTUREPROC, "glClientActiveTexture", nullptr);
		RESOLVE_GLES1(multiTexCoord4f, PFNGLMULTITEXCOORD4FPROC, "glMultiTexCoord4f", nullptr);
		RESOLVE_GLES1(multiTexCoord4x, PFNGLMULTITEXCOORD4XPROC, "glMultiTexCoord4x", "glMultiTexCoord4xOES");
#if defined(ANDROID_ENABLED) || defined(IOS_ENABLED)
		if (!multiTexCoord4f && multiTexCoord4x) {
			multiTexCoord4f = mobile_glMultiTexCoord4f;
		}
#endif
		RESOLVE_GLES1(compressedTexImage2D, PFNGLCOMPRESSEDTEXIMAGE2DPROC, "glCompressedTexImage2D", nullptr);

		// ES-CL fixed-point (*x) entry points
		RESOLVE_GLES1(clearDepthx, PFNGLCLEARDEPTHXPROC, "glClearDepthx", "glClearDepthxOES");
		RESOLVE_GLES1(clearColorx, PFNGLCLEARCOLORXPROC, "glClearColorx", "glClearColorxOES");
		RESOLVE_GLES1(color4x, PFNGLCOLOR4XPROC, "glColor4x", "glColor4xOES");
		RESOLVE_GLES1(normal3x, PFNGLNORMAL3XPROC, "glNormal3x", "glNormal3xOES");
		RESOLVE_GLES1(loadMatrixx, PFNGLLOADMATRIXXPROC, "glLoadMatrixx", "glLoadMatrixxOES");
		RESOLVE_GLES1(multMatrixx, PFNGLMULTMATRIXXPROC, "glMultMatrixx", "glMultMatrixxOES");
		RESOLVE_GLES1(translatex, PFNGLTRANSLATEXPROC, "glTranslatex", "glTranslatexOES");
		RESOLVE_GLES1(scalex, PFNGLSCALEXPROC, "glScalex", "glScalexOES");
		RESOLVE_GLES1(rotatex, PFNGLROTATEXPROC, "glRotatex", "glRotatexOES");
		RESOLVE_GLES1(alphaFuncx, PFNGLALPHAFUNCXPROC, "glAlphaFuncx", "glAlphaFuncxOES");
		RESOLVE_GLES1(clipPlanex, PFNGLCLIPPLANEXPROC, "glClipPlanex", "glClipPlanexOES");
		RESOLVE_GLES1(lightx, PFNGLLIGHTXPROC, "glLightx", "glLightxOES");
		RESOLVE_GLES1(lightxv, PFNGLLIGHTXVPROC, "glLightxv", "glLightxvOES");
		RESOLVE_GLES1(lightModelx, PFNGLLIGHTMODELXPROC, "glLightModelx", "glLightModelxOES");
		RESOLVE_GLES1(lightModelxv, PFNGLLIGHTMODELXVPROC, "glLightModelxv", "glLightModelxvOES");
		RESOLVE_GLES1(materialx, PFNGLMATERIALXPROC, "glMaterialx", "glMaterialxOES");
		RESOLVE_GLES1(materialxv, PFNGLMATERIALXVPROC, "glMaterialxv", "glMaterialxvOES");
		RESOLVE_GLES1(fogx, PFNGLFOGXPROC, "glFogx", "glFogxOES");
		RESOLVE_GLES1(fogxv, PFNGLFOGXVPROC, "glFogxv", "glFogxvOES");
		RESOLVE_GLES1(texParameterx, PFNGLTEXPARAMETERXPROC, "glTexParameterx", "glTexParameterxOES");
		RESOLVE_GLES1(texEnvx, PFNGLTEXENVXPROC, "glTexEnvx", "glTexEnvxOES");
		RESOLVE_GLES1(texEnvxv, PFNGLTEXENVXVPROC, "glTexEnvxv", "glTexEnvxvOES");
		RESOLVE_GLES1(polygonOffsetx, PFNGLPOLYGONOFFSETXPROC, "glPolygonOffsetx", "glPolygonOffsetxOES");
		RESOLVE_GLES1(lineWidthx, PFNGLLINEWIDTHXPROC, "glLineWidthx", "glLineWidthxOES");
		RESOLVE_GLES1(pointSizex, PFNGLPOINTSIZEXPROC, "glPointSizex", "glPointSizexOES");
		RESOLVE_GLES1(getFixedv, PFNGLGETFIXEDVPROC, "glGetFixedv", "glGetFixedvOES");
		RESOLVE_GLES1(getTexEnvxv, PFNGLGETTEXENVXVPROC, "glGetTexEnvxv", "glGetTexEnvxvOES");

#undef RESOLVE_GLES1
	} else {
#if !defined(ANDROID_ENABLED)
		// ===============================
		// Desktop Dynamic Loading (GLAD)
		// ===============================

		// =========================================
		// Framebuffer
		// =========================================
		if (glBindFramebuffer != nullptr) {
			bindFramebuffer = glBindFramebuffer;
		} else if (glBindFramebufferOES != nullptr) {
			bindFramebuffer = (PFNGLBINDFRAMEBUFFERPROC)glBindFramebufferOES;
		} else if (glBindFramebufferEXT != nullptr) {
			bindFramebuffer = (PFNGLBINDFRAMEBUFFERPROC)glBindFramebufferEXT;
		}

		if (glIsFramebuffer != nullptr) {
			isFramebuffer = glIsFramebuffer;
		} else if (glIsFramebufferOES != nullptr) {
			isFramebuffer = (PFNGLISFRAMEBUFFERPROC)glIsFramebufferOES;
		} else if (glIsFramebufferEXT != nullptr) {
			isFramebuffer = (PFNGLISFRAMEBUFFERPROC)glIsFramebufferEXT;
		}

		if (glBlendFuncSeparate != nullptr) {
			blendFuncSeparate = glBlendFuncSeparate;
		} else if (glBlendFuncSeparateOES != nullptr) {
			blendFuncSeparate = (PFNGLBLENDFUNCSEPARATEPROC)glBlendFuncSeparateOES;
		} else if (glBlendFuncSeparateEXT != nullptr) {
			blendFuncSeparate = (PFNGLBLENDFUNCSEPARATEPROC)glBlendFuncSeparateEXT;
		}

		if (glCheckFramebufferStatus != nullptr) {
			checkFrameBufferStatus = glCheckFramebufferStatus;
		} else if (glCheckFramebufferStatusOES != nullptr) {
			checkFrameBufferStatus = (PFNGLCHECKFRAMEBUFFERSTATUSPROC)glCheckFramebufferStatusOES;
		} else if (glCheckFramebufferStatusEXT != nullptr) {
			checkFrameBufferStatus = (PFNGLCHECKFRAMEBUFFERSTATUSPROC)glCheckFramebufferStatusEXT;
		}

		if (glDeleteFramebuffers != nullptr) {
			deleteFrameBuffers = glDeleteFramebuffers;
		} else if (glDeleteFramebuffersOES != nullptr) {
			deleteFrameBuffers = (PFNGLDELETEFRAMEBUFFERSPROC)glDeleteFramebuffersOES;
		} else if (glDeleteFramebuffersEXT != nullptr) {
			deleteFrameBuffers = (PFNGLDELETEFRAMEBUFFERSPROC)glDeleteFramebuffersEXT;
		}

		if (glGenFramebuffers != nullptr) {
			genFrameBuffers = glGenFramebuffers;
		} else if (glGenFramebuffersOES != nullptr) {
			genFrameBuffers = (PFNGLGENFRAMEBUFFERSPROC)glGenFramebuffersOES;
		} else if (glGenFramebuffersEXT != nullptr) {
			genFrameBuffers = (PFNGLGENFRAMEBUFFERSPROC)glGenFramebuffersEXT;
		}

		if (glGenRenderbuffers != nullptr) {
			genRenderBuffers = glGenRenderbuffers;
		} else if (glGenRenderbuffersOES != nullptr) {
			genRenderBuffers = (PFNGLGENRENDERBUFFERSPROC)glGenRenderbuffersOES;
		} else if (glGenRenderbuffersEXT != nullptr) {
			genRenderBuffers = (PFNGLGENRENDERBUFFERSPROC)glGenRenderbuffersEXT;
		}

		if (glRenderbufferStorage != nullptr) {
			renderBufferStorage = glRenderbufferStorage;
		} else if (glRenderbufferStorageOES != nullptr) {
			renderBufferStorage = (PFNGLRENDERBUFFERSTORAGEPROC)glRenderbufferStorageOES;
		} else if (glRenderbufferStorageEXT != nullptr) {
			renderBufferStorage = (PFNGLRENDERBUFFERSTORAGEPROC)glRenderbufferStorageEXT;
		}

		if (glDeleteRenderbuffers != nullptr) {
			deleteRenderBuffers = glDeleteRenderbuffers;
		} else if (glDeleteRenderbuffersOES != nullptr) {
			deleteRenderBuffers = (PFNGLDELETERENDERBUFFERSPROC)glDeleteRenderbuffersOES;
		} else if (glDeleteRenderbuffersEXT != nullptr) {
			deleteRenderBuffers = (PFNGLDELETERENDERBUFFERSPROC)glDeleteRenderbuffersEXT;
		}

		if (glBindRenderbuffer != nullptr) {
			bindRenderBuffer = glBindRenderbuffer;
		} else if (glBindRenderbufferOES != nullptr) {
			bindRenderBuffer = (PFNGLBINDRENDERBUFFERPROC)glBindRenderbufferOES;
		} else if (glBindRenderbufferEXT != nullptr) {
			bindRenderBuffer = (PFNGLBINDRENDERBUFFERPROC)glBindRenderbufferEXT;
		}

		if (glBlendEquation != nullptr) {
			blendEquation = glBlendEquation;
		} else if (glBlendEquationOES != nullptr) {
			blendEquation = (PFNGLBLENDEQUATIONPROC)glBlendEquationOES;
		}

		if (glFramebufferRenderbuffer != nullptr) {
			frameBufferRenderBuffer = glFramebufferRenderbuffer;
		} else if (glFramebufferRenderbufferOES != nullptr) {
			frameBufferRenderBuffer = (PFNGLFRAMEBUFFERRENDERBUFFERPROC)glFramebufferRenderbufferOES;
		} else if (glFramebufferRenderbufferEXT != nullptr) {
			frameBufferRenderBuffer = (PFNGLFRAMEBUFFERRENDERBUFFERPROC)glFramebufferRenderbufferEXT;
		}

		if (glFramebufferTexture2D != nullptr) {
			framebufferTexture2D = glFramebufferTexture2D;
		} else if (glFramebufferTexture2DOES != nullptr) {
			framebufferTexture2D = (PFNGLFRAMEBUFFERTEXTURE2DPROC)glFramebufferTexture2DOES;
		} else if (glFramebufferTexture2DEXT != nullptr) {
			framebufferTexture2D = (PFNGLFRAMEBUFFERTEXTURE2DPROC)glFramebufferTexture2DEXT;
		}

		// Pick one of the depth ranges (at least ONE has to exist)
		if (glDepthRange != nullptr) {
			depthRange = glDepthRange;
		}
		if (glDepthRangef != nullptr) {
			depthRangef = glDepthRangef;
		}
		if (glDepthRangex != nullptr) {
			depthRangex = (PFNGLDEPTHRANGEXPROC)glDepthRangex;
		}

		if (glGenerateMipmap != nullptr) {
			generateMipMap = glGenerateMipmap;
		} else if (glGenerateMipmapOES != nullptr) {
			generateMipMap = (PFNGLGENERATEMIPMAPPROC)glGenerateMipmapOES;
		} else if (glGenerateMipmapEXT != nullptr) {
			generateMipMap = (PFNGLGENERATEMIPMAPPROC)glGenerateMipmapEXT;
		}

		if (glDrawBuffer != nullptr) {
			drawBuffer = glDrawBuffer;
		}
		if (glReadBuffer != nullptr) {
			readBuffer = glReadBuffer;
		}

		// =========================================
		// VBOs
		// =========================================
		if (glGenBuffers != nullptr) {
			genBuffers = glGenBuffers;
		} else if (glGenBuffersARB != nullptr) {
			genBuffers = (PFNGLGENBUFFERSPROC)glGenBuffersARB;
		}

		if (glBindBuffer != nullptr) {
			bindBuffer = glBindBuffer;
		} else if (glBindBufferARB != nullptr) {
			bindBuffer = (PFNGLBINDBUFFERPROC)glBindBufferARB;
		}

		if (glBufferData != nullptr) {
			bufferData = glBufferData;
		} else if (glBufferDataARB != nullptr) {
			bufferData = (PFNGLBUFFERDATAPROC)glBufferDataARB;
		}

		if (glBufferSubData != nullptr) {
			bufferSubData = glBufferSubData;
		} else if (glBufferSubDataARB != nullptr) {
			bufferSubData = (PFNGLBUFFERSUBDATAPROC)glBufferSubDataARB;
		}

		if (glDeleteBuffers != nullptr) {
			deleteBuffers = glDeleteBuffers;
		} else if (glDeleteBuffersARB != nullptr) {
			deleteBuffers = (PFNGLDELETEBUFFERSPROC)glDeleteBuffersARB;
		}

		if (glIsBuffer != nullptr) {
			isBuffer = glIsBuffer;
		} else if (glIsBufferARB != nullptr) {
			isBuffer = (PFNGLISBUFFERPROC)glIsBufferARB;
		}

		// =========================================
		// Multitexture
		// =========================================
		if (glActiveTexture != nullptr) {
			activeTexture = glActiveTexture;
		} else if (glActiveTextureARB != nullptr) {
			activeTexture = (PFNGLACTIVETEXTUREPROC)glActiveTextureARB;
		}

		if (glClientActiveTexture != nullptr) {
			clientActiveTexture = glClientActiveTexture;
		} else if (glClientActiveTextureARB != nullptr) {
			clientActiveTexture = (PFNGLCLIENTACTIVETEXTUREPROC)glClientActiveTextureARB;
		}

		if (glMultiTexCoord4f != nullptr) {
			multiTexCoord4f = glMultiTexCoord4f;
		} else if (glMultiTexCoord4fARB != nullptr) {
			multiTexCoord4f = (PFNGLMULTITEXCOORD4FPROC)glMultiTexCoord4fARB;
		}

		if (glCompressedTexImage2D != nullptr) {
			compressedTexImage2D = glCompressedTexImage2D;
		} else if (glCompressedTexImage2DARB != nullptr) {
			compressedTexImage2D = (PFNGLCOMPRESSEDTEXIMAGE2DPROC)glCompressedTexImage2DARB;
		}

		// =========================================
		// ES-CL Fixed-Point Shims for Desktop GL
		// =========================================
		if (depthRangex == nullptr) {
			depthRangex = desktop_glDepthRangex;
		}
		clearDepthx = desktop_glClearDepthx;
		clearColorx = desktop_glClearColorx;
		color4x = desktop_glColor4x;
		normal3x = desktop_glNormal3x;
		multiTexCoord4x = desktop_glMultiTexCoord4x;
		loadMatrixx = desktop_glLoadMatrixx;
		multMatrixx = desktop_glMultMatrixx;
		translatex = desktop_glTranslatex;
		scalex = desktop_glScalex;
		rotatex = desktop_glRotatex;
		alphaFuncx = desktop_glAlphaFuncx;
		clipPlanex = desktop_glClipPlanex;
		lightx = desktop_glLightx;
		lightxv = desktop_glLightxv;
		lightModelx = desktop_glLightModelx;
		lightModelxv = desktop_glLightModelxv;
		materialx = desktop_glMaterialx;
		materialxv = desktop_glMaterialxv;
		fogx = desktop_glFogx;
		fogxv = desktop_glFogxv;
		texParameterx = desktop_glTexParameterx;
		texEnvx = desktop_glTexEnvx;
		texEnvxv = desktop_glTexEnvxv;
		polygonOffsetx = desktop_glPolygonOffsetx;
		lineWidthx = desktop_glLineWidthx;
		pointSizex = desktop_glPointSizex;
		getFixedv = desktop_glGetFixedv;
		getTexEnvxv = desktop_glGetTexEnvxv;
#endif // !ANDROID_ENABLED
	}
#endif
}

} //namespace GLES1

#endif // GLES1_ENABLED
