#ifndef VOXEL_COLLISION_H
#define VOXEL_COLLISION_H

#include <vector>

class craft_map;

struct voxel_collision_box
{
    int x0, y0, z0;
    int x1, y1, z1;
};

/// Disjoint solid voxel boxes, with inclusive minima and exclusive maxima.
[[nodiscard]] std::vector<voxel_collision_box> make_voxel_collision_boxes(
    const craft_map &map, int min_x, int min_z, int width, int depth);

#endif
