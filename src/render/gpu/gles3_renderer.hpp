// OpenGL ES 3.0 presentation backend with an injectable API boundary.
//
// Keeping the API calls behind Gles3Api makes resource ownership and context
// loss testable without a windowing system.  A platform shell supplies the
// concrete dispatch; gameplay, meshes, and presentation packets never see GL
// handles.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <string>
#include <vector>

#include "faithful_video.hpp"
#include "gameplay_visual_assets.hpp"
#include "product_presentation.hpp"

namespace skyroads {

namespace gles3 {
inline constexpr uint32_t kVertexShader = 0x8B31;
inline constexpr uint32_t kFragmentShader = 0x8B30;
inline constexpr uint32_t kArrayBuffer = 0x8892;
inline constexpr uint32_t kElementArrayBuffer = 0x8893;
inline constexpr uint32_t kStaticDraw = 0x88E4;
inline constexpr uint32_t kFloat = 0x1406;
inline constexpr uint32_t kUnsignedByte = 0x1401;
inline constexpr uint32_t kUnsignedInt = 0x1405;
inline constexpr uint32_t kTriangles = 0x0004;
inline constexpr uint32_t kTexture0 = 0x84C0;
inline constexpr uint32_t kTexture2d = 0x0DE1;
inline constexpr uint32_t kTextureMinFilter = 0x2801;
inline constexpr uint32_t kTextureMagFilter = 0x2800;
inline constexpr uint32_t kTextureWrapS = 0x2802;
inline constexpr uint32_t kTextureWrapT = 0x2803;
inline constexpr int kNearest = 0x2600;
inline constexpr int kClampToEdge = 0x812F;
inline constexpr int kR8ui = 0x8232;
inline constexpr uint32_t kRedInteger = 0x8D94;
inline constexpr int kRgb8 = 0x8051;
inline constexpr uint32_t kRgb = 0x1907;
inline constexpr int kRgba8 = 0x8058;
inline constexpr uint32_t kRgba = 0x1908;
inline constexpr int kLinear = 0x2601;
inline constexpr uint32_t kUnpackAlignment = 0x0CF5;
inline constexpr uint32_t kColorBufferBit = 0x00004000;
inline constexpr uint32_t kDepthBufferBit = 0x00000100;
inline constexpr uint32_t kDepthTest = 0x0B71;
inline constexpr uint32_t kScissorTest = 0x0C11;
} // namespace gles3

class Gles3Api {
public:
    virtual ~Gles3Api() = default;

    virtual uint32_t create_shader(uint32_t type) = 0;
    virtual void shader_source(
        uint32_t shader, const char* source) = 0;
    virtual void compile_shader(uint32_t shader) = 0;
    virtual bool shader_compiled(uint32_t shader) const = 0;
    virtual std::string shader_log(uint32_t shader) const = 0;
    virtual void delete_shader(uint32_t shader) = 0;

    virtual uint32_t create_program() = 0;
    virtual void attach_shader(
        uint32_t program, uint32_t shader) = 0;
    virtual void link_program(uint32_t program) = 0;
    virtual bool program_linked(uint32_t program) const = 0;
    virtual std::string program_log(uint32_t program) const = 0;
    virtual void delete_program(uint32_t program) = 0;
    virtual void use_program(uint32_t program) = 0;
    virtual int uniform_location(
        uint32_t program, const char* name) = 0;
    virtual void uniform_1i(int location, int value) = 0;
    virtual void uniform_1f(int location, float value) = 0;

    virtual uint32_t create_vertex_array() = 0;
    virtual void delete_vertex_array(uint32_t vao) = 0;
    virtual void bind_vertex_array(uint32_t vao) = 0;
    virtual uint32_t create_buffer() = 0;
    virtual void delete_buffer(uint32_t buffer) = 0;
    virtual void bind_buffer(
        uint32_t target, uint32_t buffer) = 0;
    virtual void buffer_data(
        uint32_t target, std::size_t bytes,
        const void* data, uint32_t usage) = 0;
    virtual void enable_vertex_attrib_array(uint32_t index) = 0;
    virtual void vertex_attrib_pointer(
        uint32_t index, int components, uint32_t type,
        bool normalized, std::size_t stride,
        std::size_t offset) = 0;
    virtual void vertex_attrib_i_pointer(
        uint32_t index, int components, uint32_t type,
        std::size_t stride, std::size_t offset) = 0;

    virtual uint32_t create_texture() = 0;
    virtual void delete_texture(uint32_t texture) = 0;
    virtual void active_texture(uint32_t unit) = 0;
    virtual void bind_texture(
        uint32_t target, uint32_t texture) = 0;
    virtual void texture_parameter_i(
        uint32_t target, uint32_t name, int value) = 0;
    virtual void pixel_store_i(uint32_t name, int value) = 0;
    virtual void texture_image_2d(
        uint32_t target, int internal_format,
        int width, int height, uint32_t format,
        uint32_t type, const void* pixels) = 0;

    virtual void viewport(
        int x, int y, int width, int height) = 0;
    // Optional; used to confine an enhanced draw to an editor preview.
    virtual void scissor(int x, int y, int width, int height) {
        (void)x; (void)y; (void)width; (void)height;
    }
    // Optional; draws over what is there with premultiplied alpha (the
    // editor's overlay: outlines and a see-through brush ghost).
    virtual void blend_premultiplied(bool on) { (void)on; }
    // Optional; multiplies what is there by twice the drawn colour (the CRT
    // pass over a finished enhanced picture).
    virtual void blend_multiply_2x(bool on) { (void)on; }
    virtual void clear_color(
        float red, float green, float blue, float alpha) = 0;
    virtual void clear(uint32_t mask) = 0;
    virtual void enable(uint32_t capability) = 0;
    virtual void disable(uint32_t capability) = 0;
    virtual void draw_arrays(
        uint32_t mode, int first, int count) = 0;
    virtual void draw_elements(
        uint32_t mode, int count, uint32_t type,
        std::size_t offset) = 0;
};

bool validate_gles3_shader_source(
    const std::string& source, bool fragment);

// The cockpit for widescreen: the original dashboard centred in a wider
// layer whose sides are generated extensions (dashboard_extension.hpp).
// width x 200 like the faithful frame; only rows 129..199 are used.
struct WideCockpit {
    int width = 0;
    std::vector<uint8_t> indices;  // global palette indices
    std::vector<uint8_t> mask;     // 1 where the cockpit is drawn
};

// Target-derived indexed assets composited around the continuous native mesh.
struct ProductEnhancedRasterLayers {
    IndexedFrame background{};
    // When set, the 320x138 world picture is scaled uniformly to cover the
    // whole viewport (top aligned, cropped) instead of the original
    // central placement with mirrored widescreen extensions. Editor preview.
    bool background_fill = false;
    IndexedFrame foreground{};
    IndexedFrame cockpit_mask{};
    // When set, wide views show this cockpit at the sides instead of a
    // mirrored copy of the original; the live centre comes from foreground.
    std::shared_ptr<const WideCockpit> wide_cockpit;
    // Optional host diagnostics are kept out of the mirrored widescreen HUD
    // pass and drawn once in the stable central logical viewport.
    IndexedFrame overlay_mask{};
    bool overlay_visible = false;
    // CARS.LZS is a column-major 29x24 indexed sprite.  Keep it as that
    // compact native payload: it must not be repacked into a 320x200
    // framebuffer layer merely to position it.
    std::array<uint8_t, kFaithfulCarBytes> ship_pixels{};
    bool ship_visible = false;
    // The original shadow is a compact stencil that darkens native geometry.
    // It must not sample the already-composited faithful framebuffer.
    std::array<uint8_t, kFaithfulShadowBytes> shadow_pixels{};
    bool shadow_visible = false;
    float previous_ship_x = 0.0f;
    float previous_ship_y = 0.0f;
    float current_ship_x = 0.0f;
    float current_ship_y = 0.0f;
    float previous_shadow_x = 0.0f;
    float previous_shadow_y = 0.0f;
    float current_shadow_x = 0.0f;
    float current_shadow_y = 0.0f;
    std::pair<float, float> interpolated_ship_position(
        float alpha) const {
        if (alpha < 0.0f) alpha = 0.0f;
        if (alpha > 1.0f) alpha = 1.0f;
        return {
            previous_ship_x +
                (current_ship_x - previous_ship_x) * alpha,
            previous_ship_y +
                (current_ship_y - previous_ship_y) * alpha,
        };
    }
    // A ghost run's ship (GhostRun): the native sprite of its own pose,
    // stippled, at its own distance through the recovered lens. x/y are
    // the sprite's top-left in logical 320x200 pixels, scale its size
    // against the player's ship, depth its camera depth in road rows.
    struct GhostBillboard {
        float x = 0.0f;
        float y = 0.0f;
        float scale = 1.0f;
        float depth = 0.0f;
    };
    std::array<uint8_t, kFaithfulCarBytes> ghost_pixels{};
    bool ghost_visible = false;
    GhostBillboard previous_ghost{};
    GhostBillboard current_ghost{};
    GhostBillboard interpolated_ghost(float alpha) const {
        if (alpha < 0.0f) alpha = 0.0f;
        if (alpha > 1.0f) alpha = 1.0f;
        const auto mix = [&](float a, float b) { return a + (b - a) * alpha; };
        return {mix(previous_ghost.x, current_ghost.x), mix(previous_ghost.y, current_ghost.y),
                mix(previous_ghost.scale, current_ghost.scale), mix(previous_ghost.depth, current_ghost.depth)};
    }
    std::pair<float, float> interpolated_shadow_position(
        float alpha) const {
        if (alpha < 0.0f) alpha = 0.0f;
        if (alpha > 1.0f) alpha = 1.0f;
        return {
            previous_shadow_x +
                (current_shadow_x - previous_shadow_x) * alpha,
            previous_shadow_y +
                (current_shadow_y - previous_shadow_y) * alpha,
        };
    }
};

// Convert one top-down 320x200 logical sprite rectangle into OpenGL's
// bottom-up viewport coordinates.
ProductViewportRect product_billboard_viewport(
    const ProductViewportRect& logical_viewport,
    float logical_x, float logical_y,
    std::size_t logical_width, std::size_t logical_height);
// The same for a scaled sprite (logical sizes need not be whole pixels).
ProductViewportRect product_billboard_viewport(
    const ProductViewportRect& logical_viewport,
    float logical_x, float logical_y,
    float logical_width, float logical_height);

class Gles3Renderer {
public:
    Gles3Renderer() = default;
    Gles3Renderer(const Gles3Renderer&) = delete;
    Gles3Renderer& operator=(const Gles3Renderer&) = delete;

    static const char* faithful_vertex_shader();
    static const char* faithful_fragment_shader();
    static const char* enhanced_vertex_shader();
    static const char* enhanced_fragment_shader();

    void create_context_resources(Gles3Api& api);
    void destroy_context_resources(Gles3Api& api);

    // Use after an externally reported context loss, when deleting old names
    // would itself be invalid.  The next create obtains a fresh generation
    // and the whole-level mesh is uploaded again.
    void abandon_lost_context();

    bool ready() const {
        return ready_;
    }

    uint64_t context_generation() const {
        return context_generation_;
    }

    uint64_t uploaded_mesh_identity() const {
        return uploaded_mesh_identity_;
    }

    std::size_t mesh_upload_count() const {
        return mesh_upload_count_;
    }

    bool upload_scene_mesh(
        Gles3Api& api, const ProductSceneMesh& mesh);

    // 0 disables; 0..1 blends the optional CRT scanline/mask filter into
    // indexed layers. Presentation only.
    void set_crt_strength(float strength) { crt_strength_ = strength; }
    void set_wide_background(WideBackground mode) { wide_background_ = mode; }

    void draw_faithful_indexed(
        Gles3Api& api,
        const IndexedFrame& indices,
        const GameplayPalette& palette,
        const ProductViewportLayout& viewport);

    void draw_enhanced(
        Gles3Api& api,
        const ProductPresentationPacket& packet,
        const ProductEnhancedRasterLayers& layers);

    // Presents a top-down RGBA8 canvas (row 0 = top) covering the whole
    // output; used by the library browser and editor UI.
    // `version` (UiCanvas::version, 0 = unknown): a canvas already uploaded
    // at that version is not uploaded again.
    void draw_rgba_canvas(
        Gles3Api& api,
        const uint8_t* rgba, int width, int height,
        int output_width, int output_height, uint64_t version = 0);
    // Draws an RGBA canvas into a sub-rectangle (GL window coordinates,
    // origin bottom-left) without clearing: overlay panels.
    // Draws a width x height RGBA image at (x, y), scaled to output_width x
    // output_height when given; skip_transparent leaves the picture under
    // its transparent pixels (overlays).
    void draw_rgba_canvas_region(
        Gles3Api& api,
        const uint8_t* rgba, int width, int height,
        int x, int y, int output_width = 0, int output_height = 0,
        bool skip_transparent = false, uint64_t version = 0);

private:
    uint32_t build_program(
        Gles3Api& api,
        const char* vertex_source,
        const char* fragment_source);
    void upload_palette(
        Gles3Api& api,
        const GameplayPalette& palette);
    void draw_indexed_layer(
        Gles3Api& api,
        const IndexedFrame& indices,
        const IndexedFrame* mask,
        const ProductViewportRect& viewport,
        float horizontal_scale,
        bool mirror_horizontal,
        float source_offset_x = 0.0f,
        float source_offset_y = 0.0f,
        bool depth_test = false,
        float clip_depth = 0.0f,
        const void* key = nullptr);  // its texture's key; null: `indices` itself
    // The CRT filter over a finished picture: `area` is drawn over,
    // `picture` the 320x200 picture whose rows the scanlines follow.
    void apply_crt(Gles3Api& api, const ProductViewportRect& area,
                   const ProductViewportRect& picture, float strength);
    void draw_wide_cockpit(
        Gles3Api& api,
        const WideCockpit& cockpit,
        const ProductViewportRect& viewport,
        float horizontal_scale);
    void draw_ghost_billboard(
        Gles3Api& api,
        const ProductEnhancedRasterLayers& layers,
        const ProductViewportRect& logical_viewport,
        float alpha, float clip_depth, float palette_gain);
    void draw_ship_billboard(
        Gles3Api& api,
        const std::array<uint8_t, kFaithfulCarBytes>& indices,
        const ProductViewportRect& logical_viewport,
        float logical_x, float logical_y,
        float clip_depth);
    void clear_handles();
    // Binds the texture that holds `bytes` (an R8UI layer, keyed by the
    // layer it comes from) to `unit`, uploading only when the bytes differ
    // from what it holds: layers change with game ticks (36 a second) while
    // frames are drawn at the display's rate.
    void bind_layer(Gles3Api& api, uint32_t unit, const void* key, int width, int height,
                    const uint8_t* bytes);
    void drop_layers(Gles3Api* api);
    // Binds an RGBA canvas to unit 0: canvas_texture_ for an unversioned
    // one (always uploaded), else its own texture, uploaded when its
    // version changed.
    void bind_canvas(Gles3Api& api, const uint8_t* rgba, int width, int height, uint64_t version);
    struct CanvasTexture {
        const void* key = nullptr;
        uint32_t texture = 0;
        int width = 0, height = 0;
        uint64_t version = 0;
    };
    std::vector<CanvasTexture> canvases_;
    // A uniform's location, looked up once per program and name (the names
    // are string literals): drivers look them up by string, and every draw
    // sets several.
    int location(Gles3Api& api, uint32_t program, const char* name);
    std::map<std::pair<uint32_t, const char*>, int> locations_;

    struct LayerTexture {
        const void* key = nullptr;
        uint32_t texture = 0;
        int width = 0, height = 0;
        std::vector<uint8_t> bytes;
    };
    std::vector<LayerTexture> layers_;
    std::array<uint8_t, 256 * 3> palette_rgb_{};
    bool palette_valid_ = false;

    bool ready_ = false;
    uint64_t context_generation_ = 0;
    uint64_t uploaded_mesh_identity_ = 0;
    std::size_t uploaded_vertices_ = 0;
    std::size_t uploaded_indices_ = 0;
    std::size_t mesh_upload_count_ = 0;

    uint32_t faithful_program_ = 0;
    uint32_t enhanced_program_ = 0;
    uint32_t ship_program_ = 0;
    uint32_t canvas_program_ = 0;
    uint32_t crt_program_ = 0;
    float crt_strength_ = 0.0f;
    WideBackground wide_background_ = WideBackground::Mirror;
    uint32_t canvas_texture_ = 0;
    uint32_t scene_vao_ = 0;
    uint32_t scene_vbo_ = 0;
    uint32_t scene_ibo_ = 0;
    uint32_t palette_texture_ = 0;
};

} // namespace skyroads
