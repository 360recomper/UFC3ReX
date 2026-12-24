#pragma once
#include <algorithm>
#include <cstdint>

namespace bd::gpu::upload {
constexpr std::uint32_t chunk = 16u << 20;

// Divide large 2D footprints on whole rows (or whole BC block rows).
// Each band gets its own 512-aligned ring allocation. The final partial
// block row is valid only at the bottom edge of the source footprint.
template<class Emit>
bool Bands(std::uint32_t height, std::uint32_t rowHeight, std::uint64_t pitch,
           std::uint64_t size, Emit emit) {
  if (!height || (rowHeight != 1 && rowHeight != 4) ||
      !pitch || pitch % 256 || pitch > chunk) return false;
  const std::uint64_t rows = (std::uint64_t(height) + rowHeight - 1) / rowHeight;
  if (rows * pitch != size) return false;
  const auto count = chunk / pitch;
  for (std::uint64_t i = 0; i < rows; i += count) {
    auto n = std::min(count, rows - i);
    auto y = std::uint32_t(i * rowHeight);
    emit(y, std::min(height - y, std::uint32_t(n * rowHeight)), i * pitch, n * pitch);
  }
  return true;
}
} // namespace bd::gpu::upload
