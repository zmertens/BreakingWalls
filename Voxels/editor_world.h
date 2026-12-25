#ifndef EDITOR_WORLD_H
#define EDITOR_WORLD_H

#include "game_environment.h"
#include "world.h"
#include "craft_map.h"
#include "maze_motion.h"

#include <box3d/box3d.h>

#include <array>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <cstdint>
#include <vector>

namespace mazes
{
    class configurator;
}

class editor_world final : public world
{
    friend class player;

public:
    editor_world(const world_builder &b);
    ~editor_world() override;

    void init() noexcept override;
    void handle_event(const SDL_Event &event) noexcept override;
    void update(float delta_time, mazes::randomizer &rng) noexcept override;
    void draw() const noexcept override;
    command_queue &get_command_queue() noexcept;
    void update_physics(float delta_time) noexcept;
    // Nearest-to-player impact point (world space) since the last call, for positional sound effects.
    [[nodiscard]] std::optional<std::array<float, 3>> take_pending_impact() noexcept
    {
        return std::exchange(m_physics_pending_impact, std::nullopt);
    }
    void draw_physics_controls() const noexcept;
    void draw_ticker(float x, float y, float width) const noexcept;
    [[nodiscard]] bool physics_enabled() const noexcept { return B3_IS_NON_NULL(m_physics_world); }
    [[nodiscard]] int rendered_terrain_faces() const noexcept { return m_rendered_terrain_faces; }

private:
    void render_signs(std::uint32_t sign) const noexcept;
    void render_sign(std::uint32_t sign) const noexcept;
    void render_sky(std::uint32_t buffer, std::uint32_t sky_tex) const noexcept;
    void render_wireframe() const noexcept;
    void render_crosshairs() const noexcept;
    void render_item(std::uint32_t texture) const noexcept;
    void render_player(std::uint32_t texture) const noexcept;
    void render_held_stick(std::uint32_t texture) const noexcept;
    void render_physics() const noexcept;
    std::pair<int, int> begin_sky_pass(const sdl_gl_helper::attrib *a, float matrix[16]) const noexcept;
    std::pair<int, int> begin_item_pass(const sdl_gl_helper::attrib *a, float matrix[16]) const noexcept;
    std::pair<int, int> begin_2d_pass(const sdl_gl_helper::attrib *a, float matrix[16]) const noexcept;

    command_queue world_commands;
    game_environment environment;

    std::uint32_t world_sky_gl_buffer{};

    sdl_gl_helper::attrib s_line_attrib{};
    sdl_gl_helper::attrib s_text_attrib{};
    sdl_gl_helper::attrib s_sky_attrib{};

    int block_emission{-1};
    int block_light_attenuation{-1};
    int block_taper{-1};
    int block_center{-1};

    mutable int m_rendered_terrain_faces{};
    // Full-screen effect triggered by gameplay events; progress runs 0 -> 1 over its duration.
    ShaderEffect m_fx_effect{ShaderEffect::WAVE};
    float m_fx_remaining{0.0f};
    float m_fx_duration{1.0f};
    void trigger_effect(ShaderEffect effect, float seconds) noexcept;
    std::array<float, 3> m_last_trail_position{};
    std::uint64_t m_swing_start_ms{0};
    bool m_swinging{false};

    struct physics_object
    {
        b3BodyId body{b3_nullBodyId};
        bool sphere{false};
        int block_type{};
        std::array<float, 3> color{};
        maze_motion motion{};
    };

    // Spring-damper "soft body" that trails the player so the third-person model wobbles, leans and squashes.
    struct player_body
    {
        float ox{}, oy{}, oz{};
        float vx{}, vy{}, vz{};
        float yaw_offset{}, yaw_velocity{};
        float squash{}, squash_velocity{};
        float last_x{}, last_y{}, last_z{}, last_av_y{};
        bool last_grounded{true};
        bool initialized{false};
    } m_player_body;
    void update_player_body(float dt_seconds) noexcept;

    static constexpr std::size_t MAX_PHYSICS_OBJECTS = 4096;
    static constexpr std::size_t MAX_PHYSICS_SPHERES = 64;
    static constexpr float PHYSICS_STEP = MAZE_PHYSICS_STEP;
    b3WorldId m_physics_world{b3_nullWorldId};
    // Kinematic capsule that mirrors the player while they are inside the physics slice.
    b3BodyId m_physics_player{b3_nullBodyId};
    struct physics_terrain_chunk
    {
        craft_map blocks;
        b3BodyId body{b3_nullBodyId};
        int p{}, q{};
    };
    mutable std::unordered_map<std::uint64_t, physics_terrain_chunk> m_physics_terrain;
    mutable std::unordered_set<std::uint64_t> m_dirty_physics_terrain;
    std::vector<physics_object> m_physics_objects;
    std::uint64_t m_physics_impact_count{};
    std::optional<std::array<float, 3>> m_physics_pending_impact;
    float m_physics_pending_impact_distance_sq{};
    std::array<std::uint32_t, 6> m_physics_cube_buffers{};
    std::array<std::uint32_t, 6> m_physics_sphere_buffers{};
    int m_physics_sphere_vertices{};
    float m_physics_accumulator{};
    std::uint64_t m_physics_step_counter{};
    std::uint64_t m_physics_step_ticks{};
    float m_physics_origin_x{};
    float m_physics_origin_z{};
    float m_physics_right_x{1.0f};
    float m_physics_right_z{};
    float m_physics_yaw{};
    float m_bump_cooldown{};
    mutable bool m_physics_paused{false};
    mutable bool m_physics_reset_requested{false};
    mutable bool m_add_physics_block_requested{false};
    mutable bool m_add_physics_sphere_requested{false};
    mutable bool m_physics_jolt_requested{false};
    std::uint32_t m_physics_jolt_seed{1};

    void jolt_physics_blocks() noexcept;
    // Plane coordinates of a world point: along the slice, and distance from it.
    [[nodiscard]] std::pair<float, float> physics_plane_coords(float x, float z) const noexcept;
    void sync_physics_player() noexcept;
    void support_player_on_physics() noexcept;

    void reset_physics() noexcept;
    void on_block_changed(int x, int y, int z, int w) const noexcept override;
    void rebuild_physics_terrain(int p, int q) noexcept;
    void steer_physics_objects(float step) noexcept;
    void destroy_physics() noexcept;
    void bump_player_with_spheres(float dt) noexcept;
    // Spawn point for the n-th body: its target distance is a low-discrepancy fraction of the maze's longest
    // distance, and the position is interpolated along the solution path between the two bracketing cells.
    [[nodiscard]] std::array<float, 3> distance_spawn(std::size_t n) const noexcept;
    void add_physics_object(bool sphere) noexcept;
};

#endif // EDITOR_WORLD_H
