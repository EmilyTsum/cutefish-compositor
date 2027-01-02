#pragma once

#include <cstdint>
#include <drm_fourcc.h>

namespace cutefish::render {

inline bool isOpaqueYuvFormat(uint32_t format)
{
    switch (format) {
    case DRM_FORMAT_XYUV8888:
    case DRM_FORMAT_YUYV:
    case DRM_FORMAT_YVYU:
    case DRM_FORMAT_UYVY:
    case DRM_FORMAT_VYUY:
    case DRM_FORMAT_NV12:
    case DRM_FORMAT_NV21:
    case DRM_FORMAT_NV16:
    case DRM_FORMAT_NV61:
    case DRM_FORMAT_NV24:
    case DRM_FORMAT_NV42:
    case DRM_FORMAT_P010:
    case DRM_FORMAT_P012:
    case DRM_FORMAT_P016:
    case DRM_FORMAT_P210:
    case DRM_FORMAT_YUV420:
    case DRM_FORMAT_YVU420:
    case DRM_FORMAT_YUV422:
    case DRM_FORMAT_YVU422:
    case DRM_FORMAT_YUV444:
    case DRM_FORMAT_YVU444:
    case DRM_FORMAT_YUV410:
    case DRM_FORMAT_YVU410:
    case DRM_FORMAT_YUV411:
    case DRM_FORMAT_YVU411:
    case DRM_FORMAT_Y210:
    case DRM_FORMAT_Y212:
    case DRM_FORMAT_Y216:
    case DRM_FORMAT_NV15:
    case DRM_FORMAT_P030:
    case DRM_FORMAT_YUV420_8BIT:
    case DRM_FORMAT_YUV420_10BIT:
#ifdef DRM_FORMAT_S010
    case DRM_FORMAT_S010:
    case DRM_FORMAT_S210:
    case DRM_FORMAT_S410:
    case DRM_FORMAT_S012:
    case DRM_FORMAT_S212:
    case DRM_FORMAT_S412:
    case DRM_FORMAT_S016:
    case DRM_FORMAT_S216:
    case DRM_FORMAT_S416:
#endif
#ifdef DRM_FORMAT_NV20
    case DRM_FORMAT_NV20:
#endif
#ifdef DRM_FORMAT_NV30
    case DRM_FORMAT_NV30:
#endif
#ifdef DRM_FORMAT_P230
    case DRM_FORMAT_P230:
#endif
        return true;
    default:
        return false;
    }
}

inline bool isYuvFormat(uint32_t format)
{
    return isOpaqueYuvFormat(format) || format == DRM_FORMAT_AYUV || format == DRM_FORMAT_Y410
            || format == DRM_FORMAT_Y412 || format == DRM_FORMAT_Y416;
}

} // namespace cutefish::render
