#include "sdl_gles3_api.hpp"

#include <GLES3/gl3.h>

#include <vector>

namespace skyroads {
namespace {

std::string shader_info_log(GLuint shader) {
    GLint length = 0;
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
    if (length <= 1) return {};
    std::vector<char> text(static_cast<std::size_t>(length));
    GLsizei written = 0;
    glGetShaderInfoLog(
        shader, length, &written, text.data());
    return std::string(
        text.data(), static_cast<std::size_t>(written));
}

std::string program_info_log(GLuint program) {
    GLint length = 0;
    glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
    if (length <= 1) return {};
    std::vector<char> text(static_cast<std::size_t>(length));
    GLsizei written = 0;
    glGetProgramInfoLog(
        program, length, &written, text.data());
    return std::string(
        text.data(), static_cast<std::size_t>(written));
}

} // namespace

uint32_t SdlGles3Api::create_shader(uint32_t type) {
    return glCreateShader(static_cast<GLenum>(type));
}

void SdlGles3Api::shader_source(
    uint32_t shader, const char* source) {
    glShaderSource(shader, 1, &source, nullptr);
}

void SdlGles3Api::compile_shader(uint32_t shader) {
    glCompileShader(shader);
}

bool SdlGles3Api::shader_compiled(uint32_t shader) const {
    GLint status = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
    return status == GL_TRUE;
}

std::string SdlGles3Api::shader_log(uint32_t shader) const {
    return shader_info_log(shader);
}

void SdlGles3Api::delete_shader(uint32_t shader) {
    glDeleteShader(shader);
}

uint32_t SdlGles3Api::create_program() {
    return glCreateProgram();
}

void SdlGles3Api::attach_shader(
    uint32_t program, uint32_t shader) {
    glAttachShader(program, shader);
}

void SdlGles3Api::link_program(uint32_t program) {
    glLinkProgram(program);
}

bool SdlGles3Api::program_linked(uint32_t program) const {
    GLint status = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &status);
    return status == GL_TRUE;
}

std::string SdlGles3Api::program_log(uint32_t program) const {
    return program_info_log(program);
}

void SdlGles3Api::delete_program(uint32_t program) {
    glDeleteProgram(program);
}

void SdlGles3Api::use_program(uint32_t program) {
    glUseProgram(program);
}

int SdlGles3Api::uniform_location(
    uint32_t program, const char* name) {
    return glGetUniformLocation(program, name);
}

void SdlGles3Api::uniform_1i(int location, int value) {
    glUniform1i(location, value);
}

void SdlGles3Api::uniform_1f(int location, float value) {
    glUniform1f(location, value);
}

uint32_t SdlGles3Api::create_vertex_array() {
    GLuint value = 0;
    glGenVertexArrays(1, &value);
    return value;
}

void SdlGles3Api::delete_vertex_array(uint32_t vao) {
    glDeleteVertexArrays(1, &vao);
}

void SdlGles3Api::bind_vertex_array(uint32_t vao) {
    glBindVertexArray(vao);
}

uint32_t SdlGles3Api::create_buffer() {
    GLuint value = 0;
    glGenBuffers(1, &value);
    return value;
}

void SdlGles3Api::delete_buffer(uint32_t buffer) {
    glDeleteBuffers(1, &buffer);
}

void SdlGles3Api::bind_buffer(
    uint32_t target, uint32_t buffer) {
    glBindBuffer(static_cast<GLenum>(target), buffer);
}

void SdlGles3Api::buffer_data(
    uint32_t target, std::size_t bytes,
    const void* data, uint32_t usage) {
    glBufferData(
        static_cast<GLenum>(target),
        static_cast<GLsizeiptr>(bytes),
        data,
        static_cast<GLenum>(usage));
}

void SdlGles3Api::enable_vertex_attrib_array(uint32_t index) {
    glEnableVertexAttribArray(index);
}

void SdlGles3Api::vertex_attrib_pointer(
    uint32_t index, int components, uint32_t type,
    bool normalized, std::size_t stride,
    std::size_t offset) {
    glVertexAttribPointer(
        index, components, static_cast<GLenum>(type),
        normalized ? GL_TRUE : GL_FALSE,
        static_cast<GLsizei>(stride),
        reinterpret_cast<const void*>(offset));
}

void SdlGles3Api::vertex_attrib_i_pointer(
    uint32_t index, int components, uint32_t type,
    std::size_t stride, std::size_t offset) {
    glVertexAttribIPointer(
        index, components, static_cast<GLenum>(type),
        static_cast<GLsizei>(stride),
        reinterpret_cast<const void*>(offset));
}

uint32_t SdlGles3Api::create_texture() {
    GLuint value = 0;
    glGenTextures(1, &value);
    return value;
}

void SdlGles3Api::delete_texture(uint32_t texture) {
    glDeleteTextures(1, &texture);
}

void SdlGles3Api::active_texture(uint32_t unit) {
    glActiveTexture(static_cast<GLenum>(unit));
}

void SdlGles3Api::bind_texture(
    uint32_t target, uint32_t texture) {
    glBindTexture(static_cast<GLenum>(target), texture);
}

void SdlGles3Api::texture_parameter_i(
    uint32_t target, uint32_t name, int value) {
    glTexParameteri(
        static_cast<GLenum>(target),
        static_cast<GLenum>(name),
        value);
}

void SdlGles3Api::pixel_store_i(uint32_t name, int value) {
    glPixelStorei(static_cast<GLenum>(name), value);
}

void SdlGles3Api::texture_image_2d(
    uint32_t target, int internal_format,
    int width, int height, uint32_t format,
    uint32_t type, const void* pixels) {
    glTexImage2D(
        static_cast<GLenum>(target), 0,
        internal_format, width, height, 0,
        static_cast<GLenum>(format),
        static_cast<GLenum>(type), pixels);
}

void SdlGles3Api::viewport(
    int x, int y, int width, int height) {
    glViewport(x, y, width, height);
}

void SdlGles3Api::scissor(int x, int y, int width, int height) {
    glScissor(x, y, width, height);
}

void SdlGles3Api::blend_premultiplied(bool on) {
    if (on) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    } else {
        glDisable(GL_BLEND);
    }
}

void SdlGles3Api::blend_multiply_2x(bool on) {
    if (on) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);
    } else {
        glDisable(GL_BLEND);
    }
}

void SdlGles3Api::clear_color(
    float red, float green, float blue, float alpha) {
    glClearColor(red, green, blue, alpha);
}

void SdlGles3Api::clear(uint32_t mask) {
    glClear(static_cast<GLbitfield>(mask));
}

void SdlGles3Api::enable(uint32_t capability) {
    glEnable(static_cast<GLenum>(capability));
}

void SdlGles3Api::disable(uint32_t capability) {
    glDisable(static_cast<GLenum>(capability));
}

void SdlGles3Api::draw_arrays(
    uint32_t mode, int first, int count) {
    glDrawArrays(
        static_cast<GLenum>(mode), first, count);
}

void SdlGles3Api::draw_elements(
    uint32_t mode, int count, uint32_t type,
    std::size_t offset) {
    glDrawElements(
        static_cast<GLenum>(mode), count,
        static_cast<GLenum>(type),
        reinterpret_cast<const void*>(offset));
}

} // namespace skyroads
