add_executable(artifact_exporter_tests
    artifact_exporter_tests.cpp
    ${CMAKE_SOURCE_DIR}/Voxels/artifact_exporter.cpp)
target_include_directories(artifact_exporter_tests PRIVATE ${CMAKE_SOURCE_DIR}/Voxels)
target_link_libraries(artifact_exporter_tests PRIVATE SDL3::SDL3)

add_executable(tickerbox_tests
    tickerbox_tests.cpp
    ${CMAKE_SOURCE_DIR}/Voxels/tickerbox.cpp)
target_include_directories(tickerbox_tests PRIVATE ${CMAKE_SOURCE_DIR}/Voxels)

add_executable(world_persistence_tests
    world_persistence_tests.cpp
    ${CMAKE_SOURCE_DIR}/Voxels/db_manager.cpp
    ${CMAKE_SOURCE_DIR}/Voxels/craft_map.cpp
    ${CMAKE_SOURCE_DIR}/Voxels/heightmap.cpp
    ${CMAKE_SOURCE_DIR}/Voxels/maze_motion.cpp
    ${CMAKE_SOURCE_DIR}/Voxels/sign_data.cpp
    ${CMAKE_SOURCE_DIR}/Extlibs/sqlite/sqlite3.c
    ${CMAKE_SOURCE_DIR}/Extlibs/noise/noise.c)
target_include_directories(world_persistence_tests PRIVATE ${CMAKE_SOURCE_DIR}/Voxels ${CMAKE_SOURCE_DIR}/Extlibs)
target_link_libraries(world_persistence_tests PRIVATE SDL3::SDL3 MazeBuilder::MazeBuilder bvh box3d::box3d)

add_executable(voxel_collision_tests
    voxel_collision_tests.cpp
    ${CMAKE_SOURCE_DIR}/Voxels/voxel_collision.cpp
    ${CMAKE_SOURCE_DIR}/Voxels/craft_map.cpp
    ${CMAKE_SOURCE_DIR}/Voxels/item.cpp)
target_include_directories(voxel_collision_tests PRIVATE ${CMAKE_SOURCE_DIR}/Voxels)
target_link_libraries(voxel_collision_tests PRIVATE SDL3::SDL3 box3d::box3d)

add_test(NAME artifact_exporter COMMAND artifact_exporter_tests)
add_test(NAME tickerbox COMMAND tickerbox_tests)
add_test(NAME world_persistence COMMAND world_persistence_tests)
add_test(NAME voxel_collision COMMAND voxel_collision_tests)
set_tests_properties(artifact_exporter PROPERTIES TIMEOUT 20)
set_tests_properties(world_persistence PROPERTIES TIMEOUT 20)
