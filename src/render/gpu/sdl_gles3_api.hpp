// Concrete OpenGL ES 3 dispatch used by the SDL product shell.
#pragma once

#include "gles3_renderer.hpp"

namespace skyroads {

class SdlGles3Api final : public Gles3Api {
public:
    uint32_t create_shader(uint32_t type) override;
    void shader_source(
        uint32_t shader, const char* source) override;
    void compile_shader(uint32_t shader) override;
    bool shader_compiled(uint32_t shader) const override;
    std::string shader_log(uint32_t shader) const override;
    void delete_shader(uint32_t shader) override;

    uint32_t create_program() override;
    void attach_shader(
        uint32_t program, uint32_t shader) override;
    void link_program(uint32_t program) override;
    bool program_linked(uint32_t program) const override;
    std::string program_log(uint32_t program) const override;
    void delete_program(uint32_t program) override;
    void use_program(uint32_t program) override;
    int uniform_location(
        uint32_t program, const char* name) override;
    void uniform_1i(int location, int value) override;
    void uniform_1f(int location, float value) override;

    uint32_t create_vertex_array() override;
    void delete_vertex_array(uint32_t vao) override;
    void bind_vertex_array(uint32_t vao) override;
    uint32_t create_buffer() override;
    void delete_buffer(uint32_t buffer) override;
    void bind_buffer(
        uint32_t target, uint32_t buffer) override;
    void buffer_data(
        uint32_t target, std::size_t bytes,
        const void* data, uint32_t usage) override;
    void enable_vertex_attrib_array(uint32_t index) override;
    void vertex_attrib_pointer(
        uint32_t index, int components, uint32_t type,
        bool normalized, std::size_t stride,
        std::size_t offset) override;
    void vertex_attrib_i_pointer(
        uint32_t index, int components, uint32_t type,
        std::size_t stride, std::size_t offset) override;

    uint32_t create_texture() override;
    void delete_texture(uint32_t texture) override;
    void active_texture(uint32_t unit) override;
    void bind_texture(
        uint32_t target, uint32_t texture) override;
    void texture_parameter_i(
        uint32_t target, uint32_t name, int value) override;
    void pixel_store_i(uint32_t name, int value) override;
    void texture_image_2d(
        uint32_t target, int internal_format,
        int width, int height, uint32_t format,
        uint32_t type, const void* pixels) override;

    void viewport(
        int x, int y, int width, int height) override;
    void scissor(int x, int y, int width, int height) override;
    void blend_premultiplied(bool on) override;
    void blend_multiply_2x(bool on) override;
    void clear_color(
        float red, float green, float blue, float alpha) override;
    void clear(uint32_t mask) override;
    void enable(uint32_t capability) override;
    void disable(uint32_t capability) override;
    void draw_arrays(
        uint32_t mode, int first, int count) override;
    void draw_elements(
        uint32_t mode, int count, uint32_t type,
        std::size_t offset) override;
};

} // namespace skyroads
