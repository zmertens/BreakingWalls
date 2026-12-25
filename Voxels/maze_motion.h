#ifndef MAZE_MOTION_H
#define MAZE_MOTION_H

#include <array>
#include <cstddef>

struct heightmap;

inline constexpr float MAZE_PHYSICS_STEP = 1.0f / 60.0f;

struct maze_motion
{
    float distance{};
    int direction{1};
};

[[nodiscard]] float initial_maze_distance(std::size_t index, int max_distance) noexcept;
[[nodiscard]] int maze_physics_steps(float dt, float &accumulator) noexcept;
[[nodiscard]] std::array<float, 2> advance_maze_motion(const heightmap &map, maze_motion &motion,
                                                      float x, float z, float dt) noexcept;
[[nodiscard]] std::array<float, 2> maze_steering_acceleration(const heightmap &map, maze_motion &motion,
                                                           float x, float z, float vx, float vz, float dt) noexcept;
[[nodiscard]] std::array<float, 2> dynamic_player_push(float normal_x, float normal_z, bool player_is_a,
                                                       float approach_speed, float player_vx, float player_vz) noexcept;

#endif
