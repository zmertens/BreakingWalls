#ifndef RESOURCE_MANAGER_H
#define RESOURCE_MANAGER_H

#include <cassert>
#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include <dearimgui/imgui.h>

struct SDL_Window;

template <typename Resource, typename Identifier>
class resource_manager
{
public:
    void load(SDL_Window *window, Identifier id, std::string_view filename);

    // Load resource from raw memory data
    void load(Identifier id, unsigned int w, unsigned int h, const std::uint8_t *data, std::uint32_t channel_offset = 0);

    void load(Identifier id, std::string_view filename, std::uint32_t channel_offset = 0);

    void load(Identifier id, std::string_view v, std::string_view f);

    void load(Identifier id,
              std::uint32_t blur_program, std::uint32_t composite_program,
              std::uint32_t depth_field_program, std::uint32_t glass_resolve_program,
              std::uint32_t width, std::uint32_t height,
              bool depth_effects = false);

    template <typename Parameter1, typename Parameter2, typename PixelSize = float>
    void load(Identifier id, const Parameter1 &param1, const Parameter2 &param2, const PixelSize &pixelSize);

    // Load sound effect
    void load(Identifier id, std::string_view filename, float offset, float pitch, float volume, bool loop = false);

    // Load a default-constructed resource
    void load(Identifier id);

    Resource &get(Identifier id);
    const Resource &get(Identifier id) const;

    void clear() noexcept
    {
        m_resources_map.clear();
    }

    [[nodiscard]] bool is_empty() const noexcept { return m_resources_map.empty(); }

private:
    void insert_resource(Identifier id, std::shared_ptr<Resource> resource);
    std::map<Identifier, std::shared_ptr<Resource>> m_resources_map;
};

template <typename Resource, typename Identifier>
void resource_manager<Resource, Identifier>::load(SDL_Window *window, Identifier id, std::string_view filename)
{
    // Create and load resource
    auto resource = std::make_unique<Resource>();

    if (!resource->load_bmp_icon(window, filename))
    {
        throw std::runtime_error("resource_manager::load - Failed to load " + std::string(filename));
    }

    // If loading successful, insert resource to map
    insert_resource(id, std::shared_ptr<Resource>(resource.release()));
}

template <typename Resource, typename Identifier>
void resource_manager<Resource, Identifier>::load(Identifier id, unsigned int w, unsigned int h,
                                                  const std::uint8_t *data, std::uint32_t channel_offset)
{
    // Create and load resource
    auto resource = std::make_unique<Resource>();

    if (!resource->load_from_memory(data, w, h, channel_offset))
    {
        throw std::runtime_error("resource_manager::load - Failed to load data to memory");
    }

    // If loading successful, insert resource to map
    insert_resource(id, std::shared_ptr<Resource>(resource.release()));
}

template <typename Resource, typename Identifier>
void resource_manager<Resource, Identifier>::load(Identifier id, std::string_view filename, std::uint32_t channel_offset)
{
    // Create and load resource
    auto resource = std::make_unique<Resource>();

    if (!resource->load_from_file(filename, channel_offset))
    {
        throw std::runtime_error("resource_manager::load - Failed to load " + std::string(filename));
    }

    // If loading successful, insert resource to map
    insert_resource(id, std::shared_ptr<Resource>(resource.release()));
}

template <typename Resource, typename Identifier>
void resource_manager<Resource, Identifier>::load(Identifier id, std::string_view v, std::string_view f)
{
    // Create and load resource
    auto resource = std::make_unique<Resource>();

    if (!resource->load_program(v, f))
    {
        throw std::runtime_error("resource_manager::load - Failed to load " + std::string(v) + " and " + std::string(f));
    }

    // If loading successful, insert resource to map
    insert_resource(id, std::shared_ptr<Resource>(resource.release()));
}

template <typename Resource, typename Identifier>
void resource_manager<Resource, Identifier>::load(Identifier id,
                                                  std::uint32_t blur_program, std::uint32_t composite_program,
                                                  std::uint32_t depth_field_program, std::uint32_t glass_resolve_program,
                                                  std::uint32_t width, std::uint32_t height,
                                                  bool depth_effects)
{
    auto resource = std::make_unique<Resource>();
    if (!resource->init(blur_program, composite_program, depth_field_program, glass_resolve_program, width, height, depth_effects))
    {
        throw std::runtime_error("resource_manager::load - Failed to initialize bloom pass");
    }
    insert_resource(id, std::shared_ptr<Resource>(resource.release()));
}

template <typename Resource, typename Identifier>
template <typename Parameter1, typename Parameter2, typename PixelSize>
void resource_manager<Resource, Identifier>::load(Identifier id, const Parameter1 &param1, const Parameter2 &param2, const PixelSize &pixelSize)
{
    auto resource = std::make_unique<Resource>();
    if (!resource->loadFromMemoryCompressedTTF(param1, param2, pixelSize))
    {
        throw std::runtime_error("resource_manager::load - Failed to load font from memory");
    }

    insert_resource(id, std::shared_ptr<Resource>(resource.release()));
}

// Load sound effect
template <typename Resource, typename Identifier>
void resource_manager<Resource, Identifier>::load(Identifier id, std::string_view filename, float offset, float pitch, float volume, bool loop)
{
    auto resource = Resource::instance();
    if (!resource->load_from_file(id, filename, offset, pitch, volume, loop))
    {
        throw std::runtime_error("Failed to load sound from " + std::string(filename));
    }
    insert_resource(id, std::move(resource));
}

template <typename Resource, typename Identifier>
void resource_manager<Resource, Identifier>::load(Identifier id)
{
    insert_resource(id, std::make_shared<Resource>());
}

template <typename Resource, typename Identifier>
Resource &resource_manager<Resource, Identifier>::get(Identifier id)
{
    auto found = m_resources_map.find(id);
    assert(found != m_resources_map.cend());

    return *found->second;
}

template <typename Resource, typename Identifier>
const Resource &resource_manager<Resource, Identifier>::get(Identifier id) const
{
    auto found = m_resources_map.find(id);
    assert(found != m_resources_map.cend());

    return *found->second;
}

template <typename Resource, typename Identifier>
void resource_manager<Resource, Identifier>::insert_resource(Identifier id, std::shared_ptr<Resource> resource)
{
    // Insert and check success
    [[maybe_unused]] const auto inserted = m_resources_map.insert(std::make_pair(id, std::move(resource)));
    assert(inserted.second);
}

#endif // RESOURCE_MANAGER_H
