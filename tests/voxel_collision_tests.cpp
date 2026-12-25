#include "craft_map.h"
#include "item.h"
#include "voxel_collision.h"

#include <box3d/box3d.h>

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace
{
    void require(const bool condition, const char *message)
    {
        if (!condition)
            throw std::runtime_error(message);
    }

    void verify_boxes(const craft_map &map)
    {
        const auto boxes = make_voxel_collision_boxes(map, 0, 0, 4, 4);
        for (int y = 0; y < 5; ++y)
            for (int z = 0; z < 4; ++z)
                for (int x = 0; x < 4; ++x)
                {
                    int count = 0;
                    for (const auto &box : boxes)
                        if (x >= box.x0 && x < box.x1 && y >= box.y0 && y < box.y1 &&
                            z >= box.z0 && z < box.z1)
                            ++count;
                    const int value = map.get(x, y, z);
                    require(count == (value > 0 && item::is_obstacle(value) ? 1 : 0),
                            "collision boxes must cover exactly the solid voxels once");
                }
    }

    float cast_down(const craft_map &map)
    {
        auto world_def = b3DefaultWorldDef();
        const auto world = b3CreateWorld(&world_def);
        auto body_def = b3DefaultBodyDef();
        const auto body = b3CreateBody(world, &body_def);
        auto shape_def = b3DefaultShapeDef();
        for (const auto &box : make_voxel_collision_boxes(map, 0, 0, 4, 4))
        {
            const auto hull = b3MakeOffsetBoxHull(static_cast<float>(box.x1 - box.x0) * 0.5f,
                                                   static_cast<float>(box.y1 - box.y0) * 0.5f,
                                                   static_cast<float>(box.z1 - box.z0) * 0.5f,
                                                   {static_cast<float>(box.x0 + box.x1 - 1) * 0.5f,
                                                    static_cast<float>(box.y0 + box.y1 - 1) * 0.5f,
                                                    static_cast<float>(box.z0 + box.z1 - 1) * 0.5f});
            b3CreateHullShape(body, &shape_def, &hull.base);
        }
        const auto hit = b3World_CastRayClosest(world, {0.0f, 6.0f, 0.0f}, {0.0f, -8.0f, 0.0f},
                                                b3DefaultQueryFilter());
        const float result = hit.hit ? static_cast<float>(hit.point.y) : -100.0f;
        b3DestroyWorld(world);
        return result;
    }

    void test_collision_boxes()
    {
        craft_map map;
        map.init(-1, 0, -1, 15);
        const int stone = static_cast<int>(item::BlockType::STONE);
        for (int z = 0; z < 4; ++z)
            for (int x = 0; x < 4; ++x)
                map.set(x, 0, z, stone);
        map.set(0, 1, 0, stone);
        map.set(0, 2, 0, stone);
        map.set(2, 3, 2, stone);
        map.set(3, 1, 3, static_cast<int>(item::BlockType::CLOUD));
        map.set(-1, 1, 0, -stone);
        verify_boxes(map);
        require(std::abs(cast_down(map) - 2.5f) < 0.01f, "collider should use actual voxel height");
        map.set(0, 2, 0, 0);
        verify_boxes(map);
        require(std::abs(cast_down(map) - 1.5f) < 0.01f, "rebuilt collider should reflect removed voxels");
        map.set(0, 3, 0, stone);
        verify_boxes(map);
        require(std::abs(cast_down(map) - 3.5f) < 0.01f, "rebuilt collider should reflect added voxels");
    }

    void test_multi_chunk_terrain()
    {
        auto world_def = b3DefaultWorldDef();
        const auto world = b3CreateWorld(&world_def);
        auto body_def = b3DefaultBodyDef();
        auto shape_def = b3DefaultShapeDef();
        for (int q = 0; q < 4; ++q)
            for (int p = 0; p < 4; ++p)
            {
                craft_map map;
                map.init(p * 32, 0, q * 32, 0x7fff);
                for (int z = q * 32; z < (q + 1) * 32; ++z)
                    for (int x = p * 32; x < (p + 1) * 32; ++x)
                    {
                        const int height = 12 + (x / 4 + z / 5) % 8;
                        for (int y = 0; y < height; ++y)
                            map.set(x, y, z, static_cast<int>(item::BlockType::STONE));
                    }
                const auto body = b3CreateBody(world, &body_def);
                for (const auto &box : make_voxel_collision_boxes(map, p * 32, q * 32, 32, 32))
                {
                    const auto hull = b3MakeOffsetBoxHull(static_cast<float>(box.x1 - box.x0) * 0.5f,
                                                           static_cast<float>(box.y1 - box.y0) * 0.5f,
                                                           static_cast<float>(box.z1 - box.z0) * 0.5f,
                                                           {static_cast<float>(box.x0 + box.x1 - 1) * 0.5f,
                                                            static_cast<float>(box.y0 + box.y1 - 1) * 0.5f,
                                                            static_cast<float>(box.z0 + box.z1 - 1) * 0.5f});
                    b3CreateHullShape(body, &shape_def, &hull.base);
                }
            }
        auto dynamic_def = b3DefaultBodyDef();
        dynamic_def.type = b3_dynamicBody;
        dynamic_def.position = {64.0f, 30.0f, 64.0f};
        const auto moving = b3CreateBody(world, &dynamic_def);
        const b3Sphere sphere{{0.0f, 0.0f, 0.0f}, 0.4f};
        b3CreateSphereShape(moving, &shape_def, &sphere);
        for (int i = 0; i < 180; ++i)
            b3World_Step(world, 1.0f / 60.0f, 2);
        const float y = b3Body_GetPosition(moving).y;
        b3DestroyWorld(world);
        require(std::isfinite(y) && y > 10.0f, "multi-chunk terrain should support dynamic bodies");
    }
}

int main()
{
    try
    {
        test_collision_boxes();
        test_multi_chunk_terrain();
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
