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
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <cstdint>

// ---------- tiny PNG writer (no external image libraries) ----------
#include <zlib.h>
static bool writePNG(const std::string& path, int w, int h, const unsigned char* rgb) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    auto put32 = [&](uint32_t v) {
        unsigned char b[4] = { (uint8_t)(v>>24), (uint8_t)(v>>16), (uint8_t)(v>>8), (uint8_t)v };
        fwrite(b, 1, 4, f);
    };
    auto chunk = [&](const char* type, const unsigned char* data, size_t len) {
        put32((uint32_t)len);
        fwrite(type, 1, 4, f);
        if (len != 0) fwrite(data, 1, len, f);
        uint32_t crc = (uint32_t)crc32(0, (const Bytef*)type, 4);
        if (len != 0) crc = (uint32_t)crc32(crc, data, (uInt)len);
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
    const bool compressed = compress2(comp.data(), &clen, raw.data(), (uLong)raw.size(), Z_BEST_SPEED) == Z_OK;
    if (compressed) {
        chunk("IDAT", comp.data(), clen);
        chunk("IEND", nullptr, 0);
    }
    const bool written = !ferror(f);
    const bool closed = fclose(f) == 0;
    return compressed && written && closed;
}

static bool captureFrame(const std::string& path, int w, int h) {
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
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), error);
    if (!error && writePNG(path, w, h, rgb.data())) {
        std::cout << "Captured " << path << std::endl;
        return true;
    }
    std::cerr << "Could not write screenshot: " << path << std::endl;
    return false;
}

// ---------- settings ----------
static const int SCR_W = 1000, SCR_H = 700;
static constexpr float PLAYER_RADIUS = 0.32f;
static Camera camera;
static Level level;
static bool firstMouse = true;
static double lastX = 0.0, lastY = 0.0;

void mouse_callback(GLFWwindow*, double x, double y) {
    if (firstMouse) {
        lastX = x;
        lastY = y;
        firstMouse = false;
    }
    camera.ProcessMouseMovement(static_cast<float>(x - lastX), static_cast<float>(lastY - y));
    lastX = x;
    lastY = y;
}

void moveCamera(GLFWwindow* window, float deltaTime) {
    const glm::vec3 forward = glm::normalize(glm::vec3(camera.Front.x, 0, camera.Front.z));
    const glm::vec3 right = glm::cross(forward, glm::vec3(0, 1, 0));
    const int along = (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) -
                      (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS);
    const int across = (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) -
                       (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS);
    if (along == 0 && across == 0) return;

    // Keep collision steps shorter than the player radius even during a slow frame.
    const float distance = camera.MovementSpeed * std::min(deltaTime, 0.1f);
    const int steps = std::max(1, static_cast<int>(std::ceil(distance / PLAYER_RADIUS)));
    const glm::vec3 step = glm::normalize(forward * float(along) + right * float(across))
                          * (distance / steps);
    auto& position = camera.Position;
    for (int i = 0; i < steps; ++i) {
        if (level.canStand(position.x + step.x, position.z, PLAYER_RADIUS)) position.x += step.x;
        if (level.canStand(position.x, position.z + step.z, PLAYER_RADIUS)) position.z += step.z;
    }
    position.y = level.floorHeight(position.x, position.z) + Level::EYE_HEIGHT;
}

struct Viewpoint {
    glm::vec3 position;
    float yaw;
};

std::vector<Viewpoint> selectViews() {
    std::vector<Viewpoint> views;
    const glm::ivec2 directions[] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    while (views.size() < 6) {
        float bestScore = -1.0f;
        Viewpoint best{};
        for (int x = 1; x < Level::W - 1; ++x) {
            for (int z = 1; z < Level::H - 1; ++z) {
                if (!level.isFloor(x, z)) continue;
                const bool roomCenter = level.isFloor(x - 1, z - 1) && level.isFloor(x, z - 1) &&
                    level.isFloor(x + 1, z - 1) && level.isFloor(x - 1, z) && level.isFloor(x + 1, z) &&
                    level.isFloor(x - 1, z + 1) && level.isFloor(x, z + 1) && level.isFloor(x + 1, z + 1);
                const bool roomView = views.size() == 5;
                if (roomCenter != roomView) continue;
                const glm::vec3 position = level.cellCenter(x, z) + glm::vec3(0, Level::EYE_HEIGHT, 0);
                float separation = float(Level::W * Level::H);
                for (const auto& view : views)
                    separation = std::min(separation, glm::distance(position, view.position));
                if (separation < Level::CELL * 0.5f) continue;
                for (int heading = 0; heading < 4; ++heading) {
                    const auto& d = directions[heading];
                    int visible = 0;
                    while (level.isFloor(x + (visible + 1) * d.x, z + (visible + 1) * d.y))
                        ++visible;
                    if (visible == 0) continue;

                    float score = separation + 2.0f * std::min(visible, 6);
                    if (views.size() == 2 || views.size() == 3) {
                        const float ahead = level.cellCenter(x + d.x, z + d.y).y;
                        const float slope = ahead - (position.y - Level::EYE_HEIGHT);
                        const float directedSlope = views.size() == 2 ? slope : -slope;
                        if (directedSlope < 0.03f) continue;
                        score += 12.0f * directedSlope;
                    }
                    if (score > bestScore) {
                        bestScore = score;
                        best = {position, heading * 90.0f + (roomView ? 35.0f : 0.0f)};
                    }
                }
            }
        }
        if (bestScore < 0.0f) break;
        views.push_back(best);
    }
    return views;
}

// Build minimap geometry: flat quads representing floor tiles + a player dot.
struct MapVertex { float x, y, z; float r, g, b, a; };
static std::vector<MapVertex> mapVerts;

void buildMinimapGeometry() {
    const float tile = 1.0f;
    const float w = Level::W, h = Level::H;
    mapVerts = {
        {0, 0, 0, .07f, .07f, .05f, .90f}, {w, 0, 0, .07f, .07f, .05f, .90f},
        {w, h, 0, .07f, .07f, .05f, .90f}, {0, 0, 0, .07f, .07f, .05f, .90f},
        {w, h, 0, .07f, .07f, .05f, .90f}, {0, h, 0, .07f, .07f, .05f, .90f}
    };
    for (int x = 0; x < Level::W; ++x) {
        for (int y = 0; y < Level::H; ++y) {
            if (!level.floor[x][y]) continue;
            float fx = (float)x * tile, fy = (float)y * tile;
            auto add = [&](float px, float py, float r, float g, float b, float a) {
                mapVerts.push_back({px, py, 0.0f, r, g, b, a});
            };
            // Inset every tile so gaps form a visible corridor grid.
            const float inset = 0.12f;
            float x0 = fx + inset, x1 = fx + tile - inset;
            float y0 = fy + inset, y1 = fy + tile - inset;
            float r = 0.82f, g = 0.82f, b = 0.62f, a = 0.95f;
            add(x0, y0, r,g,b,a); add(x1, y0, r,g,b,a); add(x1, y1, r,g,b,a);
            add(x0, y0, r,g,b,a); add(x1, y1, r,g,b,a); add(x0, y1, r,g,b,a);
        }
    }
}

int main(int argc, char** argv) {
    bool autoCapture = false;
    bool hasSeed = false;
    unsigned seed = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string option = argv[i];
        if (option == "--capture") {
            autoCapture = true;
            continue;
        }
        if (option == "--seed" && i + 1 < argc) {
            const std::string value = argv[++i];
            const auto result = std::from_chars(value.data(), value.data() + value.size(), seed);
            if (result.ec == std::errc{} && result.ptr == value.data() + value.size()) {
                hasSeed = true;
                continue;
            }
        }
        std::cerr << "Usage: Backrooms [--capture] [--seed unsigned-integer]" << std::endl;
        return 1;
    }
    if (!hasSeed) seed = std::random_device{}();

    const auto exeDirectory = std::filesystem::absolute(argv[0]).parent_path();
    const auto shaderDirectory = std::filesystem::is_directory(exeDirectory / "shaders")
        ? exeDirectory / "shaders" : std::filesystem::path("shaders");
    for (const auto* name : {"scene.vert", "scene.frag", "minimap.vert", "minimap.frag"}) {
        if (std::filesystem::is_regular_file(shaderDirectory / name)) continue;
        std::cerr << "Missing shader: " << shaderDirectory / name << std::endl;
        return 1;
    }
    glfwSetErrorCallback([](int, const char* message) { std::cerr << message << std::endl; });

    if (!glfwInit()) { std::cout << "Failed to init GLFW" << std::endl; return -1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* window = glfwCreateWindow(SCR_W, SCR_H, "Backrooms - initializing...", nullptr, nullptr);
    if (!window) { std::cout << "Failed to create window" << std::endl; glfwTerminate(); return -1; }
    glfwMakeContextCurrent(window);
    // Make sure the 3D window owns keyboard focus even when launched from a console.
    glfwFocusWindow(window);
    glfwSwapInterval(1);
    if (!autoCapture) {
        glfwSetCursorPosCallback(window, mouse_callback);
        glfwSetWindowFocusCallback(window, [](GLFWwindow*, int) { firstMouse = true; });
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
    }

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        std::cerr << "Failed to init GLAD" << std::endl;
        glfwTerminate();
        return 1;
    }
    glEnable(GL_DEPTH_TEST);

    level.generate(seed);
    camera.Position = level.spawn;
    const glm::vec2 spawnCell = level.worldToCell(level.spawn.x, level.spawn.z);
    const int spawnX = static_cast<int>(spawnCell.x), spawnZ = static_cast<int>(spawnCell.y);
    if (!level.isFloor(spawnX, spawnZ - 1)) {
        if (level.isFloor(spawnX + 1, spawnZ)) camera.Yaw = 0.0f;
        else if (level.isFloor(spawnX, spawnZ + 1)) camera.Yaw = 90.0f;
        else camera.Yaw = 180.0f;
        camera.updateCameraVectorsPublic();
    }
    camera.MovementSpeed = 4.5f;
    std::cout << "Layout seed: " << seed << ", floor tiles: " << level.countFloor()
              << ", lamps: " << level.lights.size() << std::endl;
    buildMinimapGeometry();

    Shader sceneShader((shaderDirectory / "scene.vert").string().c_str(),
                       (shaderDirectory / "scene.frag").string().c_str());
    Shader mapShader((shaderDirectory / "minimap.vert").string().c_str(),
                     (shaderDirectory / "minimap.frag").string().c_str());
    GLint sceneLinked = GL_FALSE, mapLinked = GL_FALSE;
    glGetProgramiv(sceneShader.ID, GL_LINK_STATUS, &sceneLinked);
    glGetProgramiv(mapShader.ID, GL_LINK_STATUS, &mapLinked);
    if (!sceneLinked || !mapLinked) {
        glfwTerminate();
        return 1;
    }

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
    glVertexAttribIPointer(3, 1, GL_INT, sizeof(Vertex), (void*)offsetof(Vertex, surface));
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
    MapVertex dotQuad[4] = {}; // updated each frame: a small red square
    glGenVertexArrays(1, &dotVAO); glGenBuffers(1, &dotVBO);
    glBindVertexArray(dotVAO); glBindBuffer(GL_ARRAY_BUFFER, dotVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(dotQuad), dotQuad, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(MapVertex), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(MapVertex), (void*)(3*sizeof(float)));
    glEnableVertexAttribArray(1);

    const auto captureViews = autoCapture ? selectViews() : std::vector<Viewpoint>{};
    if (autoCapture && captureViews.size() != 6) {
        std::cerr << "Could not find six viewpoints for seed " << seed << std::endl;
        glfwTerminate();
        return 1;
    }

    const glm::vec3 fogColor(0.13f, 0.14f, 0.12f);
    sceneShader.use();
    sceneShader.setMat4("model", glm::mat4(1.0f));
    sceneShader.setFloat("flicker", 0.35f);
    sceneShader.setVec3("fogColor", fogColor);
    sceneShader.setFloat("fogDensity", 0.075f);
    const int lampCount = std::min(16, static_cast<int>(level.lights.size()));
    sceneShader.setInt("lampCount", lampCount);
    for (int i = 0; i < lampCount; ++i) {
        const std::string index = "[" + std::to_string(i) + "]";
        sceneShader.setVec3("lampPositions" + index, level.lights[i]);
        sceneShader.setVec3("lampColors" + index, glm::vec3(1.0f, 0.88f, 0.60f));
    }

    mapShader.use();
    mapShader.setMat4("projection", glm::ortho(0.0f, float(Level::W), float(Level::H), 0.0f, -1.0f, 1.0f));
    mapShader.setMat4("view", glm::mat4(1.0f));
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    double lastFrame = glfwGetTime(), lastTitle = lastFrame;
    int frameCount = 0;
    size_t captureIndex = 0;
    bool f9Last = false;
    bool captureFailed = false;
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS) break;

        const double current = glfwGetTime();
        const float deltaTime = static_cast<float>(current - lastFrame);
        lastFrame = current;
        int width, height;
        glfwGetFramebufferSize(window, &width, &height);
        if (width == 0 || height == 0) {
            glfwWaitEvents();
            continue;
        }

        if (autoCapture) {
            camera.Position = captureViews[captureIndex].position;
            camera.Yaw = captureViews[captureIndex].yaw;
            camera.Pitch = (captureIndex == 2 || captureIndex == 3) ? -10.0f : 0.0f;
            camera.updateCameraVectorsPublic();
        } else {
            moveCamera(window, deltaTime);
        }

        glViewport(0, 0, width, height);
        glClearColor(fogColor.r, fogColor.g, fogColor.b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        sceneShader.use();
        sceneShader.setMat4("view", camera.GetViewMatrix());
        sceneShader.setMat4("projection", glm::perspective(glm::radians(camera.Zoom),
                            float(width) / height, 0.1f, 200.0f));
        sceneShader.setVec3("viewPos", camera.Position);
        sceneShader.setFloat("time", autoCapture ? static_cast<float>(captureIndex) * 0.6f
                                                : static_cast<float>(current));
        glBindVertexArray(VAO);
        glDrawArrays(GL_TRIANGLES, 0, (int)level.vertices.size());

        // ---- minimap in the top-right corner ----
        const int mapSize = std::max(1, std::min(width, height) / 3);
        const int margin = std::min(12, mapSize / 12);
        glViewport(width - mapSize - margin, height - mapSize - margin, mapSize, mapSize);
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        mapShader.use();
        glBindVertexArray(mapVAO);
        glDrawArrays(GL_TRIANGLES, 0, (int)mapVerts.size());
        glm::vec2 cell = level.worldToCell(camera.Position.x, camera.Position.z);
        float px = cell.x, py = cell.y, rr = 0.26f;
        dotQuad[0] = { px-rr, py-rr, 0.2f, 1.0f, 0.15f, 0.15f, 1.0f };
        dotQuad[1] = { px+rr, py-rr, 0.2f, 1.0f, 0.15f, 0.15f, 1.0f };
        dotQuad[2] = { px-rr, py+rr, 0.2f, 1.0f, 0.15f, 0.15f, 1.0f };
        dotQuad[3] = { px+rr, py+rr, 0.2f, 1.0f, 0.15f, 0.15f, 1.0f };
        glBindBuffer(GL_ARRAY_BUFFER, dotVBO);
        glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(dotQuad), dotQuad);
        glBindVertexArray(dotVAO);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glEnable(GL_DEPTH_TEST);

        glDisable(GL_BLEND);

        ++frameCount;
        if (current - lastTitle >= 0.5) {
            const double fps = frameCount / (current - lastTitle);
            frameCount = 0;
            lastTitle = current;
            std::ostringstream title;
            title << std::fixed << std::setprecision(1)
                  << "Backrooms | FPS: " << fps << " | Pos: (" << camera.Position.x << ", "
                  << camera.Position.y << ", " << camera.Position.z << ") | Seed: " << seed;
            glfwSetWindowTitle(window, title.str().c_str());
        }

        // Read the fully rendered back buffer, including the minimap, before swapping.
        const bool f9 = glfwGetKey(window, GLFW_KEY_F9) == GLFW_PRESS;
        if (autoCapture || (f9 && !f9Last)) {
            using namespace std::chrono;
            const auto timestamp = duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
            const std::string path = autoCapture
                ? "screenshots/opengl/" + std::to_string(seed) + "/scene_" + std::to_string(captureIndex + 1) + ".png"
                : "screenshots/opengl/manual_" + std::to_string(seed) + "_" + std::to_string(timestamp) + ".png";
            glReadBuffer(GL_BACK);
            const bool saved = captureFrame(path, width, height);
            if (autoCapture) {
                captureFailed = !saved;
                ++captureIndex;
            }
        }
        f9Last = f9;
        glfwSwapBuffers(window);
        if (autoCapture && (captureFailed || captureIndex == captureViews.size())) break;
    }

    glfwTerminate();
    return autoCapture && (captureFailed || captureIndex != captureViews.size()) ? 1 : 0;
}
