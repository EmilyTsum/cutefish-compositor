// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE.chromium file.
//
// Upstream: chromium/src/components/exo/buffer.cc
// Revision: 7acd40ddefff49c9d36144999aafdbb674dbd07a

#include "compositor/dmabuf_buffer.h"

#include <linux/dma-buf.h>
#include <sys/ioctl.h>

#include <cerrno>

#include "core/logging.h"
#include "render/drm_yuv.h"

namespace cutefish::compositor {

std::unique_ptr<DmaBufBuffer> DmaBufBuffer::create(render::DmaBufDevice* device,
                                                   render::DmaBufAttributes attributes)
{
    if (!device)
        return nullptr;

    // Import before the wl_buffer exists, so a failure is reported as
    // params.failed.
    std::shared_ptr<render::Texture> texture = device->importDmaBuf(attributes);
    if (!texture) {
        CF_WARNING(cfCompositor).printf(
                "Failed to import a %dx%d DMA-BUF, format 0x%08x modifier 0x%016llx",
                attributes.size.width(), attributes.size.height(), attributes.format,
                static_cast<unsigned long long>(attributes.modifier));
        return nullptr;
    }

    const render::PixelFormat format = texture->format();
    return std::unique_ptr<DmaBufBuffer>(
        new DmaBufBuffer(std::move(attributes), std::move(texture), format));
}

DmaBufBuffer::DmaBufBuffer(render::DmaBufAttributes attributes,
                           std::shared_ptr<render::Texture> texture, render::PixelFormat format)
    : m_attributes(std::move(attributes))
    , m_texture(std::move(texture))
    , m_format(format)
{
}

DmaBufBuffer::~DmaBufBuffer() = default;

std::shared_ptr<render::Texture> DmaBufBuffer::textureForColor(render::DmaBufDevice* device,
                                                               const core::ColorDescription& color)
{
    if (!device || !render::isYuvFormat(m_attributes.format))
        return m_texture;

    // EGLImage hints are immutable. Keep the validated default import and
    // one alternate view. Other surfaces can still hold either texture.
    const auto encoding = render::inferredYuvEncoding(color);
    if (encoding == render::YuvEncoding{})
        return m_texture;
    if (!m_altTexture || m_altEncoding != encoding) {
        auto texture = device->importDmaBuf(m_attributes, encoding);
        if (!texture)
            return m_texture;
        m_altTexture = std::move(texture);
        m_altEncoding = encoding;
    }
    return m_altTexture;
}

int DmaBufBuffer::stride() const
{
    return m_attributes.planes.empty() ? 0 : static_cast<int>(m_attributes.planes[0].stride);
}

std::vector<render::SyncFence> DmaBufBuffer::implicitFences() const
{
    std::vector<render::SyncFence> fences;
    for (const render::DmaBufPlane &plane : m_attributes.planes) {
        // READ asks for the writers a reader has to wait for.
        dma_buf_export_sync_file request = {.flags = DMA_BUF_SYNC_READ, .fd = -1};
        int result;
        do {
            result = ::ioctl(plane.fd.get(), DMA_BUF_IOCTL_EXPORT_SYNC_FILE, &request);
        } while (result != 0 && (errno == EINTR || errno == EAGAIN));
        if (result == 0)
            fences.emplace_back(ScopedFd(request.fd));
    }
    return fences;
}

} // namespace cutefish::compositor
