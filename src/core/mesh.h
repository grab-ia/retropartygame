#ifndef DCG_MESH_H
#define DCG_MESH_H

#include "core/types.h"

typedef struct r3d_vertex_t {
    float       x, y, z;
    float       nx, ny, nz;
    float       u, v;
    r3d_color_t color;
} r3d_vertex_t;

typedef struct r3d_mesh_t {
    r3d_vertex_t *vertices;
    uint16_t     *indices;
    uint16_t      vertex_count;
    uint16_t      index_count;
} r3d_mesh_t;

r3d_mesh_t mesh_create_cube(void);
r3d_mesh_t mesh_create_cylinder(int segments);
r3d_mesh_t mesh_create_sphere(int slices, int stacks);
r3d_mesh_t mesh_create_cone(int segments);
r3d_mesh_t mesh_create_disc(int segments);
r3d_mesh_t mesh_create_ring(int segments, float inner_r, float outer_r);
r3d_mesh_t mesh_create_star(void);
r3d_mesh_t mesh_create_ship(void);
r3d_mesh_t mesh_create_trophy(void);
r3d_mesh_t mesh_create_pawn_body(void);
r3d_mesh_t mesh_create_pawn_head(void);
r3d_mesh_t mesh_create_pawn_visor(void);
r3d_mesh_t mesh_create_pawn_limb(void);
r3d_mesh_t mesh_create_skyring(int segments);
r3d_mesh_t mesh_create_pylon(void);
r3d_mesh_t mesh_create_crystal(void);
void       mesh_destroy(r3d_mesh_t *mesh);

#endif /* DCG_MESH_H */
