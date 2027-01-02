// Copyright 2026 Reion Wong <reionwong@gmail.com>
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "render/egl_context.h"

#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <drm_fourcc.h>
#include <algorithm>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "core/logging.h"
#include "render/egl_render_target.h"

namespace cutefish::render {

class EglDisplay
{
public:
    static std::shared_ptr<EglDisplay> acquire(EGLDisplay display)
    {
        if (display == EGL_NO_DISPLAY)
            return nullptr;
        std::lock_guard lock(s_mutex);
        auto &users = s_displays[display];
        if (!users && !eglInitialize(display, nullptr, nullptr)) {
            s_displays.erase(display);
            return nullptr;
        }
        ++users;
        return std::shared_ptr<EglDisplay>(new EglDisplay(display));
    }

    ~EglDisplay()
    {
        std::lock_guard lock(s_mutex);
        if (--s_displays.at(m_display) == 0) {
            eglTerminate(m_display);
            s_displays.erase(m_display);
        }
    }

private:
    explicit EglDisplay(EGLDisplay display)
        : m_display(display)
    {
    }

    EGLDisplay m_display;
    // EGL initialization is not reference-counted, even when contexts share a display.
    static std::map<EGLDisplay, size_t> s_displays;
    static std::mutex s_mutex;
};

std::map<EGLDisplay, size_t> EglDisplay::s_displays;
std::mutex EglDisplay::s_mutex;

namespace {

std::string eglString(EGLDisplay display, EGLint name)
{
    const char *value = eglQueryString(display, name);
    return value ? value : "";
}

std::string glString(GLenum name)
{
    const auto *value = glGetString(name);
    return value ? reinterpret_cast<const char *>(value) : "";
}

} // namespace

bool hasExtension(std::string_view list, std::string_view extension)
{
    if (extension.empty())
        return false;
    for (size_t from = list.find(extension); from != std::string_view::npos;
         from = list.find(extension, from + 1)) {
        const size_t end = from + extension.size();
        if ((from == 0 || list[from - 1] == ' ') && (end == list.size() || list[end] == ' '))
            return true;
    }
    return false;
}

std::shared_ptr<EglContext> EglContext::create(gbm_device *device, uint32_t format)
{
    auto getDisplay = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
            eglGetProcAddress("eglGetPlatformDisplayEXT"));
    if (!getDisplay)
        return nullptr;
    auto context = std::shared_ptr<EglContext>(new EglContext);
    if (!context->initialize(getDisplay(EGL_PLATFORM_GBM_KHR, device, nullptr), format, -1, true))
        return nullptr;
    return context;
}

std::shared_ptr<EglContext> EglContext::createSurfaceless(int alphaSize)
{
    auto context = std::shared_ptr<EglContext>(new EglContext);
    if (!context->initialize(
                eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr),
                0, alphaSize, false)
        || !context->makeCurrent())
        return nullptr;
    return context;
}

EGLConfig EglContext::chooseConfig(uint32_t format) const
{
    if (m_display == EGL_NO_DISPLAY)
        return nullptr;
    const bool fp16 = format == DRM_FORMAT_ABGR16161616F;
    if (fp16 && !hasExtension(m_extensions, "EGL_EXT_pixel_format_float"))
        return nullptr;
    const bool tenBit = format == DRM_FORMAT_ARGB2101010;
    const EGLint channelSize = fp16 ? 16 : tenBit ? 10 : 8;
    const EGLint alphaSize = fp16 ? 16
            : tenBit              ? 2
            : format == DRM_FORMAT_ARGB8888 ? 8
                                            : 0;
    const EGLint attributes[] = {EGL_SURFACE_TYPE,
                                 EGL_WINDOW_BIT,
                                 EGL_RENDERABLE_TYPE,
                                 EGL_OPENGL_ES2_BIT,
                                 EGL_RED_SIZE,
                                 channelSize,
                                 EGL_GREEN_SIZE,
                                 channelSize,
                                 EGL_BLUE_SIZE,
                                 channelSize,
                                 EGL_ALPHA_SIZE,
                                 alphaSize,
                                 fp16 ? EGL_COLOR_COMPONENT_TYPE_EXT : EGL_NONE,
                                 fp16 ? EGL_COLOR_COMPONENT_TYPE_FLOAT_EXT : EGL_NONE,
                                 EGL_NONE};
    EGLint count = 0;
    if (!eglChooseConfig(m_display, attributes, nullptr, 0, &count) || !count)
        return nullptr;
    std::vector<EGLConfig> configs(count);
    if (!eglChooseConfig(m_display, attributes, configs.data(), count, &count))
        return nullptr;
    for (int i = 0; i < count; ++i) {
        EGLint value = 0;
        if (eglGetConfigAttrib(m_display, configs[i], EGL_NATIVE_VISUAL_ID, &value)
            && uint32_t(value) == format) {
            return configs[i];
        }
    }
    return nullptr;
}

bool EglContext::supportsScanoutFormat(uint32_t format) const
{
    if (!format)
        return false;
    if (!m_noConfigContext && format != m_format)
        return false;
    return chooseConfig(format) != nullptr;
}

bool EglContext::initialize(EGLDisplay display, uint32_t format, int alphaSize, bool highPriority)
{
    m_displayOwner = EglDisplay::acquire(display);
    if (!m_displayOwner)
        return false;
    m_display = display;
    m_format = format;
    if (!eglBindAPI(EGL_OPENGL_ES_API))
        return false;
    m_extensions = eglString(m_display, EGL_EXTENSIONS);
    m_eglVendor = eglString(m_display, EGL_VENDOR);
    m_eglVersion = eglString(m_display, EGL_VERSION);
    if (alphaSize < 0) {
        m_config = chooseConfig(format);
    } else {
        const EGLint attributes[] = {EGL_SURFACE_TYPE,
                                     EGL_PBUFFER_BIT,
                                     EGL_RENDERABLE_TYPE,
                                     EGL_OPENGL_ES2_BIT,
                                     EGL_RED_SIZE,
                                     8,
                                     EGL_GREEN_SIZE,
                                     8,
                                     EGL_BLUE_SIZE,
                                     8,
                                     EGL_ALPHA_SIZE,
                                     std::max(0, alphaSize),
                                     EGL_NONE};
        EGLint count = 0;
        if (!eglChooseConfig(m_display, attributes, nullptr, 0, &count) || !count)
            return false;
        std::vector<EGLConfig> configs(count);
        if (!eglChooseConfig(m_display, attributes, configs.data(), count, &count))
            return false;
        for (int i = 0; i < count; ++i) {
            EGLint value = 0;
            if (eglGetConfigAttrib(m_display, configs[i], EGL_ALPHA_SIZE, &value)
                && value == alphaSize) {
                m_config = configs[i];
                break;
            }
        }
    }
    if (!m_config)
        return false;
    m_noConfigContext =
            alphaSize < 0 && hasExtension(m_extensions, "EGL_KHR_no_config_context");
    const EGLConfig contextConfig = m_noConfigContext ? EGL_NO_CONFIG_KHR : m_config;
    if (highPriority && hasExtension(m_extensions, "EGL_IMG_context_priority")) {
        const EGLint highPriorityAttributes[] = {
            EGL_CONTEXT_CLIENT_VERSION, 2,
            EGL_CONTEXT_PRIORITY_LEVEL_IMG, EGL_CONTEXT_PRIORITY_HIGH_IMG,
            EGL_NONE
        };
        m_context = eglCreateContext(m_display, contextConfig, EGL_NO_CONTEXT,
                                     highPriorityAttributes);
    }
    if (m_context == EGL_NO_CONTEXT) {
        const EGLint contextAttributes[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
        m_context = eglCreateContext(m_display, contextConfig, EGL_NO_CONTEXT, contextAttributes);
    }
    if (m_context == EGL_NO_CONTEXT && m_noConfigContext) {
        m_noConfigContext = false;
        const EGLint contextAttributes[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
        m_context = eglCreateContext(m_display, m_config, EGL_NO_CONTEXT, contextAttributes);
    }
    if (m_context == EGL_NO_CONTEXT)
        return false;
    if (highPriority && hasExtension(m_extensions, "EGL_IMG_context_priority")) {
        EGLint priority = EGL_CONTEXT_PRIORITY_MEDIUM_IMG;
        if (eglQueryContext(m_display, m_context, EGL_CONTEXT_PRIORITY_LEVEL_IMG, &priority)) {
            CF_INFO(cfRender).printf("EGL context priority: %s",
                                     priority == EGL_CONTEXT_PRIORITY_HIGH_IMG ? "high"
                                             : priority == EGL_CONTEXT_PRIORITY_LOW_IMG ? "low"
                                             : "medium");
        }
    }
    CF_INFO(cfRender).printf("EGL vendor: %s", m_eglVendor.c_str());
    CF_INFO(cfRender).printf("EGL version: %s", m_eglVersion.c_str());
    return true;
}

EglContext::~EglContext()
{
    if (m_display == EGL_NO_DISPLAY)
        return;
    if (m_context != EGL_NO_CONTEXT) {
        if (isCurrent())
            eglMakeCurrent(m_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(m_display, m_context);
    }
    m_retirementTarget.reset();
}

bool EglContext::makeCurrent(EGLSurface surface)
{
    if (surface == EGL_NO_SURFACE && !supports("EGL_KHR_surfaceless_context")) {
        if (!m_retirementTarget)
            m_retirementTarget = EglRenderTarget::createPbuffer(m_display, m_config, {1, 1});
        if (!m_retirementTarget)
            return false;
        surface = m_retirementTarget->eglSurface();
    }
    if (!eglMakeCurrent(m_display, surface, surface, m_context))
        return false;
    if (m_glesRenderer.empty()) {
        m_glExtensions = glString(GL_EXTENSIONS);
        m_glesRenderer = glString(GL_RENDERER);
        m_glesVersion = glString(GL_VERSION);
        probeFp16ColorBuffer();
        CF_INFO(cfRender).printf("GLES renderer: %s", m_glesRenderer.c_str());
        CF_INFO(cfRender).printf("GLES version: %s", m_glesVersion.c_str());
    }
    return true;
}

bool EglContext::isCurrent() const
{
    return m_context != EGL_NO_CONTEXT && eglGetCurrentContext() == m_context;
}

bool EglContext::supports(const char *extension) const
{
    return hasExtension(m_extensions, extension);
}

bool EglContext::supportsGl(const char *extension) const
{
    return hasExtension(m_glExtensions, extension);
}

void EglContext::probeFp16ColorBuffer()
{
    m_fp16ColorBuffer = false;
    if (!supportsGl("GL_EXT_color_buffer_float")
        && !supportsGl("GL_EXT_color_buffer_half_float"))
        return;
    // Drain any stale GL error before probing so our error check only reflects
    // the FP16 attachment and blend probe.
    while (glGetError() != GL_NO_ERROR) {
    }
    GLint prevTexture = 0;
    GLint prevFramebuffer = 0;
    const GLboolean prevBlend = glIsEnabled(GL_BLEND);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTexture);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFramebuffer);

    GLuint texture = 0;
    GLuint framebuffer = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, 1, 1, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (complete) {
        // Verify float blending against the FP16 attachment does not raise a GL error.
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        complete = glGetError() == GL_NO_ERROR;
    }
    if (!prevBlend)
        glDisable(GL_BLEND);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFramebuffer));
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTexture));
    glDeleteFramebuffers(1, &framebuffer);
    glDeleteTextures(1, &texture);
    m_fp16ColorBuffer = complete && glGetError() == GL_NO_ERROR;
}

bool EglContext::supports10BitColorBuffer() const
{
    EGLint red = 0, green = 0, blue = 0;
    if (!m_config || !eglGetConfigAttrib(m_display, m_config, EGL_RED_SIZE, &red)
        || !eglGetConfigAttrib(m_display, m_config, EGL_GREEN_SIZE, &green)
        || !eglGetConfigAttrib(m_display, m_config, EGL_BLUE_SIZE, &blue))
        return false;
    return red >= 10 && green >= 10 && blue >= 10;
}

ScopedEglCurrent::ScopedEglCurrent(EglContext &context)
    : m_display(eglGetCurrentDisplay())
    , m_context(eglGetCurrentContext())
    , m_draw(eglGetCurrentSurface(EGL_DRAW))
    , m_read(eglGetCurrentSurface(EGL_READ))
    , m_owner(context)
    , m_changed(!context.isCurrent())
    , m_valid(!m_changed || context.makeCurrent())
{
}

ScopedEglCurrent::~ScopedEglCurrent()
{
    if (!m_changed || !m_valid)
        return;
    if (m_context != EGL_NO_CONTEXT)
        eglMakeCurrent(m_display, m_draw, m_read, m_context);
    else
        eglMakeCurrent(m_owner.display(), EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
}

} // namespace cutefish::render
