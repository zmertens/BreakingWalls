#ifndef DB_MANAGER_H
#define DB_MANAGER_H

#include "sign_data.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

class craft_map;

/// Owns the SQLite connection and a background writer thread.
///
/// Writes to blocks, lights, keys and commits are queued and applied in order by the worker;
/// world selection and deletion wait for that queue. Other operations run on the caller's
/// thread. All connection access is serialized by one mutex. The owner decides the lifetime:
/// call close() (or destroy it) before SDL shuts down.
/// Every method is a no-op returning a neutral value while the manager is not open.
class db_manager final
{
public:
	using block_record = std::tuple<int, int, int, int, int, int>; // p, q, x, y, z, w

	struct maze_record
	{
		int width{};
		int height{};
		std::vector<std::uint8_t> walls;
	};

	struct heightmap_record
	{
		int id{};
		std::string name;
		int side{};
		int max_height{};
		std::vector<std::uint8_t> data; // one byte of elevation per cell
		std::optional<maze_record> maze;
	};

	db_manager();
	~db_manager();
	db_manager(const db_manager &) = delete;
	db_manager &operator=(const db_manager &) = delete;

	/// Opens the connection, creates the schema and starts the worker. Returns false on failure.
	[[nodiscard]] bool open(const char *path) const;
	/// Drains queued writes, commits and closes. Idempotent.
	void close() const;
	[[nodiscard]] bool is_open() const noexcept;

	void commit() const;
	/// Waits until previously queued writes have been applied.
	[[nodiscard]] bool synchronize() const;
	/// Clears the active world's data; blocks until the worker has applied it.
	void flush() const;
	/// Switches the active world after all previously queued writes have completed.
	[[nodiscard]] bool select_world(int id) const;
	[[nodiscard]] int active_world() const;

	/// Key/value player settings (graphics, audio, camera, position, ...).
	using settings_map = std::map<std::string, std::string>;

	/// Writes only the entries whose value differs from what the database already holds (or last
	/// received); returns how many rows were written. Cheap to call often.
	std::size_t save_settings(const settings_map &settings) const;
	/// Reads every stored setting and primes the change-detection cache.
	[[nodiscard]] settings_map load_settings() const;

	void insert_block(int p, int q, int x, int y, int z, int w) const;
	void insert_blocks(const std::vector<block_record> &blocks) const;
	void insert_light(int p, int q, int x, int y, int z, int w) const;
	void set_key(int p, int q, int key) const;
	[[nodiscard]] int get_key(int p, int q) const;

	void insert_sign(int p, int q, int x, int y, int z, int face, const char *text) const;
	void delete_sign(int x, int y, int z, int face) const;
	void delete_signs(int x, int y, int z) const;
	void delete_all_signs() const;

	void load_blocks(craft_map* map, int p, int q) const;
	void load_lights(craft_map *map, int p, int q) const;
	void load_signs(std::vector<sign_data::sign> &list, int p, int q) const;
	[[nodiscard]] std::vector<std::tuple<int, int, int, int>> query_blocks_near_chunks(int center_p, int center_q, int radius) const;

	void insert_preview_blocks(int preview_id, const std::vector<block_record> &blocks) const;
	void load_preview_blocks(craft_map *map, int p, int q, int preview_id) const;
	[[nodiscard]] int get_latest_preview_id() const;
	void commit_latest_preview_to_main() const;
	void flush_all_preview_blocks() const;
	[[nodiscard]] std::vector<block_record> get_all_preview_blocks(int preview_id) const;

	int save_heightmap(const std::string &name, int side, int max_height, const std::vector<std::uint8_t> &data,
	                   const std::optional<maze_record> &maze = std::nullopt);
	[[nodiscard]] std::vector<heightmap_record> load_heightmaps() const;
	[[nodiscard]] bool delete_heightmap(int id) const;

private:
	struct impl;
	std::unique_ptr<impl> m_impl;
};

#endif // DB_MANAGER_H
