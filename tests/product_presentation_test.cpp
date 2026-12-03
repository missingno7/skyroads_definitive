#include "gles3_renderer.hpp"
#include "product_presentation.hpp"
#include "product_scene_mesh.hpp"
#include "roads_archive.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open " + path);
    input.seekg(0, std::ios::end);
    const std::streamoff end = input.tellg();
    input.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(end));
    input.read(
        reinterpret_cast<char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
    if (!input) throw std::runtime_error("cannot read " + path);
    return bytes;
}

class Digest {
public:
    void byte(uint8_t value) {
        value_ ^= value;
        value_ *= UINT64_C(1099511628211);
    }

    void dword(uint32_t value) {
        byte(static_cast<uint8_t>(value));
        byte(static_cast<uint8_t>(value >> 8));
        byte(static_cast<uint8_t>(value >> 16));
        byte(static_cast<uint8_t>(value >> 24));
    }

    void qword(uint64_t value) {
        dword(static_cast<uint32_t>(value));
        dword(static_cast<uint32_t>(value >> 32));
    }

    uint64_t value() const {
        return value_;
    }

private:
    uint64_t value_ = UINT64_C(14695981039346656037);
};

uint32_t float_bits(float value) {
    uint32_t result = 0;
    static_assert(sizeof(result) == sizeof(value), "float size differs");
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

uint64_t mesh_digest(const skyroads::ProductSceneMesh& mesh) {
    Digest digest;
    digest.qword(mesh.identity());
    for (const auto& vertex : mesh.vertices()) {
        digest.dword(float_bits(vertex.x));
        digest.dword(float_bits(vertex.y));
        digest.dword(float_bits(vertex.z));
        digest.dword(vertex.material);
        digest.dword(vertex.face_role);
        digest.dword(vertex.stable_id_low);
        digest.dword(vertex.stable_id_high);
    }
    for (uint32_t index : mesh.indices()) digest.dword(index);
    for (const auto& range : mesh.cell_ranges()) {
        digest.qword(range.stable_id);
        digest.byte(static_cast<uint8_t>(range.structure));
        digest.dword(range.first_index);
        digest.dword(range.index_count);
    }
    return digest.value();
}

template <typename Function>
void expect_failure(Function&& function, const char* label) {
    bool failed = false;
    try {
        function();
    } catch (const std::exception&) {
        failed = true;
    }
    if (!failed) {
        throw std::runtime_error(
            std::string("negative case passed: ") + label);
    }
}

class FakeGles3 final : public skyroads::Gles3Api {
public:
    struct TextureUpload {
        int internal_format = 0;
        int width = 0;
        int height = 0;
        uint32_t format = 0;
        uint32_t type = 0;
    };

    uint32_t create_shader(uint32_t type) override {
        const uint32_t handle = next_handle++;
        shader_types[handle] = type;
        return handle;
    }

    void shader_source(
        uint32_t shader, const char* source) override {
        shader_sources[shader] = source;
    }

    void compile_shader(uint32_t shader) override {
        ++shader_compiles;
        shader_status[shader] = !fail_compile;
    }

    bool shader_compiled(uint32_t shader) const override {
        const auto found = shader_status.find(shader);
        return found != shader_status.end() && found->second;
    }

    std::string shader_log(uint32_t) const override {
        return "fake compile log";
    }

    void delete_shader(uint32_t) override {
        ++deleted_shaders;
    }

    uint32_t create_program() override {
        const uint32_t handle = next_handle++;
        program_status[handle] = false;
        return handle;
    }

    void attach_shader(uint32_t, uint32_t) override {}

    void link_program(uint32_t program) override {
        ++program_links;
        program_status[program] = !fail_link;
    }

    bool program_linked(uint32_t program) const override {
        const auto found = program_status.find(program);
        return found != program_status.end() && found->second;
    }

    std::string program_log(uint32_t) const override {
        return "fake link log";
    }

    void delete_program(uint32_t) override {
        ++deleted_programs;
    }

    void use_program(uint32_t program) override {
        used_programs.push_back(program);
    }

    int uniform_location(
        uint32_t, const char*) override {
        return next_uniform++;
    }

    void uniform_1i(int, int) override {
        ++uniform_ints;
    }

    void uniform_1f(int, float value) override {
        ++uniform_floats;
        if (!std::isfinite(value)) {
            throw std::runtime_error("non-finite float uniform");
        }
    }

    uint32_t create_vertex_array() override {
        ++created_vertex_arrays;
        return next_handle++;
    }

    void delete_vertex_array(uint32_t) override {
        ++deleted_vertex_arrays;
    }

    void bind_vertex_array(uint32_t vao) override {
        bound_vertex_array = vao;
    }

    uint32_t create_buffer() override {
        ++created_buffers;
        return next_handle++;
    }

    void delete_buffer(uint32_t) override {
        ++deleted_buffers;
    }

    void bind_buffer(
        uint32_t target, uint32_t buffer) override {
        bound_buffers[target] = buffer;
    }

    void buffer_data(
        uint32_t, std::size_t bytes,
        const void* data, uint32_t) override {
        if (bytes == 0 || data == nullptr) {
            throw std::runtime_error("empty fake buffer upload");
        }
        buffer_upload_bytes.push_back(bytes);
    }

    void enable_vertex_attrib_array(uint32_t) override {
        ++enabled_attributes;
    }

    void vertex_attrib_pointer(
        uint32_t, int, uint32_t, bool,
        std::size_t, std::size_t) override {
        ++float_attribute_pointers;
    }

    void vertex_attrib_i_pointer(
        uint32_t, int, uint32_t,
        std::size_t, std::size_t) override {
        ++integer_attribute_pointers;
    }

    uint32_t create_texture() override {
        ++created_textures;
        return next_handle++;
    }

    void delete_texture(uint32_t) override {
        ++deleted_textures;
    }

    void active_texture(uint32_t unit) override {
        active_texture_unit = unit;
    }

    void bind_texture(
        uint32_t, uint32_t texture) override {
        bound_texture = texture;
    }

    void texture_parameter_i(
        uint32_t, uint32_t, int) override {
        ++texture_parameters;
    }

    void pixel_store_i(uint32_t, int) override {
        ++pixel_store_calls;
    }

    void texture_image_2d(
        uint32_t, int internal_format,
        int width, int height, uint32_t format,
        uint32_t type, const void* pixels) override {
        if (pixels == nullptr) {
            throw std::runtime_error("null fake texture upload");
        }
        texture_uploads.push_back(
            {internal_format, width, height, format, type});
    }

    void viewport(
        int x, int y, int width, int height) override {
        last_viewport = {x, y, width, height};
        viewports.push_back(last_viewport);
    }

    void clear_color(
        float, float, float, float) override {
        ++clear_color_calls;
    }

    void clear(uint32_t) override {
        ++clear_calls;
    }

    void enable(uint32_t) override {
        ++enable_calls;
    }

    void disable(uint32_t) override {
        ++disable_calls;
    }

    void draw_arrays(
        uint32_t, int, int count) override {
        if (count != 3) {
            throw std::runtime_error(
                "faithful fullscreen triangle differs");
        }
        ++draw_array_calls;
    }

    void draw_elements(
        uint32_t, int count, uint32_t,
        std::size_t) override {
        if (count <= 0) {
            throw std::runtime_error(
                "enhanced draw count is empty");
        }
        ++draw_element_calls;
        last_element_count = count;
    }

    bool fail_compile = false;
    bool fail_link = false;
    uint32_t next_handle = 1;
    int next_uniform = 1;
    int shader_compiles = 0;
    int program_links = 0;
    int deleted_shaders = 0;
    int deleted_programs = 0;
    int created_vertex_arrays = 0;
    int deleted_vertex_arrays = 0;
    int created_buffers = 0;
    int deleted_buffers = 0;
    int created_textures = 0;
    int deleted_textures = 0;
    int enabled_attributes = 0;
    int float_attribute_pointers = 0;
    int integer_attribute_pointers = 0;
    int texture_parameters = 0;
    int pixel_store_calls = 0;
    int uniform_ints = 0;
    int uniform_floats = 0;
    int clear_color_calls = 0;
    int clear_calls = 0;
    int enable_calls = 0;
    int disable_calls = 0;
    int draw_array_calls = 0;
    int draw_element_calls = 0;
    int last_element_count = 0;
    uint32_t bound_vertex_array = 0;
    uint32_t active_texture_unit = 0;
    uint32_t bound_texture = 0;
    std::array<int, 4> last_viewport{};
    std::vector<std::array<int, 4>> viewports;
    std::map<uint32_t, uint32_t> shader_types;
    std::map<uint32_t, std::string> shader_sources;
    std::map<uint32_t, bool> shader_status;
    std::map<uint32_t, bool> program_status;
    std::map<uint32_t, uint32_t> bound_buffers;
    std::vector<uint32_t> used_programs;
    std::vector<std::size_t> buffer_upload_bytes;
    std::vector<TextureUpload> texture_uploads;
};

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: product_presentation_test ROADS.LZS\n";
        return 2;
    }
    try {
        const skyroads::RoadsArchive roads =
            skyroads::RoadsArchive::parse(read_file(argv[1]));
        std::array<std::size_t, 6> structures{};
        std::array<std::size_t, 7> roles{};
        std::size_t meshes = 0;
        std::size_t vertices = 0;
        std::size_t indices = 0;
        Digest aggregate;
        std::shared_ptr<const skyroads::DecodedLevelGeometry>
            first_geometry;
        std::shared_ptr<const skyroads::ProductSceneMesh> first_mesh;
        skyroads::DecodedRoadLevel first_level;
        std::set<uint64_t> mesh_identities;
        std::set<uint32_t> tube_outer_materials;
        std::size_t carved_height_steps = 0;

        for (std::size_t playable = 0;
             playable < skyroads::kPlayableLevelCount;
             ++playable) {
            const skyroads::DecodedRoadLevel level = roads.decode(
                skyroads::road_archive_index_for_playable(playable));
            const auto geometry =
                skyroads::DecodedLevelGeometry::decode(level, playable);
            const auto mesh =
                skyroads::build_product_scene_mesh(geometry);
            const auto rebuilt =
                skyroads::build_product_scene_mesh(geometry);
            if (mesh->identity() != rebuilt->identity() ||
                mesh_digest(*mesh) != mesh_digest(*rebuilt)) {
                throw std::runtime_error(
                    "whole-level mesh is not deterministic");
            }
            if (!first_mesh) {
                first_geometry = geometry;
                first_mesh = mesh;
                first_level = level;
            } else if (mesh->identity() == first_mesh->identity()) {
                throw std::runtime_error(
                    "distinct level mesh identity collided");
            }
            if (!mesh_identities.insert(mesh->identity()).second) {
                throw std::runtime_error(
                    "whole-level mesh identity is not unique");
            }

            for (const auto& range : mesh->cell_ranges()) {
                const std::size_t row =
                    static_cast<std::size_t>(
                        (range.stable_id >> 3) &
                        UINT64_C(0x1FFFFFFFFFFF));
                const std::size_t lane =
                    static_cast<std::size_t>(
                        range.stable_id & UINT64_C(7));
                const auto& cell = geometry->at(row, lane);
                if (range.structure != cell.structure ||
                    range.index_count == 0 ||
                    range.first_index + range.index_count >
                        mesh->indices().size()) {
                    throw std::runtime_error(
                        "mesh cell range differs");
                }
                const bool carved_tunnel =
                    range.structure ==
                        skyroads::RoadStructure::HalfTunnel ||
                    range.structure ==
                        skyroads::RoadStructure::FullTunnel;
                float min_tunnel_z =
                    std::numeric_limits<float>::infinity();
                float max_tunnel_z =
                    -std::numeric_limits<float>::infinity();
                for (std::size_t offset = 0;
                     offset < range.index_count; ++offset) {
                    const uint32_t vertex_index =
                        mesh->indices()[
                            range.first_index + offset];
                    if (vertex_index >= mesh->vertices().size()) {
                        throw std::runtime_error(
                            "mesh index is out of range");
                    }
                    const auto& vertex =
                        mesh->vertices()[vertex_index];
                    const uint64_t vertex_id =
                        static_cast<uint64_t>(
                            vertex.stable_id_low) |
                        (static_cast<uint64_t>(
                             vertex.stable_id_high) << 32);
                    if (vertex_id != cell.stable_id ||
                        vertex.face_role >= roles.size() ||
                        vertex.material > 73u) {
                        throw std::runtime_error(
                            "mesh semantic vertex differs");
                    }
                    if (range.structure ==
                            skyroads::RoadStructure::Tube &&
                        vertex.face_role ==
                            static_cast<uint32_t>(
                                skyroads::RoadFaceRole::RaisedRoof)) {
                        tube_outer_materials.insert(vertex.material);
                    }
                    if (carved_tunnel) {
                        min_tunnel_z = std::min(
                            min_tunnel_z, vertex.z);
                        max_tunnel_z = std::max(
                            max_tunnel_z, vertex.z);
                    }
                }
                if (carved_tunnel) {
                    const float expected_front =
                        static_cast<float>(cell.row) +
                        skyroads::kProductRoadCellDepthOffset;
                    const float expected_back = expected_front + 1.0f;
                    if (std::abs(min_tunnel_z - expected_front) >
                            0.00001f ||
                        std::abs(max_tunnel_z - expected_back) >
                            0.00001f) {
                        throw std::runtime_error(
                            "carved tunnel cell depth differs from "
                            "the common road-cell interval");
                    }
                }
                if (cell.structure ==
                        skyroads::RoadStructure::FullTunnel) {
                    const auto is_half_tunnel = [&](int row) {
                        return row >= 0 &&
                            row < static_cast<int>(geometry->rows()) &&
                            geometry->at(
                                static_cast<std::size_t>(row),
                                cell.lane).structure ==
                                skyroads::RoadStructure::HalfTunnel;
                    };
                    const std::size_t expected_steps =
                        static_cast<std::size_t>(is_half_tunnel(
                            static_cast<int>(cell.row) - 1)) +
                        static_cast<std::size_t>(is_half_tunnel(
                            static_cast<int>(cell.row) + 1));
                    if (expected_steps != 0) {
                        std::size_t raised_front_indices = 0;
                        for (std::size_t offset = 0;
                             offset < range.index_count; ++offset) {
                            const auto& vertex = mesh->vertices()[
                                mesh->indices()[
                                    range.first_index + offset]];
                            if (vertex.face_role ==
                                static_cast<uint32_t>(
                                    skyroads::RoadFaceRole::RaisedFront)) {
                                ++raised_front_indices;
                            }
                        }
                        if (raised_front_indices < expected_steps * 6u) {
                            throw std::runtime_error(
                                "carved tunnel height-step front is missing");
                        }
                        carved_height_steps += expected_steps;
                    }
                }
            }
            for (std::size_t i = 0; i < structures.size(); ++i) {
                structures[i] += mesh->structure_cells()[i];
            }
            for (std::size_t i = 0; i < roles.size(); ++i) {
                roles[i] += mesh->role_faces()[i];
            }
            aggregate.qword(mesh_digest(*mesh));
            ++meshes;
            vertices += mesh->vertices().size();
            indices += mesh->indices().size();
        }
        if (structures !=
                std::array<std::size_t, 6>{
                    10336, 961, 1892, 267, 984, 189}) {
            throw std::runtime_error(
                "mesh structure vocabulary differs");
        }
        for (std::size_t count : roles) {
            if (count == 0) {
                throw std::runtime_error(
                    "mesh face-role coverage is incomplete");
            }
        }
        if (tube_outer_materials !=
                std::set<uint32_t>{68u, 69u, 70u, 71u}) {
            throw std::runtime_error(
                "recovered exposed-tube shade bands differ");
        }
        if (carved_height_steps == 0) {
            throw std::runtime_error(
                "mesh corpus lacks carved tunnel height-step coverage");
        }

        skyroads::GameplayPalette palette{};
        for (std::size_t i = 0; i < palette.size(); ++i) {
            palette[i] = {
                static_cast<uint8_t>(i & 63u),
                static_cast<uint8_t>((i * 3u) & 63u),
                static_cast<uint8_t>((i * 5u) & 63u),
            };
        }
        const skyroads::GameplayConfig config{
            static_cast<uint16_t>(first_level.rows.size()),
            first_level.config.gravity,
            first_level.config.oxygen_time,
            first_level.config.fuel_distance,
            true,
        };
        const skyroads::GameplaySceneBuilder scene_builder(
            first_geometry, palette, config);
        skyroads::GameplayState previous_state =
            skyroads::initial_gameplay_state(config);
        skyroads::GameplayPersistent previous_persistent{};
        previous_state.position = {
            UINT32_C(10) << 16,
            UINT16_C(0x8000),
            skyroads::kGameplayGround,
        };
        previous_state.forward_velocity = 1200;
        const skyroads::GameplayScene previous =
            scene_builder.build(
                previous_state, previous_persistent, 100);
        skyroads::GameplayState current_state = previous_state;
        current_state.position.x += UINT32_C(0x8000);
        current_state.position.y += UINT16_C(0x1700);
        current_state.position.z += UINT16_C(0x0800);
        current_state.forward_velocity = 3600;
        current_state.steering_angle = -12;
        current_state.vertical_velocity = 80;
        current_state.fuel = 1234;
        current_state.crash = skyroads::CrashType::FuelOut;
        skyroads::GameplayPersistent current_persistent{};
        current_persistent.on_ground = 0;
        const skyroads::GameplayScene current =
            scene_builder.build(
                current_state,
                current_persistent,
                101,
                {32768, 1, true});

        const uint64_t topology_before =
            mesh_digest(*first_mesh);
        const skyroads::ProductViewportRequest widescreen_request{
            1920, 1080,
            skyroads::ProductPresentationMode::EnhancedGeometry,
            skyroads::ProductPixelAspect::VgaCorrected4x3,
            true,
        };
        const auto packet =
            skyroads::make_product_presentation_packet(
                first_mesh,
                previous,
                current,
                0.5,
                widescreen_request);
        if (packet.mesh.get() != first_mesh.get() ||
            packet.sample.forward_row != 10.25 ||
            packet.sample.forward_velocity != 2400.0 ||
            packet.sample.discrete_ship.crash !=
                skyroads::CrashType::FuelOut ||
            packet.sample.hud.fuel != 1234 ||
            packet.sample.previous_tick != 100 ||
            packet.sample.current_tick != 101 ||
            packet.sample.alpha != 0.5 ||
            mesh_digest(*first_mesh) != topology_before) {
            throw std::runtime_error(
                "presentation tween isolation differs");
        }
        const auto projected = skyroads::project_product_point(
            packet.projection, 0.0f, 0.0f,
            packet.projection.camera_track);
        if (std::abs(projected.logical_x - 160.0f) > 0.0001f ||
            std::abs(projected.logical_y - 102.32f) > 0.03f ||
            std::abs(packet.projection.central_x_scale - 0.75f) >
                0.0001f) {
            throw std::runtime_error(
                "recovered TREKDAT projection calibration differs");
        }
        const auto packet_camera_moved =
            skyroads::make_product_presentation_packet(
                first_mesh,
                previous,
                current,
                0.9,
                widescreen_request);
        if (packet_camera_moved.mesh->identity() !=
                packet.mesh->identity() ||
            mesh_digest(*packet_camera_moved.mesh) != topology_before ||
            packet_camera_moved.projection.camera_track ==
                packet.projection.camera_track) {
            throw std::runtime_error(
                "camera motion changed topology or not presentation");
        }
        const auto contract =
            skyroads::product_interpolation_contract();
        if (contract.camera_position !=
                skyroads::ProductFieldInterpolation::LinearContinuous ||
            contract.velocity !=
                skyroads::ProductFieldInterpolation::LinearContinuous ||
            contract.palette !=
                skyroads::ProductFieldInterpolation::CurrentTickDiscrete ||
            contract.hud !=
                skyroads::ProductFieldInterpolation::CurrentTickDiscrete ||
            contract.crash_and_transition !=
                skyroads::ProductFieldInterpolation::CurrentTickDiscrete) {
            throw std::runtime_error(
                "presentation interpolation contract differs");
        }

        const auto faithful_4x3 =
            skyroads::make_product_viewport_layout(
                {1920, 1080,
                 skyroads::ProductPresentationMode::FaithfulIndexed,
                 skyroads::ProductPixelAspect::VgaCorrected4x3,
                 true});
        const auto enhanced_4x3 =
            skyroads::make_product_viewport_layout(
                widescreen_request);
        const auto enhanced_center =
            skyroads::make_product_viewport_layout(
                {1920, 1080,
                 skyroads::ProductPresentationMode::EnhancedGeometry,
                 skyroads::ProductPixelAspect::VgaCorrected4x3,
                 false});
        const auto square_pixels =
            skyroads::make_product_viewport_layout(
                {1920, 1080,
                 skyroads::ProductPresentationMode::FaithfulIndexed,
                 skyroads::ProductPixelAspect::Square,
                 false});
        const auto portrait =
            skyroads::make_product_viewport_layout(
                {800, 1200,
                 skyroads::ProductPresentationMode::EnhancedGeometry,
                 skyroads::ProductPixelAspect::VgaCorrected4x3,
                 true});
        const bool enhanced_original_compatibility =
            skyroads::product_uses_faithful_indexed_compatibility(
                {320, 200,
                 skyroads::ProductPresentationMode::EnhancedGeometry,
                 skyroads::ProductPixelAspect::VgaCorrected4x3,
                 false});
        const bool enhanced_scaled_compatibility =
            skyroads::product_uses_faithful_indexed_compatibility(
                {640, 400,
                 skyroads::ProductPresentationMode::EnhancedGeometry,
                 skyroads::ProductPixelAspect::VgaCorrected4x3,
                 false});
        if (faithful_4x3.content.x != 240 ||
            faithful_4x3.content.width != 1440 ||
            faithful_4x3.content.height != 1080 ||
            faithful_4x3.uses_extended_sides ||
            enhanced_4x3.content.width != 1920 ||
            enhanced_4x3.central_logical.x != 240 ||
            !enhanced_4x3.uses_extended_sides ||
            enhanced_center.content.width != 1440 ||
            enhanced_center.uses_extended_sides ||
            square_pixels.content.x != 96 ||
            square_pixels.content.width != 1728 ||
            portrait.content.x != 0 ||
            portrait.content.y != 300 ||
            portrait.content.width != 800 ||
            portrait.content.height != 600 ||
            portrait.uses_extended_sides ||
            !enhanced_original_compatibility ||
            enhanced_scaled_compatibility) {
            throw std::runtime_error(
                "product viewport policy differs");
        }

        if (!skyroads::validate_gles3_shader_source(
                skyroads::Gles3Renderer::faithful_vertex_shader(),
                false) ||
            !skyroads::validate_gles3_shader_source(
                skyroads::Gles3Renderer::faithful_fragment_shader(),
                true) ||
            !skyroads::validate_gles3_shader_source(
                skyroads::Gles3Renderer::enhanced_vertex_shader(),
                false) ||
            !skyroads::validate_gles3_shader_source(
                skyroads::Gles3Renderer::enhanced_fragment_shader(),
                true) ||
            skyroads::validate_gles3_shader_source(
                "#version 330 core\nvoid main(){}", false) ||
            skyroads::validate_gles3_shader_source(
                "#version 300 es\nprecision highp float;\n"
                "void main(){gl_FragColor=vec4(1);}",
                true)) {
            throw std::runtime_error(
                "GLES shader profile validation differs");
        }

        FakeGles3 api;
        skyroads::Gles3Renderer renderer;
        renderer.create_context_resources(api);
        if (!renderer.ready() ||
            renderer.context_generation() != 1 ||
            // Five programs of two shaders each: the faithful, enhanced
            // and ship programs of gameplay, the launcher/editor RGBA
            // canvas program (and its texture) and the CRT pass.
            api.shader_compiles != 10 ||
            api.program_links != 5 ||
            api.deleted_shaders != 10 ||
            api.created_vertex_arrays != 1 ||
            api.created_buffers != 2 ||
            // The canvas and the palette; each layer's texture is made
            // when the layer is first drawn.
            api.created_textures != 2 ||
            api.texture_parameters != 8) {
            throw std::runtime_error(
                "GLES creation lifecycle differs");
        }
        if (!renderer.upload_scene_mesh(api, *first_mesh) ||
            renderer.upload_scene_mesh(api, *first_mesh) ||
            renderer.mesh_upload_count() != 1 ||
            api.buffer_upload_bytes.size() != 2 ||
            api.enabled_attributes != 3 ||
            api.float_attribute_pointers != 1 ||
            api.integer_attribute_pointers != 2) {
            throw std::runtime_error(
                "stable GLES mesh upload differs");
        }
        skyroads::ProductEnhancedRasterLayers raster_layers;
        raster_layers.ship_visible = true;
        raster_layers.ship_pixels[0] = 72;
        raster_layers.shadow_visible = true;
        raster_layers.shadow_pixels[0] = 1;
        raster_layers.previous_ship_x = 80.0f;
        raster_layers.previous_ship_y = 120.0f;
        raster_layers.current_ship_x = 88.0f;
        raster_layers.current_ship_y = 116.0f;
        raster_layers.previous_shadow_x = 80.0f;
        raster_layers.previous_shadow_y = 128.0f;
        raster_layers.current_shadow_x = 88.0f;
        raster_layers.current_shadow_y = 128.0f;
        const auto tweened_ship =
            raster_layers.interpolated_ship_position(0.25f);
        if (std::abs(tweened_ship.first - 82.0f) > 0.00001f ||
            std::abs(tweened_ship.second - 119.0f) > 0.00001f) {
            throw std::runtime_error(
                "native CARS billboard tween differs");
        }
        const auto tweened_shadow =
            raster_layers.interpolated_shadow_position(0.25f);
        if (std::abs(tweened_shadow.first - 82.0f) > 0.00001f ||
            std::abs(tweened_shadow.second - 128.0f) > 0.00001f) {
            throw std::runtime_error(
                "native shadow billboard tween differs");
        }
        const auto billboard =
            skyroads::product_billboard_viewport(
                packet.viewport.central_logical,
                84.0f, 118.0f,
                skyroads::kFaithfulCarWidth,
                skyroads::kFaithfulCarHeight);
        if (billboard.x != 618 || billboard.y != 313 ||
            billboard.width != 131 || billboard.height != 130) {
            throw std::runtime_error(
                "top-down ship billboard conversion differs");
        }
        const auto left_extension =
            skyroads::product_billboard_viewport(
                packet.viewport.central_logical,
                -10.0f, 50.0f,
                skyroads::kFaithfulCarWidth,
                skyroads::kFaithfulCarHeight);
        const auto right_extension =
            skyroads::product_billboard_viewport(
                packet.viewport.central_logical,
                328.0f, 0.0f,
                skyroads::kFaithfulCarWidth,
                skyroads::kFaithfulCarHeight);
        const auto top_edge =
            skyroads::product_billboard_viewport(
                packet.viewport.central_logical,
                160.0f, 0.0f,
                skyroads::kFaithfulCarWidth,
                skyroads::kFaithfulCarHeight);
        const auto partly_above =
            skyroads::product_billboard_viewport(
                packet.viewport.central_logical,
                160.0f, -12.0f,
                skyroads::kFaithfulCarWidth,
                skyroads::kFaithfulCarHeight);
        if (left_extension.x >= packet.viewport.central_logical.x ||
            left_extension.x < packet.viewport.output.x ||
            right_extension.x <=
                packet.viewport.central_logical.x +
                    packet.viewport.central_logical.width ||
            right_extension.x + right_extension.width >
                packet.viewport.output.width ||
            top_edge.y + top_edge.height !=
                packet.viewport.central_logical.height ||
            partly_above.y >=
                packet.viewport.central_logical.height ||
            partly_above.y + partly_above.height <=
                packet.viewport.central_logical.height) {
            throw std::runtime_error(
                "widescreen/offscreen billboard clipping differs");
        }
        renderer.draw_enhanced(api, packet, raster_layers);
        const std::size_t first_frame_uploads = api.texture_uploads.size();
        renderer.draw_enhanced(
            api, packet_camera_moved, raster_layers);
        // Layers change with game ticks, frames come at the display's rate:
        // the same layers again upload nothing.
        if (api.texture_uploads.size() != first_frame_uploads) {
            throw std::runtime_error("unchanged layers were uploaded again");
        }
        if (renderer.mesh_upload_count() != 1 ||
            api.buffer_upload_bytes.size() != 2 ||
            api.draw_element_calls != 2 ||
            api.draw_array_calls != 6 ||
            api.last_element_count !=
                static_cast<int>(first_mesh->indices().size()) ||
            // +4: one optional-CRT strength uniform per indexed layer draw;
            // +4: one source-width uniform per indexed layer draw.
            api.uniform_floats != 52 ||
            api.last_viewport[2] != 1920 ||
            api.last_viewport[3] != 1080) {
            throw std::runtime_error(
                "enhanced GLES draw policy differs: arrays=" +
                std::to_string(api.draw_array_calls) +
                " floats=" + std::to_string(api.uniform_floats) +
                " uploads=" +
                std::to_string(api.texture_uploads.size()));
        }

        skyroads::IndexedFrame indexed{};
        for (std::size_t i = 0; i < indexed.size(); ++i) {
            indexed[i] = static_cast<uint8_t>(i);
        }
        const std::size_t before_faithful = api.texture_uploads.size();
        renderer.draw_faithful_indexed(
            api, indexed, palette, faithful_4x3);
        const std::size_t faithful_uploads = api.texture_uploads.size() - before_faithful;
        if (api.draw_array_calls != 7 ||
            faithful_uploads < 1 || faithful_uploads > 2 ||
            api.texture_uploads.back().internal_format !=
                skyroads::gles3::kR8ui ||
            api.texture_uploads.back().width != 320 ||
            api.texture_uploads.back().height != 200 ||
            api.texture_uploads.back().format !=
                skyroads::gles3::kRedInteger ||
            api.last_viewport[0] != 240 ||
            api.last_viewport[2] != 1440) {
            throw std::runtime_error(
                "faithful indexed GLES path differs");
        }
        // The same picture again: nothing to upload.
        renderer.draw_faithful_indexed(api, indexed, palette, faithful_4x3);
        if (api.texture_uploads.size() != before_faithful + faithful_uploads) {
            throw std::runtime_error("an unchanged faithful picture was uploaded again");
        }
        skyroads::GameplayPalette invalid_palette = palette;
        invalid_palette[2].red = 64;
        expect_failure(
            [&] {
                renderer.draw_faithful_indexed(
                    api, indexed, invalid_palette, faithful_4x3);
            },
            "invalid DAC palette");

        const int deletes_before_loss =
            api.deleted_programs +
            api.deleted_buffers +
            api.deleted_textures +
            api.deleted_vertex_arrays;
        renderer.abandon_lost_context();
        if (renderer.ready() ||
            api.deleted_programs +
                api.deleted_buffers +
                api.deleted_textures +
                api.deleted_vertex_arrays !=
                    deletes_before_loss) {
            throw std::runtime_error(
                "lost-context abandonment differs");
        }
        renderer.create_context_resources(api);
        if (renderer.context_generation() != 2 ||
            !renderer.upload_scene_mesh(api, *first_mesh) ||
            renderer.mesh_upload_count() != 2) {
            throw std::runtime_error(
                "context recreation did not re-upload mesh");
        }
        renderer.destroy_context_resources(api);
        if (renderer.ready() ||
            api.deleted_programs != 5 ||
            api.deleted_buffers != 2 ||
            api.deleted_textures != 2 ||  // canvas, palette (no layer drawn since)
            api.deleted_vertex_arrays != 1) {
            // Only the second generation can be deleted: the first was lost.
            throw std::runtime_error(
                "orderly GLES destruction differs");
        }

        FakeGles3 failing_api;
        failing_api.fail_compile = true;
        skyroads::Gles3Renderer failing_renderer;
        expect_failure(
            [&] {
                failing_renderer.create_context_resources(
                    failing_api);
            },
            "shader compile failure");
        if (failing_renderer.ready()) {
            throw std::runtime_error(
                "failed GLES creation stayed ready");
        }

        expect_failure(
            [&] {
                (void)skyroads::make_product_viewport_layout(
                    {0, 600,
                     skyroads::ProductPresentationMode::FaithfulIndexed,
                     skyroads::ProductPixelAspect::Square,
                     false});
            },
            "zero viewport");
        expect_failure(
            [&] {
                const auto other_geometry =
                    skyroads::DecodedLevelGeometry::decode(
                        roads.decode(2), 1);
                const skyroads::GameplaySceneBuilder other_builder(
                    other_geometry, palette, config);
                const auto other_scene = other_builder.build(
                    current_state, current_persistent, 101);
                (void)skyroads::make_product_presentation_packet(
                    first_mesh,
                    previous,
                    other_scene,
                    0.5,
                    widescreen_request);
            },
            "mesh scene mismatch");
        expect_failure(
            [&] {
                (void)skyroads::build_product_scene_mesh(nullptr);
            },
            "null geometry");

        std::cout
            << "PASS product-presentation"
            << " meshes=" << meshes
            << " vertices=" << vertices
            << " indices=" << indices
            << " structures="
            << structures[0] << "," << structures[1] << ","
            << structures[2] << "," << structures[3] << ","
            << structures[4] << "," << structures[5]
            << " roles="
            << roles[0] << "," << roles[1] << ","
            << roles[2] << "," << roles[3] << ","
            << roles[4] << "," << roles[5] << ","
            << roles[6]
            << " mesh_digest=" << std::hex
            << aggregate.value() << std::dec
            << " mesh_uploads=" << renderer.mesh_upload_count()
            << " contexts=" << renderer.context_generation()
            << " shader_compiles=" << api.shader_compiles
            << " viewport=1920x1080+central1440"
            << " tween=continuous/discrete"
            << " faithful_indexed=yes"
            << " negative_cases=5"
            << " detached=yes\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr
            << "FAIL product-presentation: "
            << error.what() << "\n";
        return 1;
    }
}
