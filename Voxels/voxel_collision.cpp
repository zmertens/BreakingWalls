#include "voxel_collision.h"

#include "craft_map.h"
#include "item.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

std::vector<voxel_collision_box> make_voxel_collision_boxes(const craft_map &map, const int min_x, const int min_z,
                                                             const int width, const int depth)
{
    if (width <= 0 || depth <= 0)
        return {};
    int max_y = -1;
    for (const auto &[x, y, z, w] : map)
    {
        if (x >= min_x && x < min_x + width && z >= min_z && z < min_z + depth &&
            y >= 0 && y < 256 && w > 0 && item::is_obstacle(w))
            max_y = std::max(max_y, y);
    }
    if (max_y < 0)
        return {};

    const auto size_x = static_cast<std::size_t>(width);
    const auto size_z = static_cast<std::size_t>(depth);
    std::vector<std::uint8_t> occupied(size_x * size_z * static_cast<std::size_t>(max_y + 1), 0);
    const auto index = [size_x, size_z](const int x, const int y, const int z)
    {
        return (static_cast<std::size_t>(y) * size_z + static_cast<std::size_t>(z)) * size_x +
               static_cast<std::size_t>(x);
    };
    for (const auto &[x, y, z, w] : map)
    {
        if (x >= min_x && x < min_x + width && z >= min_z && z < min_z + depth &&
            y >= 0 && y <= max_y && w > 0 && item::is_obstacle(w))
            occupied[index(x - min_x, y, z - min_z)] = 1;
    }

    std::vector<voxel_collision_box> boxes;
    for (int y = 0; y <= max_y; ++y)
        for (int z = 0; z < depth; ++z)
            for (int x = 0; x < width; ++x)
            {
                if (!occupied[index(x, y, z)])
                    continue;
                int x1 = x + 1;
                while (x1 < width && occupied[index(x1, y, z)])
                    ++x1;
                int z1 = z + 1;
                while (z1 < depth)
                {
                    bool filled = true;
                    for (int xx = x; xx < x1; ++xx)
                        filled = filled && occupied[index(xx, y, z1)] != 0;
                    if (!filled)
                        break;
                    ++z1;
                }
                int y1 = y + 1;
                while (y1 <= max_y)
                {
                    bool filled = true;
                    for (int zz = z; zz < z1 && filled; ++zz)
                        for (int xx = x; xx < x1; ++xx)
                            filled = filled && occupied[index(xx, y1, zz)] != 0;
                    if (!filled)
                        break;
                    ++y1;
                }
                for (int yy = y; yy < y1; ++yy)
                    for (int zz = z; zz < z1; ++zz)
                        for (int xx = x; xx < x1; ++xx)
                            occupied[index(xx, yy, zz)] = 0;
                boxes.push_back({min_x + x, y, min_z + z, min_x + x1, y1, min_z + z1});
            }
    return boxes;
}
