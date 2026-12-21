// The WebAssembly half of examples/scene3d.cpp: a lit, spinning cube drawn with
// WebGL2 (OpenGL ES 3). It only draws; every setting comes from the server
// through params(). Built by mywicked_add_wasm_module() in CMakeLists.txt and
// compiled into the scene3d server binary.
#include <mw/canvas_view.hpp>

#include <GLES3/gl3.h>
#include <emscripten/html5.h>

#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

namespace {

using Mat4 = std::array<float, 16>;  // column-major, as GL expects

Mat4 multiply(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int c = 0; c < 4; ++c)
        for (int row = 0; row < 4; ++row)
            for (int k = 0; k < 4; ++k) r[c * 4 + row] += a[k * 4 + row] * b[c * 4 + k];
    return r;
}

Mat4 perspective(float fovy, float aspect, float near, float far) {
    float f = 1.0f / std::tan(fovy / 2);
    return {f / aspect, 0, 0, 0, 0, f, 0, 0, 0, 0, (far + near) / (near - far), -1, 0, 0, 2 * far * near / (near - far), 0};
}

Mat4 translate(float x, float y, float z) { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1}; }

Mat4 rotate_y(float a) {
    float c = std::cos(a), s = std::sin(a);
    return {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1};
}

Mat4 rotate_x(float a) {
    float c = std::cos(a), s = std::sin(a);
    return {1, 0, 0, 0, 0, c, s, 0, 0, -s, c, 0, 0, 0, 0, 1};
}

Mat4 scale(float k) { return {k, 0, 0, 0, 0, k, 0, 0, 0, 0, k, 0, 0, 0, 0, 1}; }

constexpr const char* kVertex = R"(#version 300 es
layout(location = 0) in vec3 pos;
layout(location = 1) in vec3 normal;
uniform mat4 mvp;
uniform mat4 model;
out vec3 v_normal;
void main() {
    v_normal = mat3(model) * normal;
    gl_Position = mvp * vec4(pos, 1.0);
})";

constexpr const char* kFragment = R"(#version 300 es
precision mediump float;
in vec3 v_normal;
uniform vec3 color;
out vec4 frag;
void main() {
    vec3 light = normalize(vec3(0.5, 0.8, 1.0));
    float diffuse = max(dot(normalize(v_normal), light), 0.0);
    frag = vec4(color * (0.35 + 0.65 * diffuse), 1.0);
})";

GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        throw std::runtime_error(std::string("shader: ") + log);
    }
    return s;
}

// 6 faces x 2 triangles x 3 vertices; position then normal.
std::array<float, 216> cube_vertices() {
    std::array<float, 216> v{};
    std::size_t i = 0;
    for (int axis = 0; axis < 3; ++axis) {
        for (float side : {-1.f, 1.f}) {
            float n[3] = {0, 0, 0};
            n[axis] = side;
            int u = (axis + 1) % 3, w = (axis + 2) % 3;
            float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
            int order[6] = {0, 1, 2, 0, 2, 3};
            if (side < 0) std::swap(order[1], order[2]), std::swap(order[4], order[5]);
            for (int k : order) {
                float p[3];
                p[axis] = side;
                p[u] = corners[k][0];
                p[w] = corners[k][1];
                for (float c : p) v[i++] = c * 0.5f;
                for (float c : n) v[i++] = c;
            }
        }
    }
    return v;
}

class Cube : public mw::wasm::CanvasView {
public:
    void start(const std::string& canvas_id) override {
        EmscriptenWebGLContextAttributes attrs;
        emscripten_webgl_init_context_attributes(&attrs);
        attrs.majorVersion = 2;
        attrs.antialias = true;
        selector_ = "#" + canvas_id;
        ctx_ = emscripten_webgl_create_context(selector_.c_str(), &attrs);
        if (ctx_ <= 0) throw std::runtime_error("WebGL2 is not available on " + selector_);
        emscripten_webgl_make_context_current(ctx_);

        GLuint program = glCreateProgram();
        glAttachShader(program, compile(GL_VERTEX_SHADER, kVertex));
        glAttachShader(program, compile(GL_FRAGMENT_SHADER, kFragment));
        glLinkProgram(program);
        glUseProgram(program);
        u_mvp_ = glGetUniformLocation(program, "mvp");
        u_model_ = glGetUniformLocation(program, "model");
        u_color_ = glGetUniformLocation(program, "color");

        auto verts = cube_vertices();
        GLuint vao, vbo;
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        glGenBuffers(1, &vbo);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof verts, verts.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
        glEnable(GL_DEPTH_TEST);
    }

    void params(const mw::wasm::CanvasParams& p) override {
        speed_ = p.number("speed", 0.25);  // turns per second
        size_ = p.number("size", 1.0);
        auto c = p.color("color", {0.9f, 0.45f, 0.2f});
        color_ = {c.r, c.g, c.b};
    }

    void frame(double /*t*/, double dt) override {
        angle_ += dt * speed_ * 2 * M_PI;
        emscripten_webgl_make_context_current(ctx_);
        int w = 0, h = 0;
        emscripten_get_canvas_element_size(selector_.c_str(), &w, &h);
        glViewport(0, 0, w, h);
        glClearColor(0.08f, 0.08f, 0.1f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        Mat4 model = multiply(rotate_x(0.5f), multiply(rotate_y(static_cast<float>(angle_)), scale(static_cast<float>(size_))));
        Mat4 mvp = multiply(perspective(0.8f, h ? float(w) / h : 1, 0.1f, 20), multiply(translate(0, 0, -3), model));
        glUniformMatrix4fv(u_mvp_, 1, GL_FALSE, mvp.data());
        glUniformMatrix4fv(u_model_, 1, GL_FALSE, model.data());
        glUniform3f(u_color_, color_[0], color_[1], color_[2]);
        glDrawArrays(GL_TRIANGLES, 0, 36);
    }

private:
    std::string selector_;
    EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx_ = 0;
    GLint u_mvp_ = -1, u_model_ = -1, u_color_ = -1;
    double angle_ = 0, speed_ = 0.25, size_ = 1;
    std::array<float, 3> color_{0.9f, 0.45f, 0.2f};
};

}  // namespace

MW_CANVAS_VIEW("cube", Cube);
