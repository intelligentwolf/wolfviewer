#ifndef LL_LLPARCELOVERLAYGRID_H
#define LL_LLPARCELOVERLAYGRID_H

#include <algorithm>
#include <cstdint>

// Source: LLViewerParcelOverlay allocates an RGBA LLImageGL texture from the parcel grid;
// LLImageGL::setSize requires power-of-two dimensions <= MAX_IMAGE_SIZE. Keep POT grids
// <= maximum_image_edge exact, and round non-POT varregion grids down to the largest POT.
inline int parcelOverlayTextureEdge(int grid_edge, int maximum_image_edge)
{
    const int limit = std::min(grid_edge, maximum_image_edge);
    if (limit <= 0)
    {
        return 0;
    }
    int edge = 1;
    while (edge <= limit / 2)
    {
        edge <<= 1;
    }
    return edge;
}

// Source: LLDrawPoolTerrain::renderOwnership uses normalized region texture coordinates.
// Sampling each texel centre keeps the colour image aligned with that full region,
// while LLViewerParcelOverlay::ownership retains the original full-resolution grid.
inline int parcelOverlaySourceCell(int pixel, int grid_edge, int texture_edge)
{
    return static_cast<int>((2 * std::int64_t(pixel) + 1) * grid_edge / (2 * std::int64_t(texture_edge)));
}

// Source: LLViewerParcelMgr::processParcelOverlay accepts exactly 1024 payload bytes.
constexpr int PARCEL_OVERLAY_PAYLOAD_BYTES = 1024;
inline bool parcelOverlayChunkFits(int chunk, int grid_edge)
{
    return chunk >= 0 && (std::int64_t(chunk) + 1) * PARCEL_OVERLAY_PAYLOAD_BYTES
        <= std::int64_t(grid_edge) * grid_edge;
}

#endif
