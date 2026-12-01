#include "gles3_renderer.hpp"
#include "product_presentation.hpp"
#include "product_scene_mesh.hpp"
#include "roads_archive.hpp"

#include <EGL/egl.h>
#include <GLES3/gl3.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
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

std::string shader_log(GLuint shader) {
    GLint length = 0;
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
    if (length <= 1) return {};
    std::vector<char> bytes(static_cast<std::size_t>(length));
    GLsizei written = 0;
    glGetShaderInfoLog(shader, length, &written, bytes.data());
    return std::string(
        bytes.data(), static_cast<std::size_t>(written));
}

std::string program_log(GLuint program) {
    GLint length = 0;
    glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
    if (length <= 1) return {};
    std::vector<char> bytes(static_cast<std::size_t>(length));
    GLsizei written = 0;
    glGetProgramInfoLog(program, length, &written, bytes.data());
    return std::string(
        bytes.data(), static_cast<std::size_t>(written));
}

class RealGles3 final : public skyroads::Gles3Api {
public:
    uint32_t create_shader(uint32_t type) override {
        return glCreateShader(static_cast<GLenum>(type));
    }

    void shader_source(
        uint32_t shader, const char* source) override {
        glShaderSource(shader, 1, &source, nullptr);
    }

    void compile_shader(uint32_t shader) override {
        glCompileShader(shader);
    }

    bool shader_compiled(uint32_t shader) const override {
        GLint status = GL_FALSE;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
        return status == GL_TRUE;
    }

    std::string shader_log(uint32_t shader) const override {
        return ::shader_log(shader);
    }

    void delete_shader(uint32_t shader) override {
        glDeleteShader(shader);
    }

    uint32_t create_program() override {
        return glCreateProgram();
    }

    void attach_shader(
        uint32_t program, uint32_t shader) override {
        glAttachShader(program, shader);
    }

    void link_program(uint32_t program) override {
        glLinkProgram(program);
    }

    bool program_linked(uint32_t program) const override {
        GLint status = GL_FALSE;
        glGetProgramiv(program, GL_LINK_STATUS, &status);
        return status == GL_TRUE;
    }

    std::string program_log(uint32_t program) const override {
        return ::program_log(program);
    }

    void delete_program(uint32_t program) override {
        glDeleteProgram(program);
    }

    void use_program(uint32_t program) override {
        glUseProgram(program);
    }

    int uniform_location(
        uint32_t program, const char* name) override {
        return glGetUniformLocation(program, name);
    }

    void uniform_1i(int location, int value) override {
        glUniform1i(location, value);
    }

    void uniform_1f(int location, float value) override {
        glUniform1f(location, value);
    }

    uint32_t create_vertex_array() override {
        GLuint value = 0;
        glGenVertexArrays(1, &value);
        return value;
    }

    void delete_vertex_array(uint32_t vao) override {
        glDeleteVertexArrays(1, &vao);
    }

    void bind_vertex_array(uint32_t vao) override {
        glBindVertexArray(vao);
    }

    uint32_t create_buffer() override {
        GLuint value = 0;
        glGenBuffers(1, &value);
        return value;
    }

    void delete_buffer(uint32_t buffer) override {
        glDeleteBuffers(1, &buffer);
    }

    void bind_buffer(
        uint32_t target, uint32_t buffer) override {
        glBindBuffer(static_cast<GLenum>(target), buffer);
    }

    void buffer_data(
        uint32_t target, std::size_t bytes,
        const void* data, uint32_t usage) override {
        glBufferData(
            static_cast<GLenum>(target),
            static_cast<GLsizeiptr>(bytes),
            data,
            static_cast<GLenum>(usage));
    }

    void enable_vertex_attrib_array(uint32_t index) override {
        glEnableVertexAttribArray(index);
    }

    void vertex_attrib_pointer(
        uint32_t index, int components, uint32_t type,
        bool normalized, std::size_t stride,
        std::size_t offset) override {
        glVertexAttribPointer(
            index,
            components,
            static_cast<GLenum>(type),
            normalized ? GL_TRUE : GL_FALSE,
            static_cast<GLsizei>(stride),
            reinterpret_cast<const void*>(offset));
    }

    void vertex_attrib_i_pointer(
        uint32_t index, int components, uint32_t type,
        std::size_t stride, std::size_t offset) override {
        glVertexAttribIPointer(
            index,
            components,
            static_cast<GLenum>(type),
            static_cast<GLsizei>(stride),
            reinterpret_cast<const void*>(offset));
    }

    uint32_t create_texture() override {
        GLuint value = 0;
        glGenTextures(1, &value);
        return value;
    }

    void delete_texture(uint32_t texture) override {
        glDeleteTextures(1, &texture);
    }

    void active_texture(uint32_t unit) override {
        glActiveTexture(static_cast<GLenum>(unit));
    }

    void bind_texture(
        uint32_t target, uint32_t texture) override {
        glBindTexture(static_cast<GLenum>(target), texture);
    }

    void texture_parameter_i(
        uint32_t target, uint32_t name, int value) override {
        glTexParameteri(
            static_cast<GLenum>(target),
            static_cast<GLenum>(name),
            value);
    }

    void pixel_store_i(uint32_t name, int value) override {
        glPixelStorei(static_cast<GLenum>(name), value);
    }

    void texture_image_2d(
        uint32_t target, int internal_format,
        int width, int height, uint32_t format,
        uint32_t type, const void* pixels) override {
        glTexImage2D(
            static_cast<GLenum>(target),
            0,
            internal_format,
            width,
            height,
            0,
            static_cast<GLenum>(format),
            static_cast<GLenum>(type),
            pixels);
    }

    void viewport(
        int x, int y, int width, int height) override {
        glViewport(x, y, width, height);
    }

    void clear_color(
        float red, float green, float blue, float alpha) override {
        glClearColor(red, green, blue, alpha);
    }

    void clear(uint32_t mask) override {
        glClear(static_cast<GLbitfield>(mask));
    }

    void enable(uint32_t capability) override {
        glEnable(static_cast<GLenum>(capability));
    }

    void disable(uint32_t capability) override {
        glDisable(static_cast<GLenum>(capability));
    }

    void draw_arrays(
        uint32_t mode, int first, int count) override {
        glDrawArrays(static_cast<GLenum>(mode), first, count);
    }

    void draw_elements(
        uint32_t mode, int count, uint32_t type,
        std::size_t offset) override {
        glDrawElements(
            static_cast<GLenum>(mode),
            count,
            static_cast<GLenum>(type),
            reinterpret_cast<const void*>(offset));
    }
};

class EglPbuffer {
public:
    EglPbuffer() {
        display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (display_ == EGL_NO_DISPLAY) {
            throw std::runtime_error("eglGetDisplay failed");
        }
        EGLint major = 0;
        EGLint minor = 0;
        if (eglInitialize(display_, &major, &minor) != EGL_TRUE) {
            throw std::runtime_error("eglInitialize failed");
        }
        if (eglBindAPI(EGL_OPENGL_ES_API) != EGL_TRUE) {
            throw std::runtime_error("eglBindAPI failed");
        }
        const EGLint config_attributes[] = {
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
            EGL_RED_SIZE, 8,
            EGL_GREEN_SIZE, 8,
            EGL_BLUE_SIZE, 8,
            EGL_DEPTH_SIZE, 16,
            EGL_NONE,
        };
        EGLConfig config = nullptr;
        EGLint count = 0;
        if (eglChooseConfig(
                display_, config_attributes,
                &config, 1, &count) != EGL_TRUE ||
            count != 1) {
            throw std::runtime_error(
                "EGL ES3 pbuffer config unavailable");
        }
        const EGLint surface_attributes[] = {
            EGL_WIDTH, 64,
            EGL_HEIGHT, 64,
            EGL_NONE,
        };
        surface_ = eglCreatePbufferSurface(
            display_, config, surface_attributes);
        if (surface_ == EGL_NO_SURFACE) {
            throw std::runtime_error(
                "eglCreatePbufferSurface failed");
        }
        const EGLint context_attributes[] = {
            EGL_CONTEXT_CLIENT_VERSION, 3,
            EGL_NONE,
        };
        context_ = eglCreateContext(
            display_, config, EGL_NO_CONTEXT,
            context_attributes);
        if (context_ == EGL_NO_CONTEXT) {
            throw std::runtime_error(
                "eglCreateContext ES3 failed");
        }
        if (eglMakeCurrent(
                display_, surface_, surface_, context_) != EGL_TRUE) {
            throw std::runtime_error("eglMakeCurrent failed");
        }
    }

    ~EglPbuffer() {
        if (display_ != EGL_NO_DISPLAY) {
            eglMakeCurrent(
                display_,
                EGL_NO_SURFACE,
                EGL_NO_SURFACE,
                EGL_NO_CONTEXT);
            if (context_ != EGL_NO_CONTEXT) {
                eglDestroyContext(display_, context_);
            }
            if (surface_ != EGL_NO_SURFACE) {
                eglDestroySurface(display_, surface_);
            }
            eglTerminate(display_);
        }
    }

private:
    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLSurface surface_ = EGL_NO_SURFACE;
    EGLContext context_ = EGL_NO_CONTEXT;
};

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: gles3_hidden_context_smoke ROADS.LZS\n";
        return 2;
    }
    try {
        EglPbuffer context;
        GLint major = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        if (major < 3) {
            throw std::runtime_error(
                "current GLES context is older than 3.0");
        }

        RealGles3 api;
        skyroads::Gles3Renderer renderer;
        renderer.create_context_resources(api);

        skyroads::GameplayPalette palette{};
        palette[1] = {63, 0, 0};
        skyroads::IndexedFrame indices{};
        indices.fill(1);
        const auto faithful_viewport =
            skyroads::make_product_viewport_layout(
                {64, 64,
                 skyroads::ProductPresentationMode::FaithfulIndexed,
                 skyroads::ProductPixelAspect::VgaCorrected4x3,
                 false});
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        renderer.draw_faithful_indexed(
            api, indices, palette, faithful_viewport);
        glFinish();
        std::array<uint8_t, 4> center{};
        glReadPixels(
            32, 32, 1, 1,
            GL_RGBA, GL_UNSIGNED_BYTE, center.data());
        const GLenum faithful_error = glGetError();
        if (faithful_error != GL_NO_ERROR ||
            center[0] < 250u ||
            center[1] > 2u ||
            center[2] > 2u) {
            throw std::runtime_error(
                "hidden faithful indexed draw differs");
        }

        const skyroads::RoadsArchive roads =
            skyroads::RoadsArchive::parse(read_file(argv[1]));
        const skyroads::DecodedRoadLevel level = roads.decode(1);
        const auto geometry =
            skyroads::DecodedLevelGeometry::decode(level, 0);
        const auto mesh =
            skyroads::build_product_scene_mesh(geometry);
        const skyroads::GameplayConfig config{
            static_cast<uint16_t>(level.rows.size()),
            level.config.gravity,
            level.config.oxygen_time,
            level.config.fuel_distance,
            false,
        };
        const skyroads::GameplaySceneBuilder builder(
            geometry, palette, config);
        skyroads::GameplayState state =
            skyroads::initial_gameplay_state(config);
        skyroads::GameplayPersistent persistent{};
        const auto previous = builder.build(state, persistent, 1);
        state.position.x += UINT32_C(0x2000);
        const auto current = builder.build(state, persistent, 2);
        const auto packet =
            skyroads::make_product_presentation_packet(
                mesh,
                previous,
                current,
                0.5,
                {64, 64,
                 skyroads::ProductPresentationMode::EnhancedGeometry,
                 skyroads::ProductPixelAspect::VgaCorrected4x3,
                 true});
        skyroads::ProductEnhancedRasterLayers raster_layers{};
        raster_layers.background.fill(1);
        for (std::size_t y = 138;
             y < skyroads::kFaithfulHeight; ++y) {
            for (std::size_t x = 0;
                 x < skyroads::kFaithfulWidth; ++x) {
                raster_layers.cockpit_mask[
                    y * skyroads::kFaithfulWidth + x] = 1;
            }
        }
        renderer.draw_enhanced(api, packet, raster_layers);
        glFinish();
        std::array<uint8_t, 4> enhanced_background{};
        std::array<uint8_t, 4> enhanced_dashboard{};
        glReadPixels(
            2, 54, 1, 1,
            GL_RGBA, GL_UNSIGNED_BYTE,
            enhanced_background.data());
        glReadPixels(
            2, 9, 1, 1,
            GL_RGBA, GL_UNSIGNED_BYTE,
            enhanced_dashboard.data());
        const GLenum enhanced_error = glGetError();
        if (enhanced_error != GL_NO_ERROR) {
            throw std::runtime_error(
                "hidden enhanced draw produced a GLES error");
        }
        if (enhanced_background[0] < 250u ||
            enhanced_background[1] > 2u ||
            enhanced_background[2] > 2u ||
            enhanced_dashboard[0] > 2u ||
            enhanced_dashboard[1] > 2u ||
            enhanced_dashboard[2] > 2u) {
            throw std::runtime_error(
                "enhanced indexed layer composition differs");
        }

        renderer.destroy_context_resources(api);
        std::cout
            << "PASS gles3-hidden-context"
            << " gles_major=" << major
            << " faithful_center="
            << static_cast<unsigned>(center[0]) << ","
            << static_cast<unsigned>(center[1]) << ","
            << static_cast<unsigned>(center[2]) << ","
            << static_cast<unsigned>(center[3])
            << " mesh_indices=" << mesh->indices().size()
            << " shader_programs=2"
            << " draws=faithful+enhanced"
            << " gl_errors=0"
            << " pixel_parity_claim=no\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr
            << "FAIL gles3-hidden-context: "
            << error.what()
            << " egl_error=0x" << std::hex
            << eglGetError() << std::dec << "\n";
        return 1;
    }
}
