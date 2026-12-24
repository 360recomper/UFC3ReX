/**
 * @file    gpu/texture_upload.cpp
 * @brief   BC and RGBA host mirror texture builders, and mapped-memory
 *          texture upload.
 * @copyright Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *            All rights reserved.
 * @license   BSD 3-Clause License
 *            See LICENSE file in the project root for full license text.
 */
#include "gpu/frame.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

#include <plume_render_interface.h>

#include "core/profiling.h"

#include "core/logging.h"
#include "gpu/constant_buffers.h"
#include "gpu/format.h"
#include "gpu/texture_upload.h"
#include "gpu/upload_band.h"
#include "ufc_bc_decode_cpu.h"
#include "ufc_frame_diag.h"

namespace bd::gpu {

namespace {

// Dims + per-subresource upload list describing one host BC/RGBA mirror. The
// four BuildBCMirror* wrappers fill this and delegate to BuildBCMirrorCore.
struct BCMirrorDesc {
  ResourceType resource_type;
  plume::RenderTextureDimension tex_dim;
  plume::RenderTextureViewDimension view_dim;
  plume::RenderFormat format;
  u32 width;
  u32 height;
  u32 depth; // 0 for 2D/cube (GuestTexture::depth default), N volume
  u32 mip_levels;
  u32 array_size; // 1 for 2D/volume, 6 for cube
  plume::RenderTextureFlags flags;
  const char *caller_name;
};

struct BCSubresourceUpload {
  const void *data;
  size_t size;
  u32 width;            // footprint texel width
  u32 height;           // footprint texel height
  u32 fp_depth;         // footprint depth (1 for 2D/mip, N for volume)
  u32 row_width_texels; // PlacedFootprint rowWidth
  u32 subresource;      // mip index
  u32 array_index;      // array/face index (0 for non-cube)
  u32 dst_y = 0;
};

// No committed=true: every subresource is copyTextureRegion-uploaded before
// first sample. Per-texture committed heaps for thousands of BC textures
// triggered TDR during load. Uploads precede AllocateSlot so a failure path
// deletes the texture without leaking a slot (GuestTexture has no destructor-
// side slot release).
thread_local GuestTexture *t_reuse = nullptr;

bool CanReuse(const GuestTexture *t, const BCMirrorDesc &d) {
  // A borrowed immutable backing is never a copy destination. A rewrite of
  // either binding must produce a private image, including during retirement.
  return t && t->texture && t->textureHolder.get() == t->texture &&
         t->type == d.resource_type && t->width == d.width &&
         t->height == d.height && t->depth == d.depth && t->mipLevels == d.mip_levels &&
         t->format == d.format && t->viewDimension == d.view_dim && d.array_size == 1 &&
         t->descriptorIndex != kInvalidDescriptorIndex && !t->companion2D && !t->companionCube;
}

GuestTexture *BuildMirrorOnDevice(const BCMirrorDesc &d,
                                  const BCSubresourceUpload *uploads,
                                  u32 upload_count) {
  auto &s = state();
  std::lock_guard lock(s.mutex);
  GuestTexture *reuse = std::exchange(t_reuse, nullptr);
  if (!s.ready)
    return nullptr;
  BeginCommandList(s);
  if (!s.command_list_open)
    return nullptr;

  // Same shape as the texture being replaced: copy the new content into it. The barriers order the
  // copy after every earlier draw that sampled the old content, this frame's and earlier frames'.
  if (CanReuse(reuse, d)) {
    std::vector<ConstantAllocation> allocs(upload_count);
    SvrDiagTimer upload_timer(SvrDiag::kMirrorUpload);
    for (u32 i = 0; i < upload_count; ++i) {
      allocs[i] = UploadHostBytes(uploads[i].data, static_cast<u32>(uploads[i].size), 0x200);
      if (!allocs[i].memory)
        return nullptr;
    }
    plume::RenderTextureBarrier pre(reuse->texture, plume::RenderTextureLayout::COPY_DEST);
    s.command_list->barriers(plume::RenderBarrierStage::COPY, &pre, 1);
    for (u32 i = 0; i < upload_count; ++i) {
      s.command_list->copyTextureRegion(
          plume::RenderTextureCopyLocation::Subresource(reuse->texture, uploads[i].subresource,
                                                        uploads[i].array_index),
          plume::RenderTextureCopyLocation::PlacedFootprint(
              allocs[i].ref.ref, d.format, uploads[i].width, uploads[i].height,
              uploads[i].fp_depth, uploads[i].row_width_texels, allocs[i].ref.offset),
          0, uploads[i].dst_y, 0, nullptr);
    }
    plume::RenderTextureBarrier post(reuse->texture, plume::RenderTextureLayout::SHADER_READ);
    s.command_list->barriers(plume::RenderBarrierStage::GRAPHICS, &post, 1);
    reuse->layout = plume::RenderTextureLayout::SHADER_READ;
    return reuse;
  }

  std::optional<SvrDiagTimer> create_timer(std::in_place, SvrDiag::kMirrorCreate);
  auto *t = new GuestTexture(d.resource_type);
  t->width = d.width;
  t->height = d.height;
  t->depth = d.depth;
  t->mipLevels = d.mip_levels;
  t->format = d.format;
  t->viewDimension = d.view_dim;

  plume::RenderTextureDesc desc;
  desc.dimension = d.tex_dim;
  desc.width = d.width;
  desc.height = d.height;
  desc.depth = (d.depth > 0) ? d.depth : 1;
  desc.mipLevels = d.mip_levels;
  desc.arraySize = d.array_size;
  desc.format = d.format;
  desc.flags = d.flags;
  desc.multisampling.sampleCount = plume::RenderSampleCount::COUNT_1;
  t->textureHolder = CreateHostTexture(s.device.get(), desc, "bc-mirror");
  t->texture = t->textureHolder.get();
  if (!t->texture) {
    delete t;
    return nullptr;
  }

  plume::RenderTextureViewDesc view_desc;
  view_desc.format = d.format;
  view_desc.dimension = d.view_dim;
  view_desc.mipLevels = d.mip_levels;
  t->textureView = t->texture->createTextureView(view_desc);
  if (!t->textureView) {
    delete t;
    return nullptr;
  }
  create_timer.reset();

  std::vector<ConstantAllocation> allocs(upload_count);
  {
    SvrDiagTimer upload_timer(SvrDiag::kMirrorUpload);
    const auto u0 = std::chrono::steady_clock::now();
    size_t upload_bytes = 0;
    for (u32 i = 0; i < upload_count; ++i) {
      allocs[i] = UploadHostBytes(uploads[i].data,
                                  static_cast<u32>(uploads[i].size), 0x200);
      if (!allocs[i].memory) {
        BD_ERROR("{}: upload of subresource {} ({} bytes) failed", d.caller_name,
                 i, uploads[i].size);
        delete t;
        return nullptr;
      }
      upload_bytes += uploads[i].size;
    }
    // NR-14d: two 4K career runs spent ~40 ms a load frame in these copies, two others 2-3 ms.
    const double upload_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - u0).count();
    static std::atomic<u32> slow_logged{0};
    if (upload_ms > 5.0 && slow_logged.fetch_add(1, std::memory_order_relaxed) < 32)
      BD_INFO("[nr14d] slow mirror upload {}x{} fmt {}: {} KB in {} parts, {:.1f} ms", d.width,
              d.height, u32(d.format), upload_bytes >> 10, upload_count, upload_ms);
  }

  const u32 slot = AllocateSlot(s);
  if (slot == kInvalidDescriptorIndex) {
    BD_ERROR("{}: bindless heap full", d.caller_name);
    delete t;
    return nullptr;
  }
  s.texture_descriptor_set->setTexture(slot, t->texture,
                                       plume::RenderTextureLayout::SHADER_READ,
                                       t->textureView.get());
  t->descriptorIndex = slot;

  plume::RenderTextureBarrier pre(t->texture,
                                  plume::RenderTextureLayout::COPY_DEST);
  s.command_list->barriers(plume::RenderBarrierStage::COPY, &pre, 1);
  t->layout = plume::RenderTextureLayout::COPY_DEST;

  for (u32 i = 0; i < upload_count; ++i) {
    s.command_list->copyTextureRegion(
        plume::RenderTextureCopyLocation::Subresource(
            t->texture, uploads[i].subresource, uploads[i].array_index),
        plume::RenderTextureCopyLocation::PlacedFootprint(
            allocs[i].ref.ref, d.format, uploads[i].width, uploads[i].height,
            uploads[i].fp_depth, uploads[i].row_width_texels,
            allocs[i].ref.offset), 0, uploads[i].dst_y, 0, nullptr);
  }

  plume::RenderTextureBarrier post(t->texture,
                                   plume::RenderTextureLayout::SHADER_READ);
  s.command_list->barriers(plume::RenderBarrierStage::GRAPHICS, &post, 1);
  t->layout = plume::RenderTextureLayout::SHADER_READ;
  return t;
}

// NR-WHITEUI: false when this device can't create a BC texture whose level-0 width or height isn't
// a multiple of 4 (D3D12_OPTIONS8.UnalignedBlockTexturesSupported). Such a create fails, and the
// draw got the white debug texture: every menu bar and button on those GPUs.
std::atomic<bool> g_unaligned_bc_ok{true};

bool NeedsRgbaFallback(const BCMirrorDesc &d, ufc3_bc::Kind &kind) {
  if (g_unaligned_bc_ok.load(std::memory_order_relaxed) || (d.width % 4u == 0 && d.height % 4u == 0))
    return false;
  switch (d.format) {
  case plume::RenderFormat::BC1_UNORM:
    kind = ufc3_bc::Kind::kBC1;
    return true;
  case plume::RenderFormat::BC2_UNORM:
    kind = ufc3_bc::Kind::kBC2;
    return true;
  case plume::RenderFormat::BC3_UNORM:
    kind = ufc3_bc::Kind::kBC3;
    return true;
  default:
    return false;
  }
}

// Every builder lands here. An unaligned BC texture the device can't take is decoded to RGBA8 at the
// same size and levels, so sampling (and UVs) stay as they were.
GuestTexture *BuildBCMirrorCore(const BCMirrorDesc &d,
                                const BCSubresourceUpload *uploads,
                                u32 upload_count) {
  ufc3_bc::Kind kind;
  if (!NeedsRgbaFallback(d, kind))
    return BuildMirrorOnDevice(d, uploads, upload_count);

  static std::atomic<bool> logged{false};
  if (!logged.exchange(true, std::memory_order_relaxed))
    BD_INFO("[nr-whiteui] BC texture {}x{} (format {}) isn't 4-aligned and this device can't "
            "create it: decoding unaligned DXT textures to RGBA8 on the CPU from now on",
            d.width, d.height, u32(d.format));

  BCMirrorDesc rd = d;
  rd.format = plume::RenderFormat::R8G8B8A8_UNORM;
  const u32 bb = ufc3_bc::BlockBytes(kind);
  std::vector<std::vector<u8>> bufs(upload_count);
  std::vector<BCSubresourceUpload> rups(uploads, uploads + upload_count);
  for (u32 i = 0; i < upload_count; ++i) {
    const BCSubresourceUpload &u = uploads[i];
    const u32 src_row = (u.row_width_texels / 4u) * bb;
    const u32 src_slice = src_row * ((u.height + 3u) / 4u);
    const u32 dst_row = (u.width * 4u + 255u) & ~255u;
    const size_t dst_slice = size_t(dst_row) * u.height;
    const u32 slices = u.fp_depth ? u.fp_depth : 1u;
    bufs[i].assign(dst_slice * slices, 0u);
    const auto *src = static_cast<const u8 *>(u.data);
    for (u32 z = 0; z < slices; ++z) {
      const size_t so = size_t(z) * src_slice;
      if (so >= u.size)
        break;
      ufc3_bc::DecodeLevel(kind, src + so, u.size - so, src_row, u.width, u.height,
                           bufs[i].data() + size_t(z) * dst_slice, dst_row);
    }
    rups[i].data = bufs[i].data();
    rups[i].size = bufs[i].size();
    rups[i].row_width_texels = dst_row / 4u;
  }
  return BuildMirrorOnDevice(rd, rups.data(), upload_count);
}

} // namespace

void SetUnalignedBlockTexturesSupported(bool supported) {
  g_unaligned_bc_ok.store(supported, std::memory_order_relaxed);
}

void SetMirrorReuseTarget(GuestTexture *texture) { t_reuse = texture; }

GuestTexture *BuildBCMirrorTexture(u32 width, u32 height, u32 format,
                                          const void *block_data,
                                          size_t block_data_size,
                                          u32 staging_row_bytes,
                                          u32 row_width_texels) {
  plume::RenderFormat fmt;
  if (!BCFormatFromGuestByte(format, fmt)) {
    BD_WARN("BuildBCMirrorTexture: unsupported BC format 0x{:X}", format);
    return nullptr;
  }
  BCMirrorDesc d{};
  d.resource_type = ResourceType::Texture;
  d.tex_dim = plume::RenderTextureDimension::TEXTURE_2D;
  d.view_dim = plume::RenderTextureViewDimension::TEXTURE_2D;
  d.format = fmt;
  d.width = width;
  d.height = height;
  d.depth = 0;
  d.mip_levels = 1;
  d.array_size = 1;
  d.flags = plume::RenderTextureFlag::NONE;
  d.caller_name = "BuildBCMirrorTexture";
  BCSubresourceUpload up{};
  up.data = block_data;
  up.size = block_data_size;
  up.width = width;
  up.height = height;
  up.fp_depth = 1;
  up.row_width_texels = row_width_texels;
  up.subresource = 0;
  up.array_index = 0;
  (void)staging_row_bytes;
  return BuildBCMirrorCore(d, &up, 1);
}

GuestTexture *BuildBCMirrorTexture2DMips(u32 width, u32 height,
                                                u32 format,
                                                const BCMipLevel *levels,
                                                u32 level_count) {
  if (!levels || level_count == 0)
    return nullptr;
  plume::RenderFormat fmt;
  if (!BCFormatFromGuestByte(format, fmt)) {
    BD_WARN("BuildBCMirrorTexture2DMips: unsupported format 0x{:X}", format);
    return nullptr;
  }
  BCMirrorDesc d{};
  d.resource_type = ResourceType::Texture;
  d.tex_dim = plume::RenderTextureDimension::TEXTURE_2D;
  d.view_dim = plume::RenderTextureViewDimension::TEXTURE_2D;
  d.format = fmt;
  d.width = width;
  d.height = height;
  d.depth = 0;
  d.mip_levels = level_count;
  d.array_size = 1;
  d.flags = plume::RenderTextureFlag::NONE;
  d.caller_name = "BuildBCMirrorTexture2DMips";
  std::vector<BCSubresourceUpload> ups;
  ups.reserve(level_count);
  for (u32 i = 0; i < level_count; ++i) {
    const auto& level = levels[i];
    if (!level.data || !level.size) return nullptr;
    BCSubresourceUpload part{level.data, level.size, level.width, level.height,
                             1, level.row_width_texels, i, 0};
    if (level.size <= upload::chunk) {
      ups.push_back(part);
      continue;
    }
    // Phase 4's RGBA bands exceed a single normal chunk. Split the source,
    // never the physical texture. Do not enter the unaligned BC decoder here.
    const bool rgba = fmt == plume::RenderFormat::R8G8B8A8_UNORM;
    const bool bc1 = fmt == plume::RenderFormat::BC1_UNORM;
    if (!rgba && !bc1 && fmt != plume::RenderFormat::BC2_UNORM &&
        fmt != plume::RenderFormat::BC3_UNORM) return nullptr;
    if (level.row_width_texels < level.width ||
        (!rgba && ((level.width | level.height | level.row_width_texels) & 3))) return nullptr;
    const u64 pitch = u64(level.row_width_texels) * (bc1 ? 2 : 4);
    if (!upload::Bands(level.height, rgba ? 1 : 4, pitch, level.size,
        [&](u32 y, u32 rows, u64 offset, u64 bytes) {
          part.dst_y = y;
          part.data = static_cast<const u8*>(level.data) + offset;
          part.height = rows;
          part.size = bytes;
          ups.push_back(part);
        })) return nullptr;
  }
  return BuildBCMirrorCore(d, ups.data(), u32(ups.size()));
}

GuestTexture *BuildBCMirrorTextureCube(u32 width, u32 height, u32 format,
                                              const u8 *faces[6],
                                              size_t face_byte_size,
                                              u32 staging_row_bytes,
                                              u32 row_width_texels) {
  plume::RenderFormat fmt;
  if (!BCFormatFromGuestByte(format, fmt)) {
    BD_WARN("BuildBCMirrorTextureCube: unsupported BC format 0x{:X}", format);
    return nullptr;
  }
  BCMirrorDesc d{};
  d.resource_type = ResourceType::Texture;
  d.tex_dim = plume::RenderTextureDimension::TEXTURE_2D;
  d.view_dim = plume::RenderTextureViewDimension::TEXTURE_CUBE;
  d.format = fmt;
  d.width = width;
  d.height = height;
  d.depth = 0;
  d.mip_levels = 1;
  d.array_size = 6;
  d.flags = plume::RenderTextureFlag::CUBE;
  d.caller_name = "BuildBCMirrorTextureCube";
  BCSubresourceUpload ups[6];
  for (int face = 0; face < 6; ++face) {
    ups[face].data = faces[face];
    ups[face].size = face_byte_size;
    ups[face].width = width;
    ups[face].height = height;
    ups[face].fp_depth = 1;
    ups[face].row_width_texels = row_width_texels;
    ups[face].subresource = 0;
    ups[face].array_index = static_cast<u32>(face);
  }
  (void)staging_row_bytes;
  return BuildBCMirrorCore(d, ups, 6);
}

GuestTexture *BuildBCMirrorTextureVolume(
    u32 width, u32 height, u32 depth, u32 format, const void *slice_data,
    size_t slice_data_size, u32 staging_row_bytes, u32 row_width_texels) {
  plume::RenderFormat fmt;
  if (!BCFormatFromGuestByte(format, fmt)) {
    BD_WARN("BuildBCMirrorTextureVolume: unsupported BC format 0x{:X}", format);
    return nullptr;
  }
  BCMirrorDesc d{};
  d.resource_type = ResourceType::VolumeTexture;
  d.tex_dim = plume::RenderTextureDimension::TEXTURE_3D;
  d.view_dim = plume::RenderTextureViewDimension::TEXTURE_3D;
  d.format = fmt;
  d.width = width;
  d.height = height;
  d.depth = depth;
  d.mip_levels = 1;
  d.array_size = 1;
  d.flags = plume::RenderTextureFlag::NONE;
  d.caller_name = "BuildBCMirrorTextureVolume";
  BCSubresourceUpload up{};
  up.data = slice_data;
  up.size = slice_data_size;
  up.width = width;
  up.height = height;
  up.fp_depth = depth;
  up.row_width_texels = row_width_texels;
  up.subresource = 0;
  up.array_index = 0;
  (void)staging_row_bytes;
  return BuildBCMirrorCore(d, &up, 1);
}

void UploadTextureFromMapped(GuestTexture *tex) {
  BD_CPU_ZONE("UploadTextureFromMapped");
  if (!tex || !tex->texture || !tex->mappedMemory)
    return;
  auto &s = state();
  std::lock_guard lock(s.mutex);
  if (!s.ready)
    return;
  BeginCommandList(s);
  if (!s.command_list_open)
    return;

  // Full-subresource CPU upload replaces any deferred resolve into this
  // texture, so drop the link and a later materialization cannot clobber it.
  DetachSourceSurfaceLocked(s, tex);

  const u32 pitch = ComputeTexturePitch(tex);
  const u32 texel = plume::RenderFormatSize(tex->format);
  if (!pitch || !texel)
    return;
  const u32 slice_pitch = pitch * tex->height;

  // No byte swap: X360 texture texels are not dword-swapped, so this is a
  // plain copy. Per-format channel order is not yet handled.
  ConstantAllocation up =
      UploadGuestBytes(tex->mappedMemory, slice_pitch, 0x200);
  if (!up.memory)
    return;

  plume::RenderTextureBarrier pre(tex->texture,
                                  plume::RenderTextureLayout::COPY_DEST);
  s.command_list->barriers(plume::RenderBarrierStage::COPY, &pre, 1);
  tex->layout = plume::RenderTextureLayout::COPY_DEST;

  // rowWidth is in texels: pitch (bytes) / per-texel size.
  s.command_list->copyTextureRegion(
      plume::RenderTextureCopyLocation::Subresource(tex->texture, 0),
      plume::RenderTextureCopyLocation::PlacedFootprint(
          up.ref.ref, tex->format, tex->width, tex->height, 1, pitch / texel,
          up.ref.offset));

  plume::RenderTextureBarrier post(tex->texture,
                                   plume::RenderTextureLayout::SHADER_READ);
  s.command_list->barriers(plume::RenderBarrierStage::GRAPHICS, &post, 1);
  tex->layout = plume::RenderTextureLayout::SHADER_READ;
}

} // namespace bd::gpu
