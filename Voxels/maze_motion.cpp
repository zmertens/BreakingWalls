#include "maze_motion.h"

#include "heightmap.h"

#include <algorithm>
#include <cmath>

int maze_physics_steps(const float dt, float &accumulator) noexcept
{
    if (!std::isfinite(dt) || dt <= 0.0f)
        return 0;
    constexpr int max_steps = 8;
    accumulator = std::min(accumulator + dt, MAZE_PHYSICS_STEP * max_steps);
    int steps = 0;
    while (accumulator >= MAZE_PHYSICS_STEP && steps < max_steps)
    {
        accumulator -= MAZE_PHYSICS_STEP;
        ++steps;
    }
    return steps;
}

float initial_maze_distance(const std::size_t index, const int max_distance) noexcept
{
    constexpr float golden = 0.6180339887f;
    return std::fmod(0.5f + static_cast<float>(index) * golden, 1.0f) * static_cast<float>(max_distance);
}

std::array<float, 2> advance_maze_motion(const heightmap &map, maze_motion &motion,
                                         const float x, const float z, const float dt) noexcept
{
    if (map.maze.empty() || map.maze.max_distance <= 0 || !std::isfinite(dt) || dt <= 0.0f)
        return {x, z};
    const float end = static_cast<float>(map.maze.max_distance);
    motion.distance = std::clamp(motion.distance, 0.0f, end);
    const auto raster = map.maze.path_position(motion.distance);
    auto target = map.maze_to_columns(raster[0], raster[1]);
    const float dx = target[0] - x, dz = target[1] - z;
    constexpr float max_lag = 0.75f;
    if (dx * dx + dz * dz > max_lag * max_lag)
        return target;

    if (motion.distance <= 0.0f)
        motion.direction = 1;
    else if (motion.distance >= end)
        motion.direction = -1;
    const float next = motion.direction > 0
        ? std::min(end, std::floor(motion.distance + 0.0001f) + 1.0f)
        : std::max(0.0f, std::ceil(motion.distance - 0.0001f) - 1.0f);
    const auto next_raster = map.maze.path_position(next);
    const auto next_target = map.maze_to_columns(next_raster[0], next_raster[1]);
    const float segment = std::hypot(next_target[0] - target[0], next_target[1] - target[1]);
    const float remaining = std::abs(next - motion.distance);
    if (segment > 0.0f)
    {
        constexpr float speed = 2.0f;
        const float amount = std::min(remaining, speed * dt * remaining / segment);
        motion.distance += static_cast<float>(motion.direction) * amount;
        const auto next_position = map.maze.path_position(motion.distance);
        target = map.maze_to_columns(next_position[0], next_position[1]);
    }
    return target;
}

std::array<float, 2> maze_steering_acceleration(const heightmap &map, maze_motion &motion,
                                                 const float x, const float z, const float vx, const float vz,
                                                 const float dt) noexcept
{
    const auto target = advance_maze_motion(map, motion, x, z, dt);
    const float dx = target[0] - x, dz = target[1] - z;
    const float distance = std::hypot(dx, dz);
    const float speed = std::min(distance * 4.0f, 2.0f);
    const float desired_x = distance > 0.0001f ? dx / distance * speed : 0.0f;
    const float desired_z = distance > 0.0001f ? dz / distance * speed : 0.0f;
    float ax = (desired_x - vx) * 4.0f, az = (desired_z - vz) * 4.0f;
    const float magnitude = std::hypot(ax, az);
    if (magnitude > 12.0f)
    {
        ax *= 12.0f / magnitude;
        az *= 12.0f / magnitude;
    }
    return {ax, az};
}

std::array<float, 2> dynamic_player_push(float normal_x, float normal_z, const bool player_is_a,
                                         const float approach_speed, const float player_vx, const float player_vz) noexcept
{
    if (player_is_a)
    {
        normal_x = -normal_x;
        normal_z = -normal_z;
    }
    const float length = std::hypot(normal_x, normal_z);
    if (length <= 0.001f)
        return {0.0f, 0.0f};
    const float player_approach = std::max(0.0f, -(player_vx * normal_x + player_vz * normal_z) / length);
    const float incoming = std::max(0.0f, approach_speed - player_approach);
    if (incoming <= 0.2f)
        return {0.0f, 0.0f};
    const float push = std::min(incoming, 4.0f) / length;
    return {normal_x * push, normal_z * push};
}
