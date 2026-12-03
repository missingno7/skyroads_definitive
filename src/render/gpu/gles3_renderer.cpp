#include "gles3_renderer.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>

namespace skyroads {
namespace {

const char kFaithfulVertex[] = R"(#version 300 es
precision highp float;
uniform float u_clip_depth;
out vec2 v_uv;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2),
                  float(gl_VertexID & 2));
    v_uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, u_clip_depth, 1.0);
}
)";

const char kFaithfulFragment[] = R"(#version 300 es
precision highp float;
precision highp usampler2D;
uniform highp usampler2D u_indices;
uniform highp usampler2D u_mask;
uniform highp sampler2D u_palette;
uniform int u_use_mask;
uniform int u_mirror_horizontal;
uniform float u_horizontal_scale;
uniform float u_source_width;
uniform float u_source_offset_x;
uniform float u_source_offset_y;
uniform float u_crt;
in vec2 v_uv;
layout(location = 0) out vec4 out_color;
void main() {
    // u_horizontal_scale is relative to the original 320 columns; a wider
    // source (the widescreen cockpit) keeps them in its centre.
    float source_x =
        0.5 + (v_uv.x - 0.5) * u_horizontal_scale * (320.0 / u_source_width);
    if (u_mirror_horizontal != 0) {
        source_x =
            1.0 - abs(mod(source_x, 2.0) - 1.0);
    }
    int last_column = int(u_source_width) - 1;
    ivec2 p = ivec2(
        clamp(int(floor(source_x * u_source_width - u_source_offset_x)), 0, last_column),
        clamp(199 - int(floor(v_uv.y * 200.0)) -
              int(round(u_source_offset_y)), 0, 199));
    if (u_use_mask != 0 &&
        texelFetch(u_mask, p, 0).r == uint(0)) {
        discard;
    }
    uint index_value = texelFetch(u_indices, p, 0).r;
    vec3 rgb = texelFetch(
        u_palette, ivec2(int(index_value), 0), 0).rgb;
    if (u_crt > 0.0) {
        // Optional presentation filter: scanlines between source rows and
        // a light aperture-grille mask. Never affects gameplay.
        float row = fract(v_uv.y * 200.0);
        float scan = 0.55 + 0.45 * sin(row * 3.14159265);
        int column = int(mod(gl_FragCoord.x, 3.0));
        vec3 mask = column == 0 ? vec3(1.0, 0.85, 0.85)
                  : column == 1 ? vec3(0.85, 1.0, 0.85)
                                : vec3(0.85, 0.85, 1.0);
        rgb = mix(rgb, rgb * scan * mask * 1.25, u_crt);
    }
    out_color = vec4(rgb, 1.0);
}
)";

// The CRT filter over a finished enhanced picture: the faithful shader's
// filter as a factor per pixel (scanlines between the 200 logical rows of
// the picture, the aperture-grille mask by screen column), multiplied in with
// blend_multiply_2x (so a factor above 1 brightens as it does there).
const char kCrtFragment[] = R"(#version 300 es
precision highp float;
uniform float u_crt;
uniform float u_rect_y;  // the 320x200 picture's bottom and height, in pixels
uniform float u_rect_h;
layout(location = 0) out vec4 out_color;
void main() {
    float row = fract((gl_FragCoord.y - u_rect_y) / u_rect_h * 200.0);
    float scan = 0.55 + 0.45 * sin(row * 3.14159265);
    int column = int(mod(gl_FragCoord.x, 3.0));
    vec3 mask = column == 0 ? vec3(1.0, 0.85, 0.85)
              : column == 1 ? vec3(0.85, 1.0, 0.85)
                            : vec3(0.85, 0.85, 1.0);
    vec3 factor = mix(vec3(1.0), scan * mask * 1.25, u_crt);
    out_color = vec4(factor * 0.5, 1.0);
}
)";

const char kCanvasFragment[] = R"(#version 300 es
precision highp float;
uniform sampler2D u_canvas;
uniform int u_alpha_test;
in vec2 v_uv;
layout(location = 0) out vec4 out_color;
void main() {
    vec4 c = texture(u_canvas, vec2(v_uv.x, 1.0 - v_uv.y));
    // An overlay (premultiplied colour) is blended over the picture and
    // leaves it alone where it is transparent.
    if (u_alpha_test != 0) {
        if (c.a == 0.0) discard;
        out_color = c;
    } else {
        out_color = vec4(c.rgb, 1.0);
    }
}
)";

// The player remains target pixel art, but it is a compact CARS.LZS sprite
// billboard rather than a cropped piece of a faithful framebuffer.  Position
// and depth are supplied independently by the native presentation packet.
const char kShipFragment[] = R"(#version 300 es
precision highp float;
precision highp usampler2D;
uniform highp usampler2D u_indices;
uniform highp sampler2D u_palette;
uniform int u_ghost;
uniform float u_gain;
in vec2 v_uv;
layout(location = 0) out vec4 out_color;
void main() {
    ivec2 p = ivec2(
        clamp(int(floor(v_uv.x * 29.0)), 0, 28),
        clamp(23 - int(floor(v_uv.y * 24.0)), 0, 23));
    uint index_value = texelFetch(u_indices, p, 0).r;
    if (index_value == uint(0)) discard;
    // A ghost is stippled on the sprite's own pixel grid (every other
    // pixel, like a dithered VGA sprite) and paled.
    if (u_ghost != 0 && ((p.x + p.y) & 1) != 0) discard;
    vec3 rgb = texelFetch(
        u_palette, ivec2(int(index_value), 0), 0).rgb;
    // The tint fades with the palette (rgb already has).
    if (u_ghost != 0) rgb = mix(rgb, vec3(0.75, 0.9, 1.0) * u_gain, 0.45);
    out_color = vec4(rgb, 1.0);
}
)";

const char kEnhancedVertex[] = R"(#version 300 es
precision highp float;
precision highp int;
layout(location = 0) in vec3 a_position;
layout(location = 1) in uint a_material;
layout(location = 2) in uint a_face_role;
uniform float u_camera_track;
uniform float u_camera_height;
uniform float u_horizon_y;
uniform float u_lens_gain;
uniform float u_near_bias;
uniform float u_vanishing_depth;
uniform float u_near_clip;
uniform float u_central_x_scale;
flat out uint v_material;
flat out uint v_face_role;
out float v_camera_depth;
void main() {
    v_material = a_material;
    v_face_role = a_face_role;
    float depth = a_position.z - u_camera_track;
    v_camera_depth = depth;
    // The recovered lens: scale = gain * (vanishing - depth) / (depth +
    // near_bias). Its divisor goes to the GPU as w, so clipping happens at
    // the true depth along every edge. With w = 1 the far clip cut the last
    // cell where a straight screen-space line reached the vanishing depth:
    // the road's end then widened and narrowed once a row instead of
    // meeting at the vanishing point. Each vertex lands where it did.
    float w = depth + u_near_bias;
    float k = u_lens_gain * (u_vanishing_depth - depth);  // scale * w
    float clip_z = 2.0 * (depth - u_near_clip)
                 / (u_vanishing_depth - u_near_clip) - 1.0;
    gl_Position = vec4(
        a_position.x * k / 160.0 * u_central_x_scale,
        w * (1.0 - u_horizon_y / 100.0)
            - (u_camera_height - a_position.y) * k / 100.0,
        clip_z * w,
        w);
}
)";

const char kEnhancedFragment[] = R"(#version 300 es
precision highp float;
precision highp int;
precision highp usampler2D;
uniform highp sampler2D u_palette;
uniform highp usampler2D u_shadow_mask;
uniform int u_shadow_enabled;
uniform float u_shadow_x;
uniform float u_shadow_y;
uniform float u_shadow_width;
uniform float u_shadow_height;
uniform float u_shadow_camera_depth;
flat in uint v_material;
flat in uint v_face_role;
in float v_camera_depth;
layout(location = 0) out vec4 out_color;
void main() {
    uint material = v_material;
    vec2 point = gl_FragCoord.xy - vec2(u_shadow_x, u_shadow_y);
    if (u_shadow_enabled != 0 &&
        v_camera_depth >= u_shadow_camera_depth &&
        point.x >= 0.0 && point.y >= 0.0 &&
        point.x < u_shadow_width &&
        point.y < u_shadow_height) {
        ivec2 mask_point = ivec2(
            clamp(int(floor(point.x * 29.0 / u_shadow_width)), 0, 28),
            clamp(8 - int(floor(
                point.y * 9.0 / u_shadow_height)), 0, 8));
        if (texelFetch(u_shadow_mask, mask_point, 0).r != uint(0)) {
            if (material == uint(61)) {
                material = uint(64);
            } else if (material > uint(0) && material < uint(16)) {
                material += uint(45);
            }
        }
    }
    vec3 rgb = texelFetch(
        u_palette, ivec2(int(material), 0), 0).rgb;
    // Material selectors already encode the original forward/backward,
    // roof, side, front and interior palette roles.  Applying invented
    // lighting here changes recovered game colours.
    out_color = vec4(rgb, 1.0);
}
)";

uint8_t expand_dac_component(uint8_t component) {
    if (component > 63u) {
        throw std::invalid_argument(
            "gameplay palette component exceeds six-bit DAC range");
    }
    // VGA DAC components are six bits, widened with the conventional
    // high-bit replication (as every capture path does), not a rounded
    // 255/63 rescale.
    return static_cast<uint8_t>(
        (static_cast<unsigned>(component) << 2u) |
        (static_cast<unsigned>(component) >> 4u));
}

} // namespace

ProductViewportRect product_billboard_viewport(
    const ProductViewportRect& logical_viewport,
    float logical_x, float logical_y,
    std::size_t logical_width, std::size_t logical_height) {
    if (logical_viewport.width <= 0 ||
        logical_viewport.height <= 0 ||
        logical_width == 0 || logical_height == 0 ||
        !std::isfinite(logical_x) ||
        !std::isfinite(logical_y)) {
        throw std::invalid_argument(
            "billboard presentation inputs are invalid");
    }
    const float x_scale =
        static_cast<float>(logical_viewport.width) /
        static_cast<float>(kFaithfulWidth);
    const float y_scale =
        static_cast<float>(logical_viewport.height) /
        static_cast<float>(kFaithfulHeight);
    const int width = std::max(1, static_cast<int>(std::lround(
        static_cast<float>(logical_width) * x_scale)));
    const int height = std::max(1, static_cast<int>(std::lround(
        static_cast<float>(logical_height) * y_scale)));
    const int top = static_cast<int>(std::lround(
        logical_y * y_scale));
    return {
        logical_viewport.x + static_cast<int>(
            std::lround(logical_x * x_scale)),
        logical_viewport.y + logical_viewport.height - top - height,
        width,
        height,
    };
}

ProductViewportRect product_billboard_viewport(
    const ProductViewportRect& logical_viewport,
    float logical_x, float logical_y,
    float logical_width, float logical_height) {
    if (logical_viewport.width <= 0 || logical_viewport.height <= 0 ||
        !(logical_width > 0.0f) || !(logical_height > 0.0f) ||
        !std::isfinite(logical_x) || !std::isfinite(logical_y)) {
        throw std::invalid_argument("billboard presentation inputs are invalid");
    }
    const float x_scale = static_cast<float>(logical_viewport.width) / static_cast<float>(kFaithfulWidth);
    const float y_scale = static_cast<float>(logical_viewport.height) / static_cast<float>(kFaithfulHeight);
    const int left = static_cast<int>(std::lround(logical_x * x_scale));
    const int top = static_cast<int>(std::lround(logical_y * y_scale));
    const int right = static_cast<int>(std::lround((logical_x + logical_width) * x_scale));
    const int bottom = static_cast<int>(std::lround((logical_y + logical_height) * y_scale));
    const int width = std::max(1, right - left);
    const int height = std::max(1, bottom - top);
    return {logical_viewport.x + left, logical_viewport.y + logical_viewport.height - top - height, width, height};
}

bool validate_gles3_shader_source(
    const std::string& source, bool fragment) {
    if (source.rfind("#version 300 es\n", 0) != 0) return false;
    if (source.find("precision ") == std::string::npos) return false;
    if (source.find("texture2D") != std::string::npos ||
        source.find("gl_FragColor") != std::string::npos ||
        source.find("attribute ") != std::string::npos ||
        source.find("varying ") != std::string::npos) {
        return false;
    }
    if (fragment &&
        source.find("layout(location = 0) out") ==
            std::string::npos) {
        return false;
    }
    return source.find("void main()") != std::string::npos;
}

const char* Gles3Renderer::faithful_vertex_shader() {
    return kFaithfulVertex;
}

const char* Gles3Renderer::faithful_fragment_shader() {
    return kFaithfulFragment;
}

const char* Gles3Renderer::enhanced_vertex_shader() {
    return kEnhancedVertex;
}

const char* Gles3Renderer::enhanced_fragment_shader() {
    return kEnhancedFragment;
}

uint32_t Gles3Renderer::build_program(
    Gles3Api& api,
    const char* vertex_source,
    const char* fragment_source) {
    if (!validate_gles3_shader_source(vertex_source, false) ||
        !validate_gles3_shader_source(fragment_source, true)) {
        throw std::invalid_argument(
            "renderer shader is not an OpenGL ES 3.0 shader");
    }
    uint32_t vertex = 0;
    uint32_t fragment = 0;
    uint32_t program = 0;
    try {
        vertex = api.create_shader(gles3::kVertexShader);
        fragment = api.create_shader(gles3::kFragmentShader);
        if (vertex == 0 || fragment == 0) {
            throw std::runtime_error(
                "GLES shader allocation failed");
        }
        api.shader_source(vertex, vertex_source);
        api.compile_shader(vertex);
        if (!api.shader_compiled(vertex)) {
            throw std::runtime_error(
                "GLES vertex shader compilation failed: " +
                api.shader_log(vertex));
        }
        api.shader_source(fragment, fragment_source);
        api.compile_shader(fragment);
        if (!api.shader_compiled(fragment)) {
            throw std::runtime_error(
                "GLES fragment shader compilation failed: " +
                api.shader_log(fragment));
        }
        program = api.create_program();
        if (program == 0) {
            throw std::runtime_error(
                "GLES program allocation failed");
        }
        api.attach_shader(program, vertex);
        api.attach_shader(program, fragment);
        api.link_program(program);
        if (!api.program_linked(program)) {
            throw std::runtime_error(
                "GLES program link failed: " +
                api.program_log(program));
        }
        api.delete_shader(vertex);
        api.delete_shader(fragment);
        return program;
    } catch (...) {
        if (program != 0) api.delete_program(program);
        if (vertex != 0) api.delete_shader(vertex);
        if (fragment != 0) api.delete_shader(fragment);
        throw;
    }
}

void Gles3Renderer::create_context_resources(Gles3Api& api) {
    if (ready_) {
        throw std::logic_error(
            "GLES renderer context resources already exist");
    }
    try {
        faithful_program_ = build_program(
            api, kFaithfulVertex, kFaithfulFragment);
        enhanced_program_ = build_program(
            api, kEnhancedVertex, kEnhancedFragment);
        ship_program_ = build_program(
            api, kFaithfulVertex, kShipFragment);
        canvas_program_ = build_program(
            api, kFaithfulVertex, kCanvasFragment);
        crt_program_ = build_program(
            api, kFaithfulVertex, kCrtFragment);
        canvas_texture_ = api.create_texture();
        if (canvas_texture_ == 0) {
            throw std::runtime_error("GLES canvas texture allocation failed");
        }
        api.bind_texture(gles3::kTexture2d, canvas_texture_);
        api.texture_parameter_i(gles3::kTexture2d, gles3::kTextureMinFilter, gles3::kNearest);
        api.texture_parameter_i(gles3::kTexture2d, gles3::kTextureMagFilter, gles3::kNearest);
        api.texture_parameter_i(gles3::kTexture2d, gles3::kTextureWrapS, gles3::kClampToEdge);
        api.texture_parameter_i(gles3::kTexture2d, gles3::kTextureWrapT, gles3::kClampToEdge);
        scene_vao_ = api.create_vertex_array();
        scene_vbo_ = api.create_buffer();
        scene_ibo_ = api.create_buffer();
        palette_texture_ = api.create_texture();
        if (scene_vao_ == 0 || scene_vbo_ == 0 ||
            scene_ibo_ == 0 || palette_texture_ == 0) {
            throw std::runtime_error(
                "GLES renderer resource allocation failed");
        }
        for (const uint32_t texture : {palette_texture_}) {
            api.bind_texture(gles3::kTexture2d, texture);
            api.texture_parameter_i(
                gles3::kTexture2d,
                gles3::kTextureMinFilter,
                gles3::kNearest);
            api.texture_parameter_i(
                gles3::kTexture2d,
                gles3::kTextureMagFilter,
                gles3::kNearest);
            api.texture_parameter_i(
                gles3::kTexture2d,
                gles3::kTextureWrapS,
                gles3::kClampToEdge);
            api.texture_parameter_i(
                gles3::kTexture2d,
                gles3::kTextureWrapT,
                gles3::kClampToEdge);
        }
        uploaded_mesh_identity_ = 0;
        uploaded_vertices_ = 0;
        uploaded_indices_ = 0;
        ++context_generation_;
        ready_ = true;
    } catch (...) {
        destroy_context_resources(api);
        throw;
    }
}

void Gles3Renderer::clear_handles() {
    faithful_program_ = 0;
    enhanced_program_ = 0;
    ship_program_ = 0;
    canvas_program_ = 0;
    crt_program_ = 0;
    canvas_texture_ = 0;
    scene_vao_ = 0;
    scene_vbo_ = 0;
    scene_ibo_ = 0;
    palette_texture_ = 0;
    drop_layers(nullptr);
    locations_.clear();
    uploaded_mesh_identity_ = 0;
    uploaded_vertices_ = 0;
    uploaded_indices_ = 0;
    ready_ = false;
}

void Gles3Renderer::destroy_context_resources(Gles3Api& api) {
    // A masked foreground pass leaves the indexed program and texture unit
    // 2 current. Detach all owned names before deletion so context teardown
    // does not retain driver-side references to an already deleted program
    // or sampler.
    api.use_program(0);
    api.bind_vertex_array(0);
    api.bind_buffer(gles3::kArrayBuffer, 0);
    api.bind_buffer(gles3::kElementArrayBuffer, 0);
    for (uint32_t unit = 0; unit < 3; ++unit) {
        api.active_texture(gles3::kTexture0 + unit);
        api.bind_texture(gles3::kTexture2d, 0);
    }
    if (palette_texture_ != 0) {
        api.delete_texture(palette_texture_);
    }
    drop_layers(&api);
    if (scene_ibo_ != 0) api.delete_buffer(scene_ibo_);
    if (scene_vbo_ != 0) api.delete_buffer(scene_vbo_);
    if (scene_vao_ != 0) api.delete_vertex_array(scene_vao_);
    if (enhanced_program_ != 0) {
        api.delete_program(enhanced_program_);
    }
    if (canvas_program_ != 0) {
        api.delete_program(canvas_program_);
    }
    if (crt_program_ != 0) {
        api.delete_program(crt_program_);
    }
    if (canvas_texture_ != 0) {
        api.delete_texture(canvas_texture_);
    }
    if (ship_program_ != 0) {
        api.delete_program(ship_program_);
    }
    if (faithful_program_ != 0) {
        api.delete_program(faithful_program_);
    }
    clear_handles();
}

void Gles3Renderer::abandon_lost_context() {
    clear_handles();
}

bool Gles3Renderer::upload_scene_mesh(
    Gles3Api& api, const ProductSceneMesh& mesh) {
    if (!ready_) {
        throw std::logic_error(
            "GLES renderer has no current context resources");
    }
    if (mesh.vertices().empty() || mesh.indices().empty()) {
        throw std::invalid_argument(
            "GLES renderer received an empty scene mesh");
    }
    if (uploaded_mesh_identity_ == mesh.identity() &&
        uploaded_vertices_ == mesh.vertices().size() &&
        uploaded_indices_ == mesh.indices().size()) {
        return false;
    }
    api.bind_vertex_array(scene_vao_);
    api.bind_buffer(gles3::kArrayBuffer, scene_vbo_);
    api.buffer_data(
        gles3::kArrayBuffer,
        mesh.vertices().size() * sizeof(ProductMeshVertex),
        mesh.vertices().data(),
        gles3::kStaticDraw);
    api.bind_buffer(gles3::kElementArrayBuffer, scene_ibo_);
    api.buffer_data(
        gles3::kElementArrayBuffer,
        mesh.indices().size() * sizeof(uint32_t),
        mesh.indices().data(),
        gles3::kStaticDraw);
    api.enable_vertex_attrib_array(0);
    api.vertex_attrib_pointer(
        0, 3, gles3::kFloat, false,
        sizeof(ProductMeshVertex),
        offsetof(ProductMeshVertex, x));
    api.enable_vertex_attrib_array(1);
    api.vertex_attrib_i_pointer(
        1, 1, gles3::kUnsignedInt,
        sizeof(ProductMeshVertex),
        offsetof(ProductMeshVertex, material));
    api.enable_vertex_attrib_array(2);
    api.vertex_attrib_i_pointer(
        2, 1, gles3::kUnsignedInt,
        sizeof(ProductMeshVertex),
        offsetof(ProductMeshVertex, face_role));
    uploaded_mesh_identity_ = mesh.identity();
    uploaded_vertices_ = mesh.vertices().size();
    uploaded_indices_ = mesh.indices().size();
    ++mesh_upload_count_;
    return true;
}

void Gles3Renderer::upload_palette(
    Gles3Api& api,
    const GameplayPalette& palette) {
    std::array<uint8_t, 256 * 3> rgb{};
    for (std::size_t index = 0; index < palette.size(); ++index) {
        rgb[index * 3] = expand_dac_component(palette[index].red);
        rgb[index * 3 + 1] =
            expand_dac_component(palette[index].green);
        rgb[index * 3 + 2] =
            expand_dac_component(palette[index].blue);
    }
    api.active_texture(gles3::kTexture0 + 1u);
    api.bind_texture(gles3::kTexture2d, palette_texture_);
    if (palette_valid_ && rgb == palette_rgb_) return;  // already there
    api.pixel_store_i(gles3::kUnpackAlignment, 1);
    api.texture_image_2d(
        gles3::kTexture2d, gles3::kRgb8,
        256, 1, gles3::kRgb,
        gles3::kUnsignedByte, rgb.data());
    palette_rgb_ = rgb;
    palette_valid_ = true;
}

void Gles3Renderer::bind_layer(Gles3Api& api, uint32_t unit, const void* key, int width, int height,
                               const uint8_t* bytes) {
    LayerTexture* layer = nullptr;
    for (auto& l : layers_) {
        if (l.key == key) layer = &l;
    }
    // The unit first: creating a texture binds it, and on another unit it
    // would replace that unit's texture (the palette's, say).
    api.active_texture(gles3::kTexture0 + unit);
    if (layer == nullptr) {
        // A bounded set: layers are few and stable within a road.
        if (layers_.size() >= 16) drop_layers(&api);
        LayerTexture l;
        l.key = key;
        l.texture = api.create_texture();
        if (l.texture == 0) throw std::runtime_error("GLES layer texture allocation failed");
        api.bind_texture(gles3::kTexture2d, l.texture);
        api.texture_parameter_i(gles3::kTexture2d, gles3::kTextureMinFilter, gles3::kNearest);
        api.texture_parameter_i(gles3::kTexture2d, gles3::kTextureMagFilter, gles3::kNearest);
        api.texture_parameter_i(gles3::kTexture2d, gles3::kTextureWrapS, gles3::kClampToEdge);
        api.texture_parameter_i(gles3::kTexture2d, gles3::kTextureWrapT, gles3::kClampToEdge);
        layers_.push_back(std::move(l));
        layer = &layers_.back();
    }
    api.bind_texture(gles3::kTexture2d, layer->texture);
    const std::size_t size = std::size_t(width) * std::size_t(height);
    if (layer->width == width && layer->height == height && layer->bytes.size() == size &&
        std::equal(bytes, bytes + size, layer->bytes.begin())) {
        return;  // already there
    }
    api.pixel_store_i(gles3::kUnpackAlignment, 1);
    api.texture_image_2d(gles3::kTexture2d, gles3::kR8ui, width, height, gles3::kRedInteger,
                         gles3::kUnsignedByte, bytes);
    layer->width = width;
    layer->height = height;
    layer->bytes.assign(bytes, bytes + size);
}

void Gles3Renderer::bind_canvas(Gles3Api& api, const uint8_t* rgba, int width, int height,
                                uint64_t version) {
    api.active_texture(gles3::kTexture0);
    uint32_t texture = canvas_texture_;
    CanvasTexture* slot = nullptr;
    if (version != 0) {
        for (auto& c : canvases_) {
            if (c.key == rgba) slot = &c;
        }
        if (slot == nullptr) {
            if (canvases_.size() >= 8) {
                for (const auto& c : canvases_) api.delete_texture(c.texture);
                canvases_.clear();
            }
            CanvasTexture c;
            c.key = rgba;
            c.texture = api.create_texture();
            if (c.texture == 0) throw std::runtime_error("GLES canvas texture allocation failed");
            api.bind_texture(gles3::kTexture2d, c.texture);
            api.texture_parameter_i(gles3::kTexture2d, gles3::kTextureMinFilter, gles3::kNearest);
            api.texture_parameter_i(gles3::kTexture2d, gles3::kTextureMagFilter, gles3::kNearest);
            api.texture_parameter_i(gles3::kTexture2d, gles3::kTextureWrapS, gles3::kClampToEdge);
            api.texture_parameter_i(gles3::kTexture2d, gles3::kTextureWrapT, gles3::kClampToEdge);
            canvases_.push_back(c);
            slot = &canvases_.back();
        }
        texture = slot->texture;
    }
    api.bind_texture(gles3::kTexture2d, texture);
    if (slot != nullptr && slot->version == version && slot->width == width && slot->height == height) return;
    api.pixel_store_i(gles3::kUnpackAlignment, 1);
    api.texture_image_2d(
        gles3::kTexture2d, gles3::kRgba8, width, height,
        gles3::kRgba, gles3::kUnsignedByte, rgba);
    if (slot != nullptr) {
        slot->version = version;
        slot->width = width;
        slot->height = height;
    }
}

int Gles3Renderer::location(Gles3Api& api, uint32_t program, const char* name) {
    const auto key = std::make_pair(program, name);
    const auto it = locations_.find(key);
    if (it != locations_.end()) return it->second;
    const int found = api.uniform_location(program, name);
    locations_.emplace(key, found);
    return found;
}

void Gles3Renderer::drop_layers(Gles3Api* api) {
    if (api != nullptr) {
        for (const auto& l : layers_) {
            if (l.texture != 0) api->delete_texture(l.texture);
        }
        for (const auto& c : canvases_) {
            if (c.texture != 0) api->delete_texture(c.texture);
        }
    }
    layers_.clear();
    canvases_.clear();
    palette_valid_ = false;
}

void Gles3Renderer::draw_faithful_indexed(
    Gles3Api& api,
    const IndexedFrame& indices,
    const GameplayPalette& palette,
    const ProductViewportLayout& viewport_layout) {
    if (!ready_) {
        throw std::logic_error(
            "GLES renderer has no current context resources");
    }
    if (viewport_layout.content.width <= 0 ||
        viewport_layout.content.height <= 0) {
        throw std::invalid_argument(
            "faithful GLES viewport is empty");
    }
    upload_palette(api, palette);
    api.viewport(
        viewport_layout.output.x,
        viewport_layout.output.y,
        viewport_layout.output.width,
        viewport_layout.output.height);
    api.clear_color(0.0f, 0.0f, 0.0f, 1.0f);
    api.clear(gles3::kColorBufferBit);
    // Whatever picture the caller passes: one texture for all of them.
    draw_indexed_layer(
        api, indices, nullptr, viewport_layout.content,
        1.0f, false, 0.0f, 0.0f, false, 0.0f, &palette_texture_);
}

void Gles3Renderer::draw_rgba_canvas(
    Gles3Api& api,
    const uint8_t* rgba, int width, int height,
    int output_width, int output_height, uint64_t version) {
    if (!ready_) {
        throw std::logic_error(
            "GLES renderer has no current context resources");
    }
    api.viewport(0, 0, output_width, output_height);
    api.disable(gles3::kDepthTest);
    api.clear_color(0.0f, 0.0f, 0.0f, 1.0f);
    api.clear(gles3::kColorBufferBit);
    bind_canvas(api, rgba, width, height, version);
    api.use_program(canvas_program_);
    api.bind_vertex_array(scene_vao_);
    api.uniform_1i(location(api, canvas_program_, "u_canvas"), 0);
    api.uniform_1i(location(api, canvas_program_, "u_alpha_test"), 0);
    api.uniform_1f(location(api, canvas_program_, "u_clip_depth"), 0.0f);
    api.draw_arrays(gles3::kTriangles, 0, 3);
}

void Gles3Renderer::draw_rgba_canvas_region(
    Gles3Api& api,
    const uint8_t* rgba, int width, int height,
    int x, int y, int output_width, int output_height, bool skip_transparent, uint64_t version) {
    if (!ready_) {
        throw std::logic_error(
            "GLES renderer has no current context resources");
    }
    api.viewport(x, y, output_width > 0 ? output_width : width, output_height > 0 ? output_height : height);
    api.disable(gles3::kDepthTest);
    bind_canvas(api, rgba, width, height, version);
    api.use_program(canvas_program_);
    api.bind_vertex_array(scene_vao_);
    api.uniform_1i(location(api, canvas_program_, "u_canvas"), 0);
    api.uniform_1i(location(api, canvas_program_, "u_alpha_test"), skip_transparent ? 1 : 0);
    api.uniform_1f(location(api, canvas_program_, "u_clip_depth"), 0.0f);
    if (skip_transparent) api.blend_premultiplied(true);
    api.draw_arrays(gles3::kTriangles, 0, 3);
    if (skip_transparent) api.blend_premultiplied(false);
}

void Gles3Renderer::draw_indexed_layer(
    Gles3Api& api,
    const IndexedFrame& indices,
    const IndexedFrame* mask,
    const ProductViewportRect& viewport_rect,
    float horizontal_scale,
    bool mirror_horizontal,
    float source_offset_x,
    float source_offset_y,
    bool depth_test,
    float clip_depth,
    const void* key) {
    if (viewport_rect.width <= 0 ||
        viewport_rect.height <= 0) {
        throw std::invalid_argument(
            "indexed GLES layer viewport is empty");
    }
    bind_layer(api, 0, key != nullptr ? key : &indices, static_cast<int>(kFaithfulWidth),
               static_cast<int>(kFaithfulHeight), indices.data());
    if (mask != nullptr) {
        bind_layer(api, 2, mask, static_cast<int>(kFaithfulWidth), static_cast<int>(kFaithfulHeight),
                   mask->data());
    }
    api.viewport(
        viewport_rect.x, viewport_rect.y,
        viewport_rect.width, viewport_rect.height);
    if (depth_test) {
        api.enable(gles3::kDepthTest);
    } else {
        api.disable(gles3::kDepthTest);
    }
    api.use_program(faithful_program_);
    api.bind_vertex_array(scene_vao_);
    api.uniform_1i(
        location(api, 
            faithful_program_, "u_indices"),
        0);
    api.uniform_1i(
        location(api, 
            faithful_program_, "u_palette"),
        1);
    api.uniform_1i(
        location(api, 
            faithful_program_, "u_mask"),
        2);
    api.uniform_1i(
        location(api, 
            faithful_program_, "u_use_mask"),
        mask == nullptr ? 0 : 1);
    api.uniform_1i(
        location(api, 
            faithful_program_, "u_mirror_horizontal"),
        mirror_horizontal ? 1 : 0);
    api.uniform_1f(
        location(api, 
            faithful_program_, "u_horizontal_scale"),
        horizontal_scale);
    api.uniform_1f(
        location(api, faithful_program_, "u_source_width"),
        static_cast<float>(kFaithfulWidth));
    api.uniform_1f(
        location(api, 
            faithful_program_, "u_source_offset_x"),
        source_offset_x);
    api.uniform_1f(
        location(api, 
            faithful_program_, "u_source_offset_y"),
        source_offset_y);
    api.uniform_1f(
        location(api, 
            faithful_program_, "u_clip_depth"),
        clip_depth);
    api.uniform_1f(
        location(api, faithful_program_, "u_crt"),
        mask == nullptr ? crt_strength_ : 0.0f);
    api.draw_arrays(gles3::kTriangles, 0, 3);
}

void Gles3Renderer::draw_wide_cockpit(
    Gles3Api& api,
    const WideCockpit& cockpit,
    const ProductViewportRect& viewport_rect,
    float horizontal_scale) {
    if (cockpit.width <= 0 ||
        cockpit.indices.size() != static_cast<std::size_t>(cockpit.width) * kFaithfulHeight ||
        cockpit.mask.size() != cockpit.indices.size()) {
        throw std::invalid_argument("wide cockpit layer geometry differs");
    }
    bind_layer(api, 0, &cockpit.indices, cockpit.width, static_cast<int>(kFaithfulHeight),
               cockpit.indices.data());
    bind_layer(api, 2, &cockpit.mask, cockpit.width, static_cast<int>(kFaithfulHeight), cockpit.mask.data());
    api.viewport(viewport_rect.x, viewport_rect.y, viewport_rect.width, viewport_rect.height);
    api.disable(gles3::kDepthTest);
    api.use_program(faithful_program_);
    api.bind_vertex_array(scene_vao_);
    api.uniform_1i(location(api, faithful_program_, "u_indices"), 0);
    api.uniform_1i(location(api, faithful_program_, "u_palette"), 1);
    api.uniform_1i(location(api, faithful_program_, "u_mask"), 2);
    api.uniform_1i(location(api, faithful_program_, "u_use_mask"), 1);
    api.uniform_1i(location(api, faithful_program_, "u_mirror_horizontal"), 0);
    api.uniform_1f(location(api, faithful_program_, "u_horizontal_scale"), horizontal_scale);
    api.uniform_1f(location(api, faithful_program_, "u_source_width"), static_cast<float>(cockpit.width));
    api.uniform_1f(location(api, faithful_program_, "u_source_offset_x"), 0.0f);
    api.uniform_1f(location(api, faithful_program_, "u_source_offset_y"), 0.0f);
    api.uniform_1f(location(api, faithful_program_, "u_clip_depth"), 0.0f);
    api.uniform_1f(location(api, faithful_program_, "u_crt"), 0.0f);
    api.draw_arrays(gles3::kTriangles, 0, 3);
}

void Gles3Renderer::draw_ship_billboard(
    Gles3Api& api,
    const std::array<uint8_t, kFaithfulCarBytes>& indices,
    const ProductViewportRect& logical_viewport,
    float logical_x, float logical_y,
    float clip_depth) {
    const ProductViewportRect viewport =
        product_billboard_viewport(
            logical_viewport, logical_x, logical_y,
            kFaithfulCarWidth, kFaithfulCarHeight);

    bind_layer(api, 0, &indices, static_cast<int>(kFaithfulCarWidth), static_cast<int>(kFaithfulCarHeight),
               indices.data());
    api.viewport(
        viewport.x, viewport.y,
        viewport.width, viewport.height);
    api.enable(gles3::kDepthTest);
    api.use_program(ship_program_);
    api.bind_vertex_array(scene_vao_);
    api.uniform_1i(
        location(api, ship_program_, "u_indices"), 0);
    api.uniform_1i(
        location(api, ship_program_, "u_palette"), 1);
    api.uniform_1f(
        location(api, ship_program_, "u_clip_depth"),
        clip_depth);
    api.uniform_1i(location(api, ship_program_, "u_ghost"), 0);
    api.draw_arrays(gles3::kTriangles, 0, 3);
}

void Gles3Renderer::draw_ghost_billboard(
    Gles3Api& api,
    const ProductEnhancedRasterLayers& layers,
    const ProductViewportRect& logical_viewport,
    float alpha, float clip_depth, float palette_gain) {
    const ProductEnhancedRasterLayers::GhostBillboard ghost = layers.interpolated_ghost(alpha);
    const ProductViewportRect viewport = product_billboard_viewport(
        logical_viewport, ghost.x, ghost.y,
        static_cast<float>(kFaithfulCarWidth) * ghost.scale,
        static_cast<float>(kFaithfulCarHeight) * ghost.scale);
    bind_layer(api, 0, &layers.ghost_pixels, static_cast<int>(kFaithfulCarWidth),
               static_cast<int>(kFaithfulCarHeight), layers.ghost_pixels.data());
    api.viewport(viewport.x, viewport.y, viewport.width, viewport.height);
    // Depth-tested against the road (a block hides it) and the player's
    // ship (drawn first: a ghost behind the ship stays behind it).
    api.enable(gles3::kDepthTest);
    api.use_program(ship_program_);
    api.bind_vertex_array(scene_vao_);
    api.uniform_1i(location(api, ship_program_, "u_indices"), 0);
    api.uniform_1i(location(api, ship_program_, "u_palette"), 1);
    api.uniform_1f(location(api, ship_program_, "u_clip_depth"), clip_depth);
    api.uniform_1i(location(api, ship_program_, "u_ghost"), 1);
    api.uniform_1f(location(api, ship_program_, "u_gain"), palette_gain);
    api.draw_arrays(gles3::kTriangles, 0, 3);
}

void Gles3Renderer::draw_enhanced(
    Gles3Api& api,
    const ProductPresentationPacket& packet,
    const ProductEnhancedRasterLayers& layers) {
    if (!ready_) {
        throw std::logic_error(
            "GLES renderer has no current context resources");
    }
    if (!packet.mesh) {
        throw std::invalid_argument(
            "enhanced GLES packet has no mesh");
    }
    if (packet.mesh->indices().size() >
        static_cast<std::size_t>(
            std::numeric_limits<int>::max())) {
        throw std::overflow_error(
            "enhanced GLES index count exceeds draw range");
    }
    upload_palette(api, packet.sample.palette);
    const ProductViewportRect& viewport_rect = packet.viewport.content;
    if (viewport_rect.width <= 0 ||
        viewport_rect.height <= 0) {
        throw std::invalid_argument(
            "enhanced GLES viewport is empty");
    }
    // The CRT filter goes over the whole finished picture (apply_crt at
    // the end), not into the background layer alone.
    const float crt = crt_strength_;
    crt_strength_ = 0.0f;
    struct RestoreCrt {
        float& slot;
        float value;
        ~RestoreCrt() { slot = value; }
    } restore_crt{crt_strength_, crt};
    api.viewport(
        packet.viewport.output.x,
        packet.viewport.output.y,
        packet.viewport.output.width,
        packet.viewport.output.height);
    api.clear_color(0.0f, 0.0f, 0.0f, 1.0f);
    api.clear(
        gles3::kColorBufferBit |
        gles3::kDepthBufferBit);
    const float background_scale =
        packet.viewport.central_logical.width > 0
        ? static_cast<float>(viewport_rect.width) /
            static_cast<float>(
                packet.viewport.central_logical.width)
        : 1.0f;
    const WideBackground background_mode =
        layers.background_fill ? WideBackground::Fill
        : packet.viewport.uses_extended_sides ? wide_background_
        : WideBackground::Mirror;
    if (background_mode == WideBackground::Fill) {
        // Cover: the world occupies rows 0..137 of the 320x200 layer and is
        // shown with the VGA 4:3 pixel aspect (x1.2 vertically).
        constexpr double world_rows = 138.0;
        const ProductViewportRect& out = packet.viewport.output;
        double world_w = out.width;
        double world_h = world_w * world_rows * 1.2 / 320.0;
        if (world_h < out.height) {
            world_h = out.height;
            world_w = world_h * 320.0 / (world_rows * 1.2);
        }
        const double full_h = world_h * 200.0 / world_rows;
        ProductViewportRect fill{
            out.x + static_cast<int>((out.width - world_w) / 2.0),
            out.y + out.height - static_cast<int>(full_h),
            static_cast<int>(world_w),
            static_cast<int>(full_h)};
        draw_indexed_layer(api, layers.background, nullptr, fill, 1.0f, false);
        api.viewport(out.x, out.y, out.width, out.height);
    } else if (background_mode == WideBackground::Stretch) {
        draw_indexed_layer(api, layers.background, nullptr, viewport_rect, 1.0f, false);
    } else if (background_mode == WideBackground::Black) {
        // The cleared frame provides the bars.
        draw_indexed_layer(api, layers.background, nullptr,
                           packet.viewport.central_logical, 1.0f, false);
        api.viewport(packet.viewport.output.x, packet.viewport.output.y,
                     packet.viewport.output.width, packet.viewport.output.height);
    } else {
        draw_indexed_layer(
            api, layers.background, nullptr, viewport_rect,
            background_scale,
            packet.viewport.uses_extended_sides);
    }
    // The enhanced view is one stable whole-level mesh through the recovered
    // continuous lens. TREKDAT spans are verification evidence only; they
    // are never joined or upscaled to produce this image.
    (void)upload_scene_mesh(api, *packet.mesh);
    bind_layer(api, 0, &layers.shadow_pixels, static_cast<int>(kFaithfulCarWidth),
               static_cast<int>(kFaithfulShadowHeight), layers.shadow_pixels.data());
    api.viewport(
        viewport_rect.x,
        viewport_rect.y,
        viewport_rect.width,
        viewport_rect.height);
    api.enable(gles3::kDepthTest);
    api.use_program(enhanced_program_);
    api.uniform_1i(
        location(api, 
            enhanced_program_, "u_palette"),
        1);
    api.uniform_1i(
        location(api, 
            enhanced_program_, "u_shadow_mask"),
        0);
    api.uniform_1i(
        location(api, 
            enhanced_program_, "u_shadow_enabled"),
        layers.shadow_visible ? 1 : 0);
    const ProductRecoveredProjection& projection =
        packet.projection;
    const auto uniform = [&](const char* name, float value) {
        api.uniform_1f(
            location(api, enhanced_program_, name),
            value);
    };
    uniform("u_camera_track", projection.camera_track);
    uniform("u_camera_height", projection.camera_height);
    uniform("u_horizon_y", projection.horizon_y);
    uniform("u_lens_gain", projection.lens_gain);
    uniform("u_near_bias", projection.near_bias);
    uniform("u_vanishing_depth", projection.vanishing_depth);
    uniform("u_near_clip", projection.near_clip);
    uniform("u_central_x_scale", projection.central_x_scale);
    ProductViewportRect shadow_viewport{0, 0, 1, 1};
    if (layers.shadow_visible) {
        const auto [shadow_x, shadow_y] =
            layers.interpolated_shadow_position(
                static_cast<float>(packet.sample.alpha));
        shadow_viewport = product_billboard_viewport(
            packet.viewport.central_logical,
            shadow_x, shadow_y,
            kFaithfulCarWidth, kFaithfulShadowHeight);
    }
    uniform("u_shadow_x", static_cast<float>(shadow_viewport.x));
    uniform("u_shadow_y", static_cast<float>(shadow_viewport.y));
    uniform(
        "u_shadow_width",
        static_cast<float>(shadow_viewport.width));
    uniform(
        "u_shadow_height",
        static_cast<float>(shadow_viewport.height));
    uniform("u_shadow_camera_depth", 0.01f);
    api.bind_vertex_array(scene_vao_);
    api.draw_elements(
        gles3::kTriangles,
        static_cast<int>(packet.mesh->indices().size()),
        gles3::kUnsignedInt,
        0);
    const auto clip_depth = [&](float camera_depth) {
        return 2.0f *
                (camera_depth - projection.near_clip) /
                (projection.vanishing_depth -
                 projection.near_clip) -
            1.0f;
    };
    if (layers.ship_visible) {
        const auto [ship_x, ship_y] =
            layers.interpolated_ship_position(
                static_cast<float>(packet.sample.alpha));
        // The original paints every row beyond the ship's own before the
        // ship, so nothing there can cover it. The ship stands at the camera
        // depth (x + 0.10), and a wall stops it one unit short of the next
        // row, whose front faces are at row + 1 + 0.10: then the two depths
        // tie and the wall won. Keep the ship a little in front of them.
        constexpr float kAheadOfNextRow = 0.02f;  // rows: far above depth precision
        const float next_row_front =
            static_cast<float>((packet.sample.discrete_ship.forward_fixed >> 16) + 1u) +
            kProductRoadCellDepthOffset;
        const float ship_depth = std::min(
            0.0f, next_row_front - projection.camera_track - kAheadOfNextRow);
        draw_ship_billboard(
            api, layers.ship_pixels,
            packet.viewport.central_logical,
            ship_x, ship_y, clip_depth(ship_depth));
    }
    if (layers.ghost_visible) {
        const float alpha = static_cast<float>(packet.sample.alpha);
        draw_ghost_billboard(
            api, layers, packet.viewport.central_logical, alpha,
            clip_depth(layers.interpolated_ghost(alpha).depth),
            packet.sample.palette_gain);
    }
    if (layers.wide_cockpit && packet.viewport.uses_extended_sides) {
        // Widescreen: the extended cockpit across the whole width, then
        // the live original centre (gauges, counters) over it.
        draw_wide_cockpit(api, *layers.wide_cockpit, viewport_rect, background_scale);
        draw_indexed_layer(
            api, layers.foreground, &layers.cockpit_mask,
            packet.viewport.central_logical, 1.0f, false);
    } else {
        draw_indexed_layer(
            api, layers.foreground, &layers.cockpit_mask,
            viewport_rect, background_scale,
            packet.viewport.uses_extended_sides);
    }
    if (layers.overlay_visible) {
        draw_indexed_layer(
            api, layers.foreground, &layers.overlay_mask,
            packet.viewport.central_logical, 1.0f, false);
    }
    if (crt > 0.0f) apply_crt(api, packet.viewport.output, viewport_rect, crt);
}

void Gles3Renderer::apply_crt(
    Gles3Api& api,
    const ProductViewportRect& area,
    const ProductViewportRect& picture,
    float strength) {
    api.viewport(area.x, area.y, area.width, area.height);
    api.disable(gles3::kDepthTest);
    api.use_program(crt_program_);
    api.bind_vertex_array(scene_vao_);
    api.uniform_1f(location(api, crt_program_, "u_crt"), strength);
    api.uniform_1f(location(api, crt_program_, "u_rect_y"), static_cast<float>(picture.y));
    api.uniform_1f(location(api, crt_program_, "u_rect_h"), static_cast<float>(picture.height));
    api.uniform_1f(location(api, crt_program_, "u_clip_depth"), 0.0f);
    api.blend_multiply_2x(true);
    api.draw_arrays(gles3::kTriangles, 0, 3);
    api.blend_multiply_2x(false);
}

} // namespace skyroads
