#include <cmath>
#include <algorithm>
#include <span>
#include "editor_world.h"

#include <MazeBuilder/randomizer.h>
#include <MazeBuilder/runtime_app.h>

#include "db_manager.h"
#include "geometries.h"
#include "item.h"
#include "matrix.h"
#include "particle_system.h"
#include "texture.h"
#include "resource_identifiers.h"
#include "resource_manager.h"
#include "sdl_gl_helper.h"
#include "shader.h"
#include "voxel_collision.h"

#if defined(__EMSCRIPTEN__)
#include <GLES3/gl3.h>
#else
#include <glad/gl.h>
#endif

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <ranges>
#include <stdexcept>

namespace
{
    constexpr float FORCE_DUE_TO_GRAVITY = -9.8f;
    // The player's position is the eye; the voxel collider puts the feet this far below it.
    constexpr float PLAYER_FEET_OFFSET = 1.25f;
    constexpr float PLAYER_RADIUS = 0.4f;
    // Half the maze corridor width is 0.5, so bodies stay a little smaller than that.
    constexpr float PHYSICS_BODY_SIZE = 0.4f;
    constexpr std::uint64_t PLAYER_CATEGORY = 0x2;
}

static std::string gl_error_checker(const char *file, const int line) noexcept
{
    GLenum error_code;
    std::string error_str;
    while ((error_code = glGetError()) != GL_NO_ERROR)
    {
        switch (error_code)
        {
        case GL_INVALID_ENUM:
            error_str += "INVALID_ENUM";
            break;
        case GL_INVALID_VALUE:
            error_str += "INVALID_VALUE";
            break;
        case GL_INVALID_OPERATION:
            error_str += "INVALID_OPERATION";
            break;
        case GL_OUT_OF_MEMORY:
            error_str += "OUT_OF_MEMORY";
            break;
        case GL_INVALID_FRAMEBUFFER_OPERATION:
            error_str += "INVALID_FRAMEBUFFER_OPERATION";
            break;
        default:
            break;
        }
        SDL_LogError(SDL_LOG_CATEGORY_ERROR,
                     "OpenGL ERROR: %s\n\t\tFILE: %s, LINE: %d\n", error_str.c_str(), file, line);
    }
    return error_code == GL_NO_ERROR ? "" : error_str;
}

#define CHECK_GL_ERR() gl_error_checker(__FILE__, __LINE__)

editor_world::editor_world(const world_builder &b)
    : world{b}
{
    auto &library = heightmap_library::instance();
    library.ensure_loaded(world_db);
    if (!library.current())
    {
        library.add(heightmap_params{}, world_db);
    }
    world_heightmap = library.current();
    if (active_player)
    {
        active_player->set_world(this);
    }
}

editor_world::~editor_world()
{
    // Workers read player settings and must finish before the player is detached.
    cleanup_worker_threads();
    destroy_physics();
    for (const auto buffer : m_physics_cube_buffers)
        sdl_gl_helper::del_buffer(buffer);
    for (const auto buffer : m_physics_sphere_buffers)
        sdl_gl_helper::del_buffer(buffer);
    sdl_gl_helper::del_buffer(world_sky_gl_buffer);
    if (active_player)
    {
        active_player->set_world(nullptr);
        sdl_gl_helper::del_buffer(active_player->get_buffer());
        active_player->set_buffer(0);
    }
}

void editor_world::init() noexcept
{
    auto &&configs{active_player->get_configs()};
    configs.view_mode(player_configs::ViewMode::THIRD_PERSON).ortho_scaling(0);
    active_player->pos.rx = 0.0f;
    active_player->pos.ry = -matrix::to_radians(15.0f);
    active_player->vel = {};
    active_player->set_active(true);
    if (world_heightmap)
    {
        active_player->pos.x = active_player->pos.z = static_cast<float>(world_heightmap->side) * 0.5f;
        // A position saved from a previous session is only valid inside the current island.
        if (const auto saved = active_player->take_saved_position())
        {
            const auto side = static_cast<float>(world_heightmap->side);
            if (saved->x >= 0.f && saved->x < side && saved->z >= 0.f && saved->z < side)
            {
                active_player->pos.x = saved->x;
                active_player->pos.z = saved->z;
                active_player->pos.rx = saved->rx;
                active_player->pos.ry = saved->ry;
            }
        }
    }
    init_voxel_engine();
    ticker.set_message("Welcome to Breaking Walls!");
    block_emission = glGetUniformLocation(s_block_attrib.program, "bloom_emission");
    block_light_attenuation = glGetUniformLocation(s_block_attrib.program, "light_attenuation");
    block_taper = glGetUniformLocation(s_block_attrib.program, "stack_taper");
    block_center = glGetUniformLocation(s_block_attrib.program, "stack_center");
    init_worker_threads();
    force_chunks(active_player);
    active_player->pos.y = static_cast<float>(highest_block(active_player->pos.x, active_player->pos.z) + 2);
    float sight_x, sight_y, sight_z;
    matrix::compute_sight_vector(active_player->pos.rx, active_player->pos.ry,
                                 sight_x, sight_y, sight_z);
    m_physics_origin_x = active_player->pos.x + sight_x * 8.0f;
    m_physics_origin_z = active_player->pos.z + sight_z * 8.0f;
    m_physics_yaw = active_player->pos.rx;
    m_physics_right_x = SDL_cosf(active_player->pos.rx);
    m_physics_right_z = SDL_sinf(active_player->pos.rx);

    constexpr std::array<int, 6> block_types{
        static_cast<int>(item::BlockType::SAND),
        static_cast<int>(item::BlockType::GRASS),
        static_cast<int>(item::BlockType::STONE),
        static_cast<int>(item::BlockType::SNOW),
        static_cast<int>(item::BlockType::BRICK),
        static_cast<int>(item::BlockType::WOOD)};
    for (std::size_t i = 0; i < m_physics_cube_buffers.size(); ++i)
    {
        m_physics_cube_buffers[i] = sdl_gl_helper::gen_cube_buffer(0, 0, 0, PHYSICS_BODY_SIZE, block_types[i]);
        m_physics_sphere_buffers[i] =
            sdl_gl_helper::gen_voxel_sphere_buffer(PHYSICS_BODY_SIZE, 7, block_types[i], m_physics_sphere_vertices);
    }

    reset_physics();

    s_line_attrib.program = world_shaders.get(ShaderIdentifier::LINE_SHADER).get();
    s_line_attrib.position = 0;
    s_line_attrib.matrix = glGetUniformLocation(s_line_attrib.program, "matrix");
    s_line_attrib.extra1 = glGetUniformLocation(s_line_attrib.program, "color");

    if (m_bloom)
    {
        std::array<std::uint32_t, static_cast<std::size_t>(ShaderEffect::COUNT)> transition_programs{};
        try
        {
            transition_programs[static_cast<std::size_t>(ShaderEffect::PIXELATE)] =
                world_shaders.get(ShaderIdentifier::TRANSITION_PIXELATE_SHADER).get();
        }
        catch (const std::exception &error)
        {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Pixelate transition unavailable: %s\n", error.what());
        }
        for (const auto &[effect, id] : {std::pair{ShaderEffect::BLUR, ShaderIdentifier::TRANSITION_BLUR_SHADER},
                                         std::pair{ShaderEffect::WAVE, ShaderIdentifier::TRANSITION_WAVE_SHADER}})
        {
            try
            {
                transition_programs[static_cast<std::size_t>(effect)] = world_shaders.get(id).get();
            }
            catch (const std::exception &error)
            {
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Transition effect unavailable: %s\n", error.what());
            }
        }
        m_bloom->set_transition_programs(transition_programs);
    }

    if (!particles.init())
    {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Particle system unavailable (transform feedback)\n");
    }

    s_text_attrib.program = world_shaders.get(ShaderIdentifier::TEXT_SHADER).get();
    s_text_attrib.position = 0;
    s_text_attrib.uv = 1;
    s_text_attrib.matrix = glGetUniformLocation(s_text_attrib.program, "matrix");
    s_text_attrib.sampler = glGetUniformLocation(s_text_attrib.program, "sampler");
    s_text_attrib.extra1 = glGetUniformLocation(s_text_attrib.program, "is_sign");

    s_sky_attrib.program = world_shaders.get(ShaderIdentifier::SKY_SHADER).get();
    s_sky_attrib.position = 0;
    s_sky_attrib.normal = 1;
    s_sky_attrib.uv = 2;
    s_sky_attrib.matrix = glGetUniformLocation(s_sky_attrib.program, "matrix");
    s_sky_attrib.sampler = glGetUniformLocation(s_sky_attrib.program, "sampler");
    s_sky_attrib.timer = glGetUniformLocation(s_sky_attrib.program, "timer");

    world_sky_gl_buffer = sdl_gl_helper::gen_sky_buffer();
    try
    {
        thread_local mazes::randomizer rng{};
        environment.init(static_cast<std::uint32_t>(rng.get_int(0, 1'000)));
    }
    catch (const std::exception &error)
    {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "Editor environment unavailable: %s\n", error.what());
    }
}

void editor_world::update(const float delta_time, mazes::randomizer &rng) noexcept
{
    while (!world_commands.empty())
    {
        auto cmd = world_commands.front();
        world_commands.pop();
        cmd.action(*active_player, delta_time, std::ref(rng));
    }

    ticker.set_enabled(active_player->get_configs().show_tickerbox());
    ticker.update(delta_time);
    bump_player_with_spheres(delta_time / 1000.0f);

    const float dt_seconds = delta_time / 1000.0f;

    if (!active_player->is_flying())
    {
        active_player->vel.vy += FORCE_DUE_TO_GRAVITY * dt_seconds;
    }
    else
    {
        active_player->vel.vy *= 0.85f;
    }

    constexpr float horizontal_damping = 0.80f;
    active_player->vel.vx *= horizontal_damping;
    active_player->vel.vz *= horizontal_damping;

    active_player->pos.y += active_player->vel.vy * dt_seconds;

    if (!active_player->is_flying())
    {
        if (const int collision_result = collide(2, &active_player->pos.x, &active_player->pos.y, &active_player->pos.z);
            collision_result == 1)
        {
            active_player->vel.vy = 0.0f;
            active_player->set_on_ground(true);
        }
        else
        {
            active_player->set_on_ground(false);
            support_player_on_physics();
        }
    }
    else
    {
        active_player->set_on_ground(false);
    }

    // Invisible, unbreakable wall along the terrain/ocean boundary (blocks span +-0.5 around each cell).
    if (world_heightmap)
    {
        constexpr float wall_margin = 0.25f;
        const float low = -0.5f + wall_margin;
        const float high = static_cast<float>(world_heightmap->side) - 0.5f - wall_margin;
        auto &p = active_player->pos;
        if (p.x < low || p.x > high)
        {
            p.x = std::clamp(p.x, low, high);
            active_player->vel.vx = 0.0f;
        }
        if (p.z < low || p.z > high)
        {
            p.z = std::clamp(p.z, low, high);
            active_player->vel.vz = 0.0f;
        }
    }

    // Player trail in the orthographic camera while moving.
    {
        const auto &p = active_player->pos;
        const float dx = p.x - m_last_trail_position[0], dz = p.z - m_last_trail_position[2];
        if (active_player->get_configs().ortho_scaling() > 0 && dx * dx + dz * dz > 0.0025f)
        {
            spawn_particles(p.x, p.y - 1.0f, p.z, 2, particle_system::kind::TRAIL);
        }
        m_last_trail_position = {p.x, p.y, p.z};
    }
    m_fx_remaining = std::max(0.0f, m_fx_remaining - dt_seconds);
    particles.update(dt_seconds);

    delete_chunks();
    sdl_gl_helper::del_buffer(active_player->get_buffer());
    ensure_chunks(active_player);
    update_dirty_chunks_async();
}

void editor_world::trigger_effect(const ShaderEffect effect, const float seconds) noexcept
{
    static constexpr auto INTERNAL_DELAY_MS{5'000.f};
    static auto last_trigger_time_ms{0.f};
    const auto current_time_ms = static_cast<float>(SDL_GetTicks());
    if (current_time_ms - last_trigger_time_ms < INTERNAL_DELAY_MS)
        return;
    last_trigger_time_ms = current_time_ms;
    m_fx_effect = effect;
    m_fx_duration = m_fx_remaining = std::max(1.f, seconds);
}

void editor_world::bump_player_with_spheres(const float dt) noexcept
{
    m_bump_cooldown = std::max(0.0f, m_bump_cooldown - dt);
    if (!B3_IS_NON_NULL(m_physics_world) || m_bump_cooldown > 0.0f)
    {
        return;
    }
    auto &p = active_player->pos;
    // The capsule's centre sits about half a block below the eye.
    const float cy = p.y - 0.5f;
    constexpr float reach = PHYSICS_BODY_SIZE + 0.45f;
    for (const auto &object : m_physics_objects)
    {
        if (!object.sphere)
        {
            continue;
        }
        const auto at = b3Body_GetPosition(object.body);
        const float dx = p.x - static_cast<float>(at.x), dy = cy - static_cast<float>(at.y),
                    dz = p.z - static_cast<float>(at.z);
        const float distance_sq = dx * dx + dy * dy + dz * dz;
        if (distance_sq > reach * reach)
        {
            continue;
        }
        const float inv = 1.0f / std::max(std::sqrt(distance_sq), 0.001f);
        active_player->vel.vx += dx * inv * 6.0f;
        active_player->vel.vz += dz * inv * 6.0f;
        active_player->vel.vy = std::max(active_player->vel.vy, 3.0f);
        active_player->rumble(0.4f, 0.6f, 100);
        spawn_particles(p.x, cy, p.z, 12, particle_system::kind::SPARK);
        m_bump_cooldown = 0.4f;
        return;
    }
}

void editor_world::draw() const noexcept
{
    CHECK_GL_ERR();

    // Programs are shared resources; game-specific uniforms must not leak into the editor.
    glUseProgram(s_block_attrib.program);
    glUniform1f(block_emission, 0.0f);
    glUniform1f(block_light_attenuation, 0.0f);
    glUniform1f(block_taper, 0.0f);
    glUniform1f(block_center, 0.0f);

    int viewport_width, viewport_height;
    SDL_GetWindowSizeInPixels(simple_direct_medialayer->window, &viewport_width, &viewport_height);
    glViewport(0, 0, viewport_width, viewport_height);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glClearColor(0.53f, 0.81f, 0.92f, 1.0f);

    if (!m_bloom->resize(viewport_width, viewport_height))
    {
        return;
    }
    m_bloom->bind_scene();
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    const auto atlas_texture = world_textures.get(TextureIdentifier::ATLAS).gl_texture;
    const auto signs_texture = world_textures.get(TextureIdentifier::SIGNS).gl_texture;

    m_bloom->set_single_mode();
    if (environment.ready())
    {
        const float side = world_heightmap ? static_cast<float>(world_heightmap->side) : 128.0f;
        const auto [window_width, window_height] = simple_direct_medialayer->get_window_size();
        const auto &eye = active_player->pos;
        const float view[4]{eye.rx, eye.ry,
                            std::tan(active_player->get_configs().fov() * 0.5f * 3.14159265f / 180.0f),
                            static_cast<float>(window_width) / static_cast<float>(std::max(window_height, 1))};
        const float max_height = world_heightmap ? static_cast<float>(world_heightmap->max_height) : 32.0f;
        const float ocean[4]{eye.x, eye.y, eye.z, side};
        const float sea_level = 1.0f + HEIGHTMAP_MATERIALS[0].max_elevation * (max_height - 1.0f) * 0.85f;
        environment.draw(0.0f, 1.0f, 0.0f, 0.0f,
                         1.0f, 1.0f, time_of_day() * static_cast<float>(active_player->get_configs().day_length()),
                         1.0f, 0.0f,
                         side * 0.5f / static_cast<float>(RENDER_CHUNK_RADIUS * BUILD_CHUNK_SIZE),
                         true, active_player->get_configs().ortho_scaling() ? nullptr : view,
                         ocean, sea_level,
                         0.0f, 0.0f);
    }
    else
    {
        const auto sky_texture = world_textures.get(TextureIdentifier::SKY).gl_texture;
        glDisable(GL_CULL_FACE);
        glDepthMask(GL_FALSE);
        render_sky(world_sky_gl_buffer, sky_texture);
        glDepthMask(GL_TRUE);
        glEnable(GL_CULL_FACE);
    }

    m_bloom->set_mrt_mode();
    if (environment.ready())
    {
        environment.bind();
        glUseProgram(s_block_attrib.program);
        glUniform1i(glGetUniformLocation(s_block_attrib.program, "environment_map"), 2);
        glUniform1f(glGetUniformLocation(s_block_attrib.program, "environment_strength"), 0.5f);
    }
    else
    {
        glUseProgram(s_block_attrib.program);
        glUniform1f(glGetUniformLocation(s_block_attrib.program, "environment_strength"), 0.0f);
    }
    m_rendered_terrain_faces = render_chunks(atlas_texture);
    render_physics();
    render_player(atlas_texture);

    m_bloom->set_single_mode();
    render_item(atlas_texture);

    render_signs(signs_texture);
    render_sign(signs_texture);

    render_wireframe();
    if (particles.ready() && active_player->get_configs().show_particles())
    {
        float particle_matrix[16];
        const auto [pw, ph] = simple_direct_medialayer->get_window_size();
        const auto cam = camera_position();
        const auto rot = camera_rotation();
        matrix::set_3d(particle_matrix, pw, ph, cam[0], cam[1], cam[2], rot[0], rot[1],
                       active_player->get_configs().fov(), active_player->get_configs().ortho_scaling(),
                       RENDER_CHUNK_RADIUS);
        particles.draw(particle_matrix, static_cast<float>(ph), active_player->get_configs().ortho_scaling() == 0);
    }
    if (this->active_player->get_configs().view_mode() == player_configs::ViewMode::FIRST_PERSON)
    {
        render_held_stick(atlas_texture);
        render_crosshairs();
    }

    const auto &configs{active_player->get_configs()};
    const float bloom_str = configs.use_bloom_effect() ? configs.exposure_val() : 0.0f;
    // Pixelate the frame more strongly as the player nears the wall, blending terrain into ocean.
    float blend_progress = 1.0f;
    if (world_heightmap)
    {
        constexpr float blend_distance = 8.0f;
        const auto &p = active_player->pos;
        const float side = static_cast<float>(world_heightmap->side);
        const float edge_distance = std::min({p.x + 0.5f, side - 0.5f - p.x, p.z + 0.5f, side - 0.5f - p.z});
        const float closeness = std::clamp(edge_distance / blend_distance, 0.0f, 1.0f);
        blend_progress = 0.5f + 0.5f * closeness;
    }
    auto effect = ShaderEffect::PIXELATE;
    if (m_fx_remaining > 0.0f)
    {
        effect = m_fx_effect;
        blend_progress = std::clamp(1.0f - m_fx_remaining / m_fx_duration, 0.02f, 0.98f);
    }
    m_bloom->execute(bloom_str, bloom_pass::BLUR_PASSES, effect, blend_progress,
                     static_cast<float>(SDL_GetTicks()) / 1000.0f);
}

command_queue &editor_world::get_command_queue() noexcept
{
    return world_commands;
}

void editor_world::update_player_body(const float dt_seconds) noexcept
{
    auto &b = m_player_body;
    const auto &p = active_player->pos;
    const bool grounded = active_player->is_on_ground();
    const float dt = std::min(dt_seconds, 1.0f / 30.0f);
    if (!b.initialized || std::abs(p.x - b.last_x) > 4.0f || std::abs(p.z - b.last_z) > 4.0f ||
        std::abs(p.y - b.last_y) > 4.0f)
    {
        b = player_body{};
        b.last_x = p.x;
        b.last_y = p.y;
        b.last_z = p.z;
        b.last_grounded = grounded;
        b.initialized = true;
        return;
    }
    if (dt <= 0.0f)
        return;

    // Anchor velocity from actual motion, so collisions and flying are covered too.
    const float av_x = (p.x - b.last_x) / dt, av_y = (p.y - b.last_y) / dt, av_z = (p.z - b.last_z) / dt;
    b.last_x = p.x;
    b.last_y = p.y;
    b.last_z = p.z;

    constexpr float stiffness = 120.0f, damping = 9.0f, restitution = 0.35f, floor_offset = -0.15f;
    b.vx += (-stiffness * b.ox - damping * (b.vx - av_x)) * dt;
    b.vy += (-stiffness * b.oy - damping * (b.vy - av_y)) * dt;
    b.vz += (-stiffness * b.oz - damping * (b.vz - av_z)) * dt;
    b.ox += (b.vx - av_x) * dt;
    b.oy += (b.vy - av_y) * dt;
    b.oz += (b.vz - av_z) * dt;
    if (b.oy < floor_offset)
    {
        b.oy = floor_offset;
        if (b.vy - av_y < 0.0f)
            b.vy = av_y - (b.vy - av_y) * restitution;
    }

    float yaw_error = p.rx - b.yaw_offset;
    yaw_error = std::remainder(yaw_error, 2.0f * 3.14159265f);
    b.yaw_velocity += (60.0f * yaw_error - 8.0f * b.yaw_velocity) * dt;
    b.yaw_offset += b.yaw_velocity * dt;

    if (grounded != b.last_grounded)
        b.squash_velocity += grounded ? std::max(b.last_av_y, -20.0f) * 0.6f : 4.0f;
    b.last_grounded = grounded;
    b.last_av_y = av_y;
    const float stretch_target = grounded ? 0.0f : std::clamp(std::abs(av_y) * 0.02f, 0.0f, 0.3f);
    b.squash_velocity += (-150.0f * (b.squash - stretch_target) - 10.0f * b.squash_velocity) * dt;
    b.squash = std::clamp(b.squash + b.squash_velocity * dt, -0.45f, 0.45f);
}

void editor_world::update_physics(const float delta_time) noexcept
{
    update_player_body(delta_time / 1000.0f);
    const float dt_seconds = delta_time / 1000.0f;
    if (m_physics_reset_requested)
    {
        reset_physics();
        m_physics_reset_requested = false;
        m_add_physics_block_requested = false;
        m_add_physics_sphere_requested = false;
        if (!B3_IS_NON_NULL(m_physics_world))
            return;
    }
    if (!B3_IS_NON_NULL(m_physics_world))
        return;
    if (m_physics_jolt_requested)
    {
        jolt_physics_blocks();
        m_physics_jolt_requested = false;
    }
    if (m_add_physics_block_requested)
    {
        add_physics_object(false);
        m_add_physics_block_requested = false;
    }
    if (m_add_physics_sphere_requested)
    {
        add_physics_object(true);
        m_add_physics_sphere_requested = false;
    }
    for (const auto key : m_dirty_physics_terrain)
    {
        const auto &region = m_physics_terrain.at(key);
        rebuild_physics_terrain(region.p, region.q);
    }
    m_dirty_physics_terrain.clear();
    if (m_physics_paused || !std::isfinite(dt_seconds) || dt_seconds <= 0.0f)
    {
        if (m_physics_paused)
            m_physics_accumulator = 0.0f;
        return;
    }
    const int steps = maze_physics_steps(dt_seconds, m_physics_accumulator);
    for (int step_index = 0; step_index < steps; ++step_index)
    {
        const auto t0 = SDL_GetPerformanceCounter();
        sync_physics_player();
        steer_physics_objects(PHYSICS_STEP);
        b3World_Step(m_physics_world, PHYSICS_STEP, 2);
        const auto t1 = SDL_GetPerformanceCounter();
        ++m_physics_step_counter;
        const auto contacts = b3World_GetContactEvents(m_physics_world);
        m_physics_impact_count += static_cast<std::uint64_t>(contacts.hitCount);
        const auto &listener = active_player->pos;
        for (const auto &hit : std::span{contacts.hitEvents, static_cast<std::size_t>(contacts.hitCount)})
        {
            if (m_bump_cooldown <= 0.0f && b3Shape_IsValid(hit.shapeIdA) && b3Shape_IsValid(hit.shapeIdB))
            {
                const auto body_a = b3Shape_GetBody(hit.shapeIdA), body_b = b3Shape_GetBody(hit.shapeIdB);
                const bool player_a = B3_ID_EQUALS(body_a, m_physics_player);
                const bool player_b = B3_ID_EQUALS(body_b, m_physics_player);
                if (player_a != player_b)
                {
                    const auto other = player_a ? body_b : body_a;
                    if (b3Body_GetType(other) == b3_dynamicBody)
                    {
                        const auto push = dynamic_player_push(hit.normal.x, hit.normal.z, player_a, hit.approachSpeed,
                                                              active_player->vel.vx, active_player->vel.vz);
                        if (push[0] != 0.0f || push[1] != 0.0f)
                        {
                            active_player->vel.vx += push[0];
                            active_player->vel.vz += push[1];
                            active_player->rumble(0.3f, 0.5f, 100);
                            spawn_particles(listener.x, listener.y - 0.5f, listener.z, 8, particle_system::kind::SPARK);
                            m_bump_cooldown = 0.4f;
                        }
                    }
                    if (m_physics_step_counter % 8 == 0)
                    {
                        const auto side = static_cast<float>(world_heightmap->side);
                        for (std::size_t i = 0; i < m_physics_objects.size(); ++i)
                        {
                            const auto at = b3Body_GetPosition(m_physics_objects[i].body);
                            if (at.y < -6.0f || at.x < -1.0f || at.x > side || at.z < -1.0f || at.z > side)
                            {
                                const auto spawn = distance_spawn(i);
                                b3Body_SetTransform(m_physics_objects[i].body, {spawn[0], spawn[1], spawn[2]}, b3Quat_identity);
                                b3Body_SetLinearVelocity(m_physics_objects[i].body, {0.0f, 0.0f, 0.0f});
                                b3Body_SetAngularVelocity(m_physics_objects[i].body, {0.0f, 0.0f, 0.0f});
                                m_physics_objects[i].motion = {initial_maze_distance(i, world_heightmap->maze.max_distance), 1};
                            }
                        }
                    }
                }
            }
            const float px = static_cast<float>(hit.point.x), pz = static_cast<float>(hit.point.z);
            const std::array<float, 3> world_point{m_physics_origin_x + m_physics_right_x * px - m_physics_right_z * pz,
                                                   static_cast<float>(hit.point.y),
                                                   m_physics_origin_z + m_physics_right_z * px + m_physics_right_x * pz};
            const float dx = world_point[0] - listener.x, dy = world_point[1] - listener.y,
                        dz = world_point[2] - listener.z;
            const float distance_sq = dx * dx + dy * dy + dz * dz;
            if (!m_physics_pending_impact || distance_sq < m_physics_pending_impact_distance_sq)
            {
                m_physics_pending_impact = world_point;
                m_physics_pending_impact_distance_sq = distance_sq;
            }
        }
        m_physics_step_ticks += t1 - t0;
        if (m_physics_step_counter % 120 == 0)
        {
            SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION, "b3World_Step avg %.3f ms over 120 steps (%llu bodies)",
                         static_cast<double>(m_physics_step_ticks) * 1000.0 /
                             static_cast<double>(SDL_GetPerformanceFrequency()) / 120.0,
                         static_cast<unsigned long long>(m_physics_objects.size()));
            m_physics_step_ticks = 0;
        }
    }
}

void editor_world::handle_event(const SDL_Event &event) noexcept
{
    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
        (event.button.button == SDL_BUTTON_LEFT || event.button.button == SDL_BUTTON_RIGHT))
    {
        m_swing_start_ms = SDL_GetTicks();
        m_swinging = true;
    }
    if (event.type == SDL_EVENT_KEY_DOWN)
    {
        switch (event.key.scancode)
        {
        case SDL_SCANCODE_ESCAPE: {
            break;
        }
        case SDL_SCANCODE_R:
            // Reset
            break;
        default:
            break;
        }
    }
    if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
    {
        const int w = event.window.data1;
        const int h = event.window.data2;
        if (w > 0 && h > 0 && m_bloom->resize(w, h))
        {
            SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION, "Resizing viewport to %dx%d\n", w, h);

            glViewport(0, 0, w, h);
        }
    }
}

void editor_world::reset_physics() noexcept
{
    destroy_physics();
    if (!world_heightmap || world_heightmap->maze.empty())
        return;
    if (world_db && world_db->is_open() && !world_db->synchronize())
    {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Could not synchronize voxel edits for physics");
        return;
    }
    // Physics lives in world space.
    m_physics_origin_x = m_physics_origin_z = 0.0f;
    m_physics_right_x = 1.0f;
    m_physics_right_z = 0.0f;
    m_physics_yaw = 0.0f;
    m_physics_objects.clear();
    m_physics_accumulator = 0.0f;
    m_physics_impact_count = 0;
    m_physics_pending_impact.reset();

    auto world_def = b3DefaultWorldDef();
    world_def.gravity = {0.0f, -9.8f, 0.0f};
    world_def.hitEventThreshold = 0.25f;
    m_physics_world = b3CreateWorld(&world_def);

    auto perimeter_def = b3DefaultBodyDef();
    const auto perimeter = b3CreateBody(m_physics_world, &perimeter_def);
    auto boundary_shape = b3DefaultShapeDef();
    const float side = static_cast<float>(world_heightmap->side);
    const float boundary_height = static_cast<float>(world_heightmap->max_height) + 32.0f;
    for (const float x : {-1.0f, side})
    {
        const auto wall = b3MakeOffsetBoxHull(0.5f, boundary_height * 0.5f, side * 0.5f + 1.0f,
                                               {x, boundary_height * 0.5f - 0.5f, (side - 1.0f) * 0.5f});
        b3CreateHullShape(perimeter, &boundary_shape, &wall.base);
    }
    for (const float z : {-1.0f, side})
    {
        const auto wall = b3MakeOffsetBoxHull(side * 0.5f + 1.0f, boundary_height * 0.5f, 0.5f,
                                               {(side - 1.0f) * 0.5f, boundary_height * 0.5f - 0.5f, z});
        b3CreateHullShape(perimeter, &boundary_shape, &wall.base);
    }

    auto player_body_def = b3DefaultBodyDef();
    player_body_def.type = b3_kinematicBody;
    player_body_def.isEnabled = false;
    player_body_def.motionLocks.angularX = true;
    player_body_def.motionLocks.angularY = true;
    player_body_def.motionLocks.angularZ = true;
    m_physics_player = b3CreateBody(m_physics_world, &player_body_def);
    auto player_shape_def = b3DefaultShapeDef();
    player_shape_def.baseMaterial.friction = 0.4f;
    // Own category so the ground probe ray can skip the player.
    player_shape_def.filter.categoryBits = PLAYER_CATEGORY;
    const b3Capsule player_capsule{{0.0f, -PLAYER_FEET_OFFSET + PLAYER_RADIUS, 0.0f}, {0.0f, 0.2f, 0.0f}, PLAYER_RADIUS};
    b3CreateCapsuleShape(m_physics_player, &player_shape_def, &player_capsule);

    m_physics_objects.reserve(MAX_PHYSICS_OBJECTS);

    const auto &map = *world_heightmap;
    const int chunk_count = (map.side + BUILD_CHUNK_SIZE - 1) / BUILD_CHUNK_SIZE;
    for (int q = 0; q < chunk_count; ++q)
    {
        for (int p = 0; p < chunk_count; ++p)
        {
            auto &region = m_physics_terrain[chunk_key(p, q)];
            region.p = p;
            region.q = q;
            region.blocks.init(p * BUILD_CHUNK_SIZE - 1, 0, q * BUILD_CHUNK_SIZE - 1, 0x7fff);
            geometries::create_voxel_world(
                [](craft_map *blocks, const int x, const int y, const int z, const int w)
                { blocks->set(x, y, z, w); },
                &region.blocks, p, q, BUILD_CHUNK_SIZE, 0.0f, 0.0f, 0.0f, &map, world_include_decorations, false);
            if (world_db && world_load_persisted_blocks)
                world_db->load_blocks(&region.blocks, p, q);
            rebuild_physics_terrain(p, q);
        }
    }

    m_physics_jolt_seed = 1;
    constexpr std::size_t initial_bodies = 32;
    for (std::size_t i = 0; i < initial_bodies; ++i)
        add_physics_object(i % 4 != 0);
}

void editor_world::destroy_physics() noexcept
{
    if (B3_IS_NON_NULL(m_physics_world))
        b3DestroyWorld(m_physics_world);
    m_physics_world = b3_nullWorldId;
    m_physics_player = b3_nullBodyId;
    m_physics_terrain.clear();
    m_dirty_physics_terrain.clear();
    m_physics_objects.clear();
    m_physics_pending_impact.reset();
    m_physics_paused = false;
    m_physics_reset_requested = m_add_physics_block_requested = m_add_physics_sphere_requested =
        m_physics_jolt_requested = false;
}

void editor_world::on_block_changed(const int x, const int y, const int z, const int w) const noexcept
{
    if (!world_heightmap || !world_heightmap->contains(x, z))
        return;
    const auto key = chunk_key(chunked(static_cast<float>(x)), chunked(static_cast<float>(z)));
    if (const auto found = m_physics_terrain.find(key); found != m_physics_terrain.end() &&
        found->second.blocks.set(x, y, z, w))
        m_dirty_physics_terrain.insert(key);
}

void editor_world::rebuild_physics_terrain(const int p, const int q) noexcept
{
    auto &region = m_physics_terrain.at(chunk_key(p, q));
    if (B3_IS_NON_NULL(region.body))
        b3DestroyBody(region.body);
    auto body_def = b3DefaultBodyDef();
    region.body = b3CreateBody(m_physics_world, &body_def);
    auto shape_def = b3DefaultShapeDef();
    shape_def.baseMaterial.friction = 0.85f;
    const int min_x = p * BUILD_CHUNK_SIZE, min_z = q * BUILD_CHUNK_SIZE;
    const int width = std::min(BUILD_CHUNK_SIZE, world_heightmap->side - min_x);
    const int depth = std::min(BUILD_CHUNK_SIZE, world_heightmap->side - min_z);
    for (const auto &box : make_voxel_collision_boxes(region.blocks, min_x, min_z, width, depth))
    {
        const auto hull = b3MakeOffsetBoxHull(static_cast<float>(box.x1 - box.x0) * 0.5f,
                                               static_cast<float>(box.y1 - box.y0) * 0.5f,
                                               static_cast<float>(box.z1 - box.z0) * 0.5f,
                                               {static_cast<float>(box.x0 + box.x1 - 1) * 0.5f,
                                                static_cast<float>(box.y0 + box.y1 - 1) * 0.5f,
                                                static_cast<float>(box.z0 + box.z1 - 1) * 0.5f});
        b3CreateHullShape(region.body, &shape_def, &hull.base);
    }
}

std::array<float, 3> editor_world::distance_spawn(const std::size_t n) const noexcept
{
    const auto &map = *world_heightmap;
    const float distance = initial_maze_distance(n, map.maze.max_distance);
    const float t = map.maze.max_distance > 0 ? distance / static_cast<float>(map.maze.max_distance) : 0.0f;
    const auto raster = map.maze.path_position(distance);
    const auto column = map.maze_to_columns(raster[0], raster[1]);
    const int x = static_cast<int>(std::lround(column[0])), z = static_cast<int>(std::lround(column[1]));
    int h = map.column_height(x, z);
    if (const auto found = m_physics_terrain.find(chunk_key(chunked(static_cast<float>(x)), chunked(static_cast<float>(z))));
        found != m_physics_terrain.end())
    {
        h = 0;
        for (int y = 255; y >= 0; --y)
            if (item::is_obstacle(found->second.blocks.get(x, y, z)))
            {
                h = y + 1;
                break;
            }
    }
    // Bodies start low near the entrance and higher toward the far end, so they reach the floor staggered in time.
    return {column[0], static_cast<float>(h) + std::lerp(2.0f, 8.0f, t), column[1]};
}

void editor_world::steer_physics_objects(const float step) noexcept
{
    for (auto &object : m_physics_objects)
    {
        const auto position = b3Body_GetPosition(object.body);
        const auto velocity = b3Body_GetLinearVelocity(object.body);
        const auto acceleration = maze_steering_acceleration(
            *world_heightmap, object.motion, static_cast<float>(position.x), static_cast<float>(position.z),
            static_cast<float>(velocity.x), static_cast<float>(velocity.z), step);
        const float mass = b3Body_GetMass(object.body);
        b3Body_ApplyForceToCenter(object.body, {mass * acceleration[0], 0.0f, mass * acceleration[1]}, true);
    }
}

std::pair<float, float> editor_world::physics_plane_coords(const float x, const float z) const noexcept
{
    const float dx = x - m_physics_origin_x;
    const float dz = z - m_physics_origin_z;
    return {dx * m_physics_right_x + dz * m_physics_right_z,
            -dx * m_physics_right_z + dz * m_physics_right_x};
}

void editor_world::sync_physics_player() noexcept
{
    if (!active_player || !B3_IS_NON_NULL(m_physics_player))
        return;
    const auto &pos = active_player->pos;
    const auto [along, depth] = physics_plane_coords(pos.x, pos.z);
    if (!b3Body_IsEnabled(m_physics_player))
    {
        b3Body_SetTransform(m_physics_player, {along, pos.y, depth}, b3Quat_identity);
        b3Body_Enable(m_physics_player);
        return;
    }
    // Drive the kinematic capsule with the player's own velocity in plane space, plus a correction toward
    // the player's position. Unlike a target transform this pushes at any speed and along every axis.
    const auto &vel = active_player->vel;
    const float along_velocity = vel.vx * m_physics_right_x + vel.vz * m_physics_right_z;
    const float depth_velocity = -vel.vx * m_physics_right_z + vel.vz * m_physics_right_x;
    const auto current = b3Body_GetPosition(m_physics_player);
    const float correction = 1.0f / PHYSICS_STEP;
    b3Body_SetLinearVelocity(m_physics_player,
                             {along_velocity + (along - static_cast<float>(current.x)) * correction * 0.5f,
                              vel.vy + (pos.y - static_cast<float>(current.y)) * correction * 0.5f,
                              depth_velocity + (depth - static_cast<float>(current.z)) * correction * 0.5f});
    b3Body_SetAwake(m_physics_player, true);
}

void editor_world::support_player_on_physics() noexcept
{
    if (!active_player || !B3_IS_NON_NULL(m_physics_world) || active_player->vel.vy > 0.0f)
        return;
    auto &pos = active_player->pos;
    const auto [along, depth] = physics_plane_coords(pos.x, pos.z);

    auto filter = b3DefaultQueryFilter();
    filter.maskBits = ~PLAYER_CATEGORY;
    const auto hit = b3World_CastRayClosest(m_physics_world, {along, pos.y, depth},
                                            {0.0f, -(PLAYER_FEET_OFFSET + 0.35f), 0.0f}, filter);
    if (!hit.hit)
        return;
    const float stand_y = static_cast<float>(hit.point.y) + PLAYER_FEET_OFFSET;
    if (pos.y <= stand_y + 0.35f)
    {
        pos.y = std::max(pos.y, stand_y);
        active_player->vel.vy = 0.0f;
        active_player->set_on_ground(true);
    }
}

void editor_world::jolt_physics_blocks() noexcept
{
    // Deterministic LCG so every reset produces the same wobble.
    const auto next = [this]
    {
        m_physics_jolt_seed = m_physics_jolt_seed * 1664525u + 1013904223u;
        return static_cast<float>(m_physics_jolt_seed >> 8) / static_cast<float>(1u << 24) * 2.0f - 1.0f;
    };
    for (const auto &object : m_physics_objects)
    {
        if (object.sphere)
            continue;
        b3Body_SetAwake(object.body, true);
        b3Body_SetLinearVelocity(object.body, {next() * 2.5f, 1.0f + next() * 1.5f, next() * 2.5f});
        b3Body_SetAngularVelocity(object.body, {next() * 3.0f, next() * 3.0f, next() * 3.0f});
    }
}

void editor_world::add_physics_object(const bool sphere) noexcept
{
    if (m_physics_objects.size() >= MAX_PHYSICS_OBJECTS)
        return;
    if (sphere && static_cast<std::size_t>(std::ranges::count_if(m_physics_objects, [](const physics_object &object)
                                                                { return object.sphere; })) >= MAX_PHYSICS_SPHERES)
        return;

    const auto index = m_physics_objects.size();
    auto body_def = b3DefaultBodyDef();
    body_def.type = b3_dynamicBody;
    const auto spawn = distance_spawn(index);
    body_def.position = {spawn[0], spawn[1], spawn[2]};
    const auto body = b3CreateBody(m_physics_world, &body_def);

    auto shape_def = b3DefaultShapeDef();
    shape_def.density = sphere ? 10.0f : 0.5f;
    shape_def.baseMaterial.friction = 0.25f;
    shape_def.baseMaterial.restitution = 0.12f;
    shape_def.enableHitEvents = true;
    if (sphere)
    {
        const b3Sphere circle{{0.0f, 0.0f, 0.0f}, PHYSICS_BODY_SIZE};
        b3CreateSphereShape(body, &shape_def, &circle);
    }
    else
    {
        const auto box = b3MakeBoxHull(PHYSICS_BODY_SIZE, PHYSICS_BODY_SIZE, PHYSICS_BODY_SIZE);
        b3CreateHullShape(body, &shape_def, &box.base);
    }
    constexpr std::array<std::array<float, 3>, 3> colors{{{0.95f, 0.37f, 0.16f}, {0.2f, 0.65f, 0.95f}, {0.88f, 0.72f, 0.2f}}};
    m_physics_objects.push_back({body, sphere, static_cast<int>(index % 6), colors[index % colors.size()],
                                 {initial_maze_distance(index, world_heightmap->maze.max_distance), 1}});
}

