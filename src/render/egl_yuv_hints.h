#pragma once

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <vector>

#include "render/drm_yuv.h"
#include "render/yuv.h"

namespace cutefish::render {

inline void appendEglYuvHints(std::vector<EGLint> &attributes, uint32_t format, YuvEncoding encoding)
{
#if defined(EGL_EXT_image_dma_buf_import) && defined(EGL_YUV_COLOR_SPACE_HINT_EXT) \
        && defined(EGL_SAMPLE_RANGE_HINT_EXT)
    if (!isYuvFormat(format))
        return;
    EGLint matrix = EGL_ITU_REC709_EXT;
    switch (encoding.matrix) {
    case YuvMatrix::Bt601:
        matrix = EGL_ITU_REC601_EXT;
        break;
    case YuvMatrix::Bt709:
        break;
    case YuvMatrix::Bt2020:
#ifdef EGL_ITU_REC2020_EXT
        matrix = EGL_ITU_REC2020_EXT;
        break;
#else
        return;
#endif
    }
    const EGLint range = encoding.range == YuvRange::Full ? EGL_YUV_FULL_RANGE_EXT
                                                          : EGL_YUV_NARROW_RANGE_EXT;
    attributes.insert(attributes.end(),
                      {EGL_YUV_COLOR_SPACE_HINT_EXT, matrix, EGL_SAMPLE_RANGE_HINT_EXT, range});
#else
    (void)attributes;
    (void)format;
    (void)encoding;
#endif
}

} // namespace cutefish::render
