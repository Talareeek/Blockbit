#ifndef CHUNK_MESH_HPP
#define CHUNK_MESH_HPP

#include "Platform.hpp"

struct ChunkMesh
{
    bb::VertexArray vertices{bb::PrimitiveType::Triangles};

    bb::VertexArray background_vertices{bb::PrimitiveType::Triangles};

    // Overlay mesh for the lighting pass. Same per-block footprint as
    // `vertices` (one quad per non-air block, water quads trimmed to the
    // fluid surface) so the multiply pass darkens only the painted blocks,
    // not the sky showing through air cells.
    bb::VertexArray lightmap_vertices{bb::PrimitiveType::Triangles};

    // Covers every cell that is NOT sky-exposed (opaque blocks and any
    // lets_light tile with a blocker above in the same column). Drawn
    // opaque in world space between the screen-space sky/stars and the
    // chunk mesh, so the sky only shows through the "hole" above the
    // terrain. Vertex colors are overwritten per frame with the current
    // sky bottom color.
    bb::VertexArray sky_occluder_vertices{bb::PrimitiveType::Triangles};

    bool built{false};
};

#endif // CHUNK_MESH_HPP