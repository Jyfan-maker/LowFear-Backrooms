// Low-fear Backrooms - first-person procedural scene
// C++17 + OpenGL 3.3 Core + GLFW + GLAD + GLM.  No engines, no model/image loaders.
#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "Shader.h"
#include "Camera.h"
#include "Level.h"

#include <iostream>
#include <vector>
#include <string>
#include <cstdlib>
#include <ctime>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <cstdint>

// ---------- tiny PNG writer (no external image libraries) ----------
#include <zlib.h>
static void writePNG(const std::string& path, int w, int h, const unsigned char* rgb) {
    auto be32 = [](uint32_t v) { return (uint8_t)((v>>24)&255); }; // helper unused
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return;
    auto put32 = [&](uint32_t v) {
        unsigned char b[4] = { (uint8_t)(v>>24), (uint8_t)(v>>16), (uint8_t)(v>>8), (uint8_t)v };
        fwrite(b, 1, 4, f);
    };
    auto chunk = [&](const char* type, const unsigned char* data, size_t len) {
        put32((uint32_t)len);
        fwrite(type, 1, 4, f);
        fwrite(data, 1, len, f);
        uint32_t crc = (uint32_t)crc32(0, (const Bytef*)type, 4);
        crc = (uint32_t)crc32(crc, data, (uInt)len);
        put32(crc);
    };
    unsigned char ihdr[13] = {
        (uint8_t)(w>>24),(uint8_t)(w>>16),(uint8_t)(w>>8),(uint8_t)w,
        (uint8_t)(h>>24),(uint8_t)(h>>16),(uint8_t)(h>>8),(uint8_t)h,
        8, 2, 0, 0, 0
    };
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    chunk("IHDR", ihdr, 13);
    std::vector<unsigned char> raw;
    raw.reserve((size_t)w * h * 3 + h);
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), rgb + (size_t)y * w * 3, rgb + (size_t)y * w * 3 + (size_t)w * 3);
    }
    uLongf clen = compressBound((uLong)raw.size());
    std::vector<unsigned char> comp(clen);
    compress2(comp.data(), &clen, raw.data(), (uLong)raw.size(), Z_BEST_SPEED);
    chunk("IDAT", comp.data(), clen);
    chunk("IEND", nullptr, 0);
    fclose(f);
}

static void captureFrame(const std::string& path, int w, int h) {
    std::vector<unsigned char> pixels((size_t)w * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    std::vector<unsigned char> rgb((size_t)w * h * 3);
    for (int y = 0; y < h; ++y) {
        int sy = h - 1 - y; // flip vertically
        for (int x = 0; x < w; ++x) {
            rgb[((size_t)y * w + x) * 3 + 0] = pixels[((size_t)sy * w + x) * 4 + 0];
            rgb[((size_t)y * w + x) * 3 + 1] = pixels[((size_t)sy * w + x) * 4 + 1];
            rgb[((size_t)y * w + x) * 3 + 2] = pixels[((size_t)sy * w + x) * 4 + 2];
        }
    }
    writePNG(path, w, h, rgb.data());
}

// ---------- settings ----------
static const int SCR_W = 1000, SCR_H = 700;
static bool autoCapture = false;
static std::vector<std::pair<glm::vec3, float>> captureViews; // position + yaw
static size_t captureIndex = 0;
static double captureTimer = 0.0;

Camera camera(glm::vec3(0.0f, 1.65f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f), -90.0f, 0.0f);
static bool firstMouse = true;
static float lastX = SCR_W / 2.0f, lastY = SCR_H / 2.0f;
static float deltaTime = 0.0f, lastFrame = 0.0f;

void framebuffer_size_callback(GLFWwindow*, int w, int h) { glViewport(0, 0, w, h); }
void mouse_callback(GLFWwindow*, double x, double y) {
    if (firstMouse) { lastX = (float)x; lastY = (float)y; firstMouse = false; }
    float ox = (float)x - lastX, oy = lastY - (float)y;
    lastX = (float)x; lastY = (float)y;
    camera.ProcessMouseMovement(ox, oy);
}

static Level level;

void processInput(GLFWwindow* window) {
    if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
        glfwSetWindowShouldClose(window, true);

    float v = camera.MovementSpeed * deltaTime;
    glm::vec3 flatFront = glm::normalize(glm::vec3(camera.Front.x, 0.0f, camera.Front.z));
    glm::vec3 flatRight = glm::normalize(glm::cross(flatFront, glm::vec3(0, 1, 0)));
    glm::vec3 move(0.0f);
    if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) move += flatFront;
    if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) move -= flatFront;
    if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) move += flatRight;
    if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS) move -= flatRight;
    if (glm::length(move) > 0.0f) {
        move = glm::normalize(move) * v;
        // Slide along walls: test X and Z separately.
        glm::vec3 p = camera.Position;
        if (level.canStand(p.x + move.x, p.z, 0.32f)) p.x += move.x;
        if (level.canStand(p.x, p.z + move.z, 0.32f)) p.z += move.z;
        camera.Position = p;
    }
    // stay at eye height above the (possibly sloped) floor
    float targetY = level.floorHeight(camera.Position.x, camera.Position.z) + 1.65f;
    camera.Position.y += (targetY - camera.Position.y) * glm::min(1.0f, deltaTime * 10.0f);

    static bool f9last = false;
    bool f9 = glfwGetKey(window, GLFW_KEY_F9) == GLFW_PRESS;
    if (f9 && !f9last) {
        std::ostringstream ss; ss << "screenshots/manual_" << std::time(nullptr) << ".png";
        captureFrame(ss.str(), SCR_W, SCR_H);
    }
    f9last = f9;
}

// Build minimap geometry: flat quads representing floor tiles + a player dot.
struct MapVertex { float x, y, z; float r, g, b, a; };
static std::vector<MapVertex> mapVerts;

void buildMinimapGeometry() {
    mapVerts.clear();
    const float tile = 1.0f;
    for (int x = 0; x < Level::W; ++x) {
        for (int y = 0; y < Level::H; ++y) {
            if (!level.floor[x][y]) continue;
            float fx = (float)x * tile, fy = (float)y * tile;
            auto add = [&](float px, float py, float r, float g, float b, float a) {
                mapVerts.push_back({px, py, 0.0f, r, g, b, a});
            };
            float r = 0.72f, g = 0.72f, b = 0.55f, a = 0.85f;
            add(fx, fy, r,g,b,a); add(fx+tile, fy, r,g,b,a); add(fx+tile, fy+tile, r,g,b,a);
            add(fx, fy, r,g,b,a); add(fx+tile, fy+tile, r,g,b,a); add(fx, fy+tile, r,g,b,a);
        }
    }
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) if (std::string(argv[i]) == "--capture") autoCapture = true;

    if (!glfwInit()) { std::cout << "Failed to init GLFW" << std::endl; return -1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* window = glfwCreateWindow(SCR_W, SCR_H, "Backrooms - initializing...", nullptr, nullptr);
    if (!window) { std::cout << "Failed to create window" << std::endl; glfwTerminate(); return -1; }
    glfwMakeContextCurrent(window);
    glfwSetFramebufferSizeCallback(window, framebuffer_size_callback);
    glfwSetCursorPosCallback(window, mouse_callback);
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        std::cout << "Failed to init GLAD" << std::endl; return -1;
    }
    glEnable(GL_DEPTH_TEST);

    unsigned seed = (unsigned)std::time(nullptr);
    level.generate(seed);
    camera.Position = level.spawn;
    std::cout << "Layout seed: " << seed << ", floor tiles: " << level.countFloor()
              << ", lamps: " << level.lights.size() << std::endl;
    buildMinimapGeometry();

    Shader sceneShader("shaders/scene.vert", "shaders/scene.frag");
    Shader mapShader("shaders/minimap.vert", "shaders/minimap.frag");

    // Scene VAO/VBO (interleaved: pos3 normal3 uv2 surface1)
    unsigned int VAO, VBO;
    glGenVertexArrays(1, &VAO); glGenBuffers(1, &VBO);
    glBindVertexArray(VAO); glBindBuffer(GL_ARRAY_BUFFER, VBO);
    glBufferData(GL_ARRAY_BUFFER, level.vertices.size() * sizeof(Vertex), level.vertices.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, normal));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, uv));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, surface));
    glEnableVertexAttribArray(3);

    // Minimap VAO/VBO
    unsigned int mapVAO, mapVBO;
    glGenVertexArrays(1, &mapVAO); glGenBuffers(1, &mapVBO);
    glBindVertexArray(mapVAO); glBindBuffer(GL_ARRAY_BUFFER, mapVBO);
    glBufferData(GL_ARRAY_BUFFER, mapVerts.size() * sizeof(MapVertex), mapVerts.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(MapVertex), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(MapVertex), (void*)(3*sizeof(float)));
    glEnableVertexAttribArray(1);

    // Player dot VBO (updated each frame)
    unsigned int dotVAO, dotVBO;
    MapVertex dot = {0,0,0.1f, 1.0f,0.2f,0.2f,1.0f};
    glGenVertexArrays(1, &dotVAO); glGenBuffers(1, &dotVBO);
    glBindVertexArray(dotVAO); glBindBuffer(GL_ARRAY_BUFFER, dotVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(MapVertex), &dot, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(MapVertex), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(MapVertex), (void*)(3*sizeof(float)));
    glEnableVertexAttribArray(1);

    // Auto-capture viewpoints: different areas / lighting conditions.
    if (autoCapture) {
        glm::vec3 p = level.spawn;
        captureViews.push_back({p, -90.0f});
        captureViews.push_back({p, 0.0f});
        for (int x = 2; x < Level::W - 2 && captureViews.size() < 6; x += 3) {
            for (int y = 2; y < Level::H - 2; ++y) {
                if (level.floor[x][y]) {
                    glm::vec3 c = level.cellCenter(x, y) + glm::vec3(0, 1.65f, 0);
                    captureViews.push_back({c, (float)((x + y) % 4) * 90.0f - 90.0f});
                    break;
                }
            }
        }
    }

    glm::vec3 fogColor = glm::vec3(0.13f, 0.14f, 0.12f);
    float fogDensity = 0.055f;

    // FPS / title refresh
    double lastTitle = 0.0;
    int frameCount = 0;
    double fps = 0.0;

    // minimap projection (orthographic, looking down -Z)
    glm::mat4 mapProj = glm::ortho(0.0f, (float)Level::W, 0.0f, (float)Level::H, -1.0f, 1.0f);
    glm::mat4 mapView = glm::mat4(1.0f);

    while (!glfwWindowShouldClose(window)) {
        float current = (float)glfwGetTime();
        deltaTime = current - lastFrame; lastFrame = current;

        processInput(window);

        // auto-capture mode: teleport through predefined views
        if (autoCapture && captureIndex < captureViews.size()) {
            camera.Position = captureViews[captureIndex].first;
            camera.Yaw = captureViews[captureIndex].second;
            camera.updateCameraVectorsPublic();
            captureTimer += deltaTime;
            if (captureTimer > 0.6) {
                std::ostringstream ss;
                ss << "screenshots/scene_" << (captureIndex + 1) << ".png";
                captureFrame(ss.str(), SCR_W, SCR_H);
                std::cout << "captured " << ss.str() << std::endl;
                ++captureIndex; captureTimer = 0.0;
            }
        }

        glClearColor(fogColor.r, fogColor.g, fogColor.b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        // ---- main scene ----
        glViewport(0, 0, SCR_W, SCR_H);
        glEnable(GL_DEPTH_TEST);
        sceneShader.use();
        glm::mat4 model = glm::mat4(1.0f);
        glm::mat4 view = camera.GetViewMatrix();
        glm::mat4 proj = glm::perspective(glm::radians(camera.Zoom), (float)SCR_W / SCR_H, 0.1f, 200.0f);
        sceneShader.setMat4("model", model);
        sceneShader.setMat4("view", view);
        sceneShader.setMat4("projection", proj);
        sceneShader.setVec3("viewPos", camera.Position);
        sceneShader.setFloat("time", current);
        sceneShader.setFloat("flicker", 0.35f);
        sceneShader.setVec3("fogColor", fogColor);
        sceneShader.setFloat("fogDensity", fogDensity);
        int n = (int)level.lights.size();
        sceneShader.setInt("lampCount", n);
        for (int i = 0; i < n && i < 16; ++i) {
            std::ostringstream p, c;
            p << "lampPositions[" << i << "]"; c << "lampColors[" << i << "]";
            sceneShader.setVec3(p.str(), level.lights[i]);
            sceneShader.setVec3(c.str(), glm::vec3(1.0f, 0.88f, 0.60f));
        }
        glBindVertexArray(VAO);
        glDrawArrays(GL_TRIANGLES, 0, (int)level.vertices.size());

        // ---- minimap in the top-right corner ----
        int mw = 230, mh = 230, mx = SCR_W - mw - 12, my = SCR_H - mh - 12;
        glViewport(mx, my, mw, mh);
        glDisable(GL_DEPTH_TEST);
        mapShader.use();
        mapShader.setMat4("projection", mapProj);
        mapShader.setMat4("view", mapView);
        glBindVertexArray(mapVAO);
        glDrawArrays(GL_TRIANGLES, 0, (int)mapVerts.size());
        glm::vec2 cell = level.worldToCell(camera.Position.x, camera.Position.z);
        MapVertex d = { cell.x + 0.5f, cell.y + 0.5f, 0.2f, 1.0f, 0.15f, 0.15f, 1.0f };
        glBindBuffer(GL_ARRAY_BUFFER, dotVBO);
        glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(MapVertex), &d);
        glBindVertexArray(dotVAO);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glEnable(GL_DEPTH_TEST);

        // ---- FPS + coordinates in the title bar (periodic refresh) ----
        ++frameCount;
        if (current - lastTitle >= 0.5) {
            fps = frameCount / (current - lastTitle);
            frameCount = 0; lastTitle = current;
            std::ostringstream title;
            title << std::fixed << std::setprecision(1)
                  << "Backrooms | FPS: " << fps
                  << " | Pos: (" << camera.Position.x << ", "
                  << camera.Position.y << ", " << camera.Position.z << ")";
            glfwSetWindowTitle(window, title.str().c_str());
        }

        glfwSwapBuffers(window);
        glfwPollEvents();
    }

    glfwTerminate();
    return 0;
}
