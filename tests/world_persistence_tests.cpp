#include "craft_map.h"
#include "db_manager.h"
#include "heightmap.h"
#include "maze_motion.h"

#include <box3d/box3d.h>
#include <sqlite/sqlite3.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    void require(const bool condition, const char *message)
    {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct temporary_database
    {
        std::filesystem::path path = std::filesystem::temp_directory_path() /
            ("breakingwalls-world-test-" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".db");
        ~temporary_database()
        {
            std::error_code error;
            std::filesystem::remove(path, error);
        }
    };

    void create_legacy_database(const std::filesystem::path &path, const bool heightmaps)
    {
        sqlite3 *connection = nullptr;
        require(sqlite3_open(path.string().c_str(), &connection) == SQLITE_OK, "cannot create legacy database");
        const char *sql =
            "create table heightmap (id integer primary key autoincrement, name text not null, side int not null, max_height int not null, data blob not null);"
            "create table block (p int not null, q int not null, x int not null, y int not null, z int not null, w int not null);"
            "create unique index block_pqxyz_idx on block (p, q, x, y, z);"
            "create table light (p int not null, q int not null, x int not null, y int not null, z int not null, w int not null);"
            "create unique index light_pqxyz_idx on light (p, q, x, y, z);"
            "create table key (p int not null, q int not null, key int not null);"
            "create unique index key_pq_idx on key (p, q);"
            "create table sign (p int not null, q int not null, x int not null, y int not null, z int not null, face int not null, text text not null);"
            "create unique index sign_xyzface_idx on sign (x, y, z, face);"
            "insert into block values (0, 0, 1, 2, 3, 7);"
            "insert into light values (0, 0, 1, 2, 3, 8);"
            "insert into key values (0, 0, 9);"
            "insert into sign values (0, 0, 1, 2, 3, 0, 'legacy');";
        const bool ok = sqlite3_exec(connection, sql, nullptr, nullptr, nullptr) == SQLITE_OK &&
            (!heightmaps || sqlite3_exec(connection,
                "insert into heightmap values (1, 'old', 1, 1, x'00');"
                "insert into heightmap values (2, 'new', 1, 1, x'00');", nullptr, nullptr, nullptr) == SQLITE_OK);
        sqlite3_close(connection);
        require(ok, "cannot populate legacy database");
    }

    int block_at(db_manager &db, const bool light = false)
    {
        craft_map map;
        map.init(0, 0, 0, 15);
        if (light)
            db.load_lights(&map, 0, 0);
        else
            db.load_blocks(&map, 0, 0);
        return map.get(1, 2, 3);
    }

    std::vector<sign_data::sign> signs(db_manager &db)
    {
        std::vector<sign_data::sign> result;
        db.load_signs(result, 0, 0);
        return result;
    }

    void test_migration_and_switching()
    {
        temporary_database file;
        create_legacy_database(file.path, true);
        db_manager db;
        require(db.open(file.path.string().c_str()), "cannot open legacy database");
        require(db.active_world() == 2, "legacy world should be the most recently saved heightmap");
        require(block_at(db) == 7 && block_at(db, true) == 8 && db.get_key(0, 0) == 9,
                "legacy blocks, lights and keys should migrate to the newest world");
        require(signs(db).size() == 1 && std::string(signs(db)[0].text) == "legacy",
                "legacy signs should migrate to the newest world");

        require(db.select_world(1), "cannot select first world");
        require(block_at(db) == 0 && block_at(db, true) == 0 && db.get_key(0, 0) == 0 && signs(db).empty(),
                "worlds should start with separate edits");
        db.insert_block(0, 0, 1, 2, 3, 11);
        db.insert_light(0, 0, 1, 2, 3, 12);
        db.set_key(0, 0, 13);
        db.insert_sign(0, 0, 1, 2, 3, 0, "first");
        db.insert_preview_blocks(1, {{0, 0, 1, 2, 3, 14}});
        require(db.select_world(2), "cannot switch with queued writes");
        require(block_at(db) == 7 && block_at(db, true) == 8 && db.get_key(0, 0) == 9,
                "queued writes should not leak into the next world");
        require(db.get_all_preview_blocks(1).empty(), "previews should be world-specific");
        require(signs(db).size() == 1 && std::string(signs(db)[0].text) == "legacy",
                "signs should be world-specific");
        db.delete_all_signs();
        require(signs(db).empty(), "deleting all signs should clear the active world");
        require(!db.select_world(99) && db.active_world() == 2, "invalid switches must not change the active world");

        require(db.select_world(1), "cannot switch back");
        require(block_at(db) == 11 && block_at(db, true) == 12 && db.get_key(0, 0) == 13,
                "queued edits should remain in their original world");
        require(signs(db).size() == 1 && std::string(signs(db)[0].text) == "first",
                "deleting all signs must not affect other worlds");
        require(db.get_all_preview_blocks(1).size() == 1, "the first world's preview should be preserved");
        require(db.select_world(2), "cannot restore second world's sign");
        db.insert_sign(0, 0, 1, 2, 3, 0, "legacy");
        require(db.select_world(1), "cannot reselect first world");
        db.close();

        sqlite3 *maze_connection = nullptr;
        require(sqlite3_open(file.path.string().c_str(), &maze_connection) == SQLITE_OK, "cannot add test maze");
        std::vector<std::uint8_t> maze_walls(25, 255);
        for (const int index : {6, 7, 8, 13, 18})
            maze_walls[static_cast<std::size_t>(index)] = 0;
        sqlite3_stmt *maze_stmt = nullptr;
        const bool maze_prepared = sqlite3_prepare_v2(maze_connection,
            "insert into heightmap_maze values (1, 5, 5, ?);", -1, &maze_stmt, nullptr) == SQLITE_OK;
        if (maze_prepared)
            sqlite3_bind_blob(maze_stmt, 1, maze_walls.data(), static_cast<int>(maze_walls.size()), SQLITE_TRANSIENT);
        const bool maze_inserted = maze_prepared && sqlite3_step(maze_stmt) == SQLITE_DONE;
        sqlite3_finalize(maze_stmt);
        sqlite3_close(maze_connection);
        require(maze_inserted, "cannot add test maze topology");

        require(db.open(file.path.string().c_str()), "cannot reopen database");
        require(db.active_world() == 1 && block_at(db) == 11, "selected world and edits should persist");
        auto &library = heightmap_library::instance();
        library.ensure_loaded(&db);
        require(library.entries().size() == 2 && library.entries()[library.selected()].id == 1,
                "heightmap library should restore the selected world rather than the newest one");
        require(library.current() && library.current()->maze.path.size() == 5,
                "heightmap library should restore the saved maze path");
        db.insert_block(0, 0, 1, 2, 3, 15);
        require(db.delete_heightmap(1), "cannot delete world with queued writes");
        require(db.select_world(2), "cannot select remaining world");
        require(block_at(db) == 7 && signs(db).size() == 1, "deleting one world must not alter another");
        db.delete_all_signs();
        require(signs(db).empty(), "deleting all signs should affect the active world");
        db.close();

        sqlite3 *connection = nullptr;
        require(sqlite3_open(file.path.string().c_str(), &connection) == SQLITE_OK, "cannot inspect deleted world");
        sqlite3_stmt *stmt = nullptr;
        const bool prepared = sqlite3_prepare_v2(connection,
            "select (select count(*) from block where world_id = 1) + "
            "(select count(*) from light where world_id = 1) + "
            "(select count(*) from sign where world_id = 1) + "
            "(select count(*) from key where world_id = 1) + "
            "(select count(*) from preview_blocks where world_id = 1);", -1, &stmt, nullptr) == SQLITE_OK;
        const bool removed = prepared && sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_int(stmt, 0) == 0;
        sqlite3_finalize(stmt);
        sqlite3_close(connection);
        require(removed, "deleting a world should remove its queued and persisted data");
    }

    void test_migration_without_heightmaps()
    {
        temporary_database file;
        create_legacy_database(file.path, false);
        db_manager db;
        require(db.open(file.path.string().c_str()), "cannot open legacy database without heightmaps");
        require(db.active_world() == 0 && block_at(db) == 7, "unassigned legacy data should be retained");
        db.close();
        require(db.open(file.path.string().c_str()), "cannot reopen unassigned legacy data");
        const int id = db.save_heightmap("first", 1, 1, {0});
        require(id > 0, "cannot save first world");
        db.close();
        sqlite3 *connection = nullptr;
        require(sqlite3_open(file.path.string().c_str(), &connection) == SQLITE_OK, "cannot prepare switch failure");
        const bool trigger_created = sqlite3_exec(connection,
            "create trigger reject_world_switch before update on world_context "
            "begin select raise(abort, 'switch rejected'); end;", nullptr, nullptr, nullptr) == SQLITE_OK;
        sqlite3_close(connection);
        require(trigger_created, "cannot install switch failure");
        require(db.open(file.path.string().c_str()), "cannot open database with switch failure");
        require(!db.select_world(id) && db.active_world() == 0 && block_at(db) == 7,
                "failed switch must retain unassigned edits");
        db.close();
        require(sqlite3_open(file.path.string().c_str(), &connection) == SQLITE_OK, "cannot remove switch failure");
        const bool trigger_removed = sqlite3_exec(connection, "drop trigger reject_world_switch;",
                                                  nullptr, nullptr, nullptr) == SQLITE_OK;
        sqlite3_close(connection);
        require(trigger_removed, "cannot remove switch failure");
        require(db.open(file.path.string().c_str()) && db.select_world(id), "cannot select first saved world");
        require(block_at(db) == 7 && block_at(db, true) == 8 && db.get_key(0, 0) == 9 && signs(db).size() == 1,
                "unassigned legacy data should follow the first created world");
    }

    void test_failed_migration_rolls_back()
    {
        temporary_database file;
        create_legacy_database(file.path, true);
        sqlite3 *connection = nullptr;
        require(sqlite3_open(file.path.string().c_str(), &connection) == SQLITE_OK, "cannot modify legacy database");
        const bool duplicated = sqlite3_exec(connection,
            "drop index block_pqxyz_idx; insert into block values (0, 0, 1, 2, 3, 10);",
            nullptr, nullptr, nullptr) == SQLITE_OK;
        sqlite3_close(connection);
        require(duplicated, "cannot create invalid legacy data");

        db_manager db;
        require(!db.open(file.path.string().c_str()), "migration with duplicate edits should fail");
        require(sqlite3_open(file.path.string().c_str(), &connection) == SQLITE_OK, "cannot inspect failed migration");
        sqlite3_stmt *stmt = nullptr;
        const bool count_prepared = sqlite3_prepare_v2(connection, "select count(*) from block;", -1, &stmt, nullptr) == SQLITE_OK;
        const bool rows_preserved = count_prepared && sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_int(stmt, 0) == 2;
        sqlite3_finalize(stmt);
        stmt = nullptr;
        const bool schema_prepared = sqlite3_prepare_v2(connection, "pragma table_info(block);", -1, &stmt, nullptr) == SQLITE_OK;
        bool has_world_id = false;
        if (schema_prepared)
        {
            while (sqlite3_step(stmt) == SQLITE_ROW)
            {
                const auto *name = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
                has_world_id = has_world_id || (name && std::string(name) == "world_id");
            }
        }
        sqlite3_finalize(stmt);
        sqlite3_close(connection);
        require(rows_preserved && schema_prepared && !has_world_id,
                "failed migration must leave legacy edits and schema unchanged");
    }

    void test_maze_persistence()
    {
        mazes::configurator config;
        config.rows(3).columns(3);
        const auto generated = make_maze_field(config, 42);
        const auto regenerated = make_maze_field(config, 42);
        require(generated.path.size() > 1 && generated.walls == regenerated.walls,
                "distance-enabled maze generation should use the provided seed");
        temporary_database file;
        std::vector<std::uint8_t> walls(25, 255);
        for (const int index : {6, 7, 8, 13, 18})
            walls[static_cast<std::size_t>(index)] = 0;
        const auto original = maze_field::from_walls(5, 5, walls);
        require(original.path.size() == 5 && original.max_distance == 4, "cannot construct test maze");
        require(original.path_position(1.5f) == std::array{2.5f, 1.0f}, "maze interpolation is incorrect");

        db_manager db;
        require(db.open(file.path.string().c_str()), "cannot open maze database");
        const int id = db.save_heightmap("maze", 1, 1, {0}, db_manager::maze_record{5, 5, walls});
        const int other_id = db.save_heightmap("other", 1, 1, {0}, db_manager::maze_record{5, 5, walls});
        require(id > 0 && other_id > 0, "cannot save mazes");
        db.close();
        require(db.open(file.path.string().c_str()), "cannot reopen maze database");
        const auto maps = db.load_heightmaps();
        require(maps.size() == 2 && maps[0].maze.has_value(), "maze should survive reopening");
        const auto restored = maze_field::from_walls(maps[0].maze->width, maps[0].maze->height, maps[0].maze->walls);
        require(restored.walls == original.walls && restored.distance == original.distance &&
                restored.path == original.path && restored.max_distance == original.max_distance,
                "maze topology and derived path should survive reopening");
        require(maze_field::from_walls(5, 5, {0}).empty(), "truncated maze should be rejected");
        require(db.delete_heightmap(id), "cannot delete saved maze");
        const auto remaining = db.load_heightmaps();
        require(remaining.size() == 1 && remaining[0].id == other_id && remaining[0].maze.has_value(),
                "deleting one maze must preserve the other");
        db.close();
        sqlite3 *connection = nullptr;
        require(sqlite3_open(file.path.string().c_str(), &connection) == SQLITE_OK, "cannot inspect deleted maze");
        sqlite3_stmt *stmt = nullptr;
        const bool prepared = sqlite3_prepare_v2(connection, "select count(*) from heightmap_maze;",
                                                  -1, &stmt, nullptr) == SQLITE_OK;
        const bool deleted = prepared && sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_int(stmt, 0) == 1;
        sqlite3_finalize(stmt);
        const bool trigger_created = sqlite3_exec(connection,
            "create trigger reject_maze before insert on heightmap_maze begin select raise(abort, 'rejected'); end;",
            nullptr, nullptr, nullptr) == SQLITE_OK;
        sqlite3_close(connection);
        require(deleted, "deleting a heightmap should delete its maze");
        require(trigger_created, "cannot prepare maze save failure");
        require(db.open(file.path.string().c_str()), "cannot reopen maze database after failure setup");
        require(db.save_heightmap("rejected", 1, 1, {0}, db_manager::maze_record{5, 5, walls}) == 0 &&
                db.load_heightmaps().size() == 1, "failed maze saves must not leave partial heightmaps");
    }

    void test_maze_motion()
    {
        float frame60 = 0.0f, frame120 = 0.0f;
        int steps60 = 0, steps120 = 0;
        for (int i = 0; i < 60; ++i)
            steps60 += maze_physics_steps(1.0f / 60.0f, frame60);
        for (int i = 0; i < 120; ++i)
            steps120 += maze_physics_steps(1.0f / 120.0f, frame120);
        require(steps60 == 60 && steps120 == 60, "physics timestep should not depend on frame rate");
        require(maze_physics_steps(1.0f, frame60) == 8, "physics catch-up should be bounded");
        std::vector<std::uint8_t> walls(25, 255);
        for (const int index : {6, 7, 8, 13, 18})
            walls[static_cast<std::size_t>(index)] = 0;
        heightmap map;
        map.side = 10;
        map.maze = maze_field::from_walls(5, 5, walls);
        maze_motion endpoint{4.0f, 1};
        const auto end = map.maze_to_columns(3.0f, 3.0f);
        static_cast<void>(advance_maze_motion(map, endpoint, end[0], end[1], 0.1f));
        require(endpoint.direction == -1 && endpoint.distance < 4.0f, "path targets should reverse at the endpoint");
        maze_motion lagging{2.0f, 1};
        const auto target = advance_maze_motion(map, lagging, -10.0f, -10.0f, 1.0f);
        require(lagging.distance == 2.0f && std::isfinite(target[0]), "path target must wait for a blocked body");

        const auto simulate = [&](const bool wall)
        {
            auto world_def = b3DefaultWorldDef();
            world_def.gravity = {0.0f, 0.0f, 0.0f};
            const auto world = b3CreateWorld(&world_def);
            if (wall)
            {
                auto body_def = b3DefaultBodyDef();
                const auto barrier = b3CreateBody(world, &body_def);
                auto shape_def = b3DefaultShapeDef();
                const auto hull = b3MakeOffsetBoxHull(0.25f, 1.0f, 2.0f, {4.0f, 0.0f, 2.5f});
                b3CreateHullShape(barrier, &shape_def, &hull.base);
            }
            auto body_def = b3DefaultBodyDef();
            body_def.type = b3_dynamicBody;
            body_def.position = {2.5f, 0.0f, 2.5f};
            const auto body = b3CreateBody(world, &body_def);
            auto shape_def = b3DefaultShapeDef();
            const b3Sphere sphere{{0.0f, 0.0f, 0.0f}, 0.25f};
            b3CreateSphereShape(body, &shape_def, &sphere);
            maze_motion motion{};
            for (int i = 0; i < 240; ++i)
            {
                const auto position = b3Body_GetPosition(body);
                const auto velocity = b3Body_GetLinearVelocity(body);
                const auto acceleration = maze_steering_acceleration(
                    map, motion, position.x, position.z, velocity.x, velocity.z, 1.0f / 60.0f);
                const float mass = b3Body_GetMass(body);
                b3Body_ApplyForceToCenter(body, {mass * acceleration[0], 0.0f, mass * acceleration[1]}, true);
                b3World_Step(world, 1.0f / 60.0f, 2);
            }
            const float x = b3Body_GetPosition(body).x;
            b3DestroyWorld(world);
            return x;
        };
        require(simulate(false) > 4.0f, "dynamic body should follow its interpolated path");
        require(simulate(true) < 3.55f, "steering must not teleport bodies through voxel boundaries");
        const auto impact = dynamic_player_push(1.0f, 0.0f, true, 3.0f, 0.0f, 0.0f);
        require(impact[0] == -3.0f && impact[1] == 0.0f, "moving bodies should push the player away");
        const auto player_collision = dynamic_player_push(1.0f, 0.0f, true, 3.0f, 3.0f, 0.0f);
        require(player_collision[0] == 0.0f && player_collision[1] == 0.0f,
                "the player's own motion should not create a body-origin push");

        auto world_def = b3DefaultWorldDef();
        world_def.gravity = {0.0f, 0.0f, 0.0f};
        world_def.hitEventThreshold = 0.25f;
        const auto world = b3CreateWorld(&world_def);
        auto player_def = b3DefaultBodyDef();
        player_def.type = b3_kinematicBody;
        const auto player = b3CreateBody(world, &player_def);
        auto player_shape = b3DefaultShapeDef();
        const b3Capsule capsule{{0.0f, -0.8f, 0.0f}, {0.0f, 0.2f, 0.0f}, 0.4f};
        b3CreateCapsuleShape(player, &player_shape, &capsule);
        auto object_def = b3DefaultBodyDef();
        object_def.type = b3_dynamicBody;
        object_def.position = {2.0f, 0.0f, 0.0f};
        const auto object = b3CreateBody(world, &object_def);
        auto object_shape = b3DefaultShapeDef();
        object_shape.enableHitEvents = true;
        const auto cube = b3MakeBoxHull(0.4f, 0.4f, 0.4f);
        b3CreateHullShape(object, &object_shape, &cube.base);
        b3Body_SetLinearVelocity(object, {-3.0f, 0.0f, 0.0f});
        bool pushed = false;
        for (int i = 0; i < 90 && !pushed; ++i)
        {
            b3World_Step(world, 1.0f / 60.0f, 2);
            const auto contacts = b3World_GetContactEvents(world);
            for (int j = 0; j < contacts.hitCount; ++j)
            {
                const auto &hit = contacts.hitEvents[j];
                const bool player_a = B3_ID_EQUALS(b3Shape_GetBody(hit.shapeIdA), player);
                const bool player_b = B3_ID_EQUALS(b3Shape_GetBody(hit.shapeIdB), player);
                if (player_a != player_b)
                    pushed = dynamic_player_push(hit.normal.x, hit.normal.z, player_a,
                                                 hit.approachSpeed, 0.0f, 0.0f)[0] < -0.2f;
            }
        }
        b3DestroyWorld(world);
        require(pushed, "a dynamic block hitting the kinematic player should push the player");
    }
}

int main()
{
    try
    {
        test_migration_and_switching();
        test_migration_without_heightmaps();
        test_failed_migration_rolls_back();
        test_maze_persistence();
        test_maze_motion();
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
