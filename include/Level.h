#ifndef LEVEL_H
#define LEVEL_H

#include <glm/glm.hpp>
#include <algorithm>
#include <array>
#include <iterator>
#include <vector>
#include <random>
#include <cmath>

// One vertex of generated geometry. `surface`: 0=floor, 1=wall, 2=ceiling
struct Vertex {
    glm::vec3 pos;
    glm::vec3 normal;
    glm::vec2 uv;
    int surface;
};

// Procedurally generated Backrooms layout. All geometry is made of vertices
// created in code -- no external models / textures / images are used.
class Level {
public:
    static const int W = 15;
    static const int H = 15;
    static constexpr float CELL = 3.0f;
    static constexpr float CEIL = 3.2f;
    static constexpr float EYE_HEIGHT = 1.65f;

    bool floor[W][H];
    float height[W + 1];  // height at each X grid boundary
    std::vector<Vertex> vertices;
    std::vector<glm::vec3> lights;   // fluorescent lamp positions (point lights)
    glm::vec3 spawn;
    unsigned seed;

    Level() : floor{}, height{}, seed(0) {}

    glm::vec2 worldToCell(float x, float z) const {
        return glm::vec2(x / CELL + W * 0.5f, z / CELL + H * 0.5f);
    }
    glm::vec3 cellCenter(int cx, int cy) const {
        return glm::vec3((cx - W * 0.5f + 0.5f) * CELL, (height[cx] + height[cx + 1]) * 0.5f,
                         (cy - H * 0.5f + 0.5f) * CELL);
    }
    bool isFloor(int cx, int cy) const {
        return cx >= 0 && cx < W && cy >= 0 && cy < H && floor[cx][cy];
    }
    bool isFloorWorld(float x, float z) const {
        glm::vec2 c = worldToCell(x, z);
        return isFloor(static_cast<int>(std::floor(c.x)), static_cast<int>(std::floor(c.y)));
    }
    float floorHeight(float x, float z) const {
        const float cellX = worldToCell(x, z).x;
        const int column = static_cast<int>(std::floor(cellX));
        if (column < 0 || column >= W) return 0.0f;
        return glm::mix(height[column], height[column + 1], cellX - column);
    }
    // Sample the corners of the player's collision box.
    bool canStand(float x, float z, float r) const {
        const float d[2] = { -r, r };
        for (float dx : d) for (float dz : d) {
            if (!isFloorWorld(x + dx, z + dz)) return false;
        }
        return true;
    }

    void generate(unsigned s) {
        seed = s;
        std::mt19937 rng(s);
        for (auto& column : floor) std::fill(std::begin(column), std::end(column), false);

        // Connect odd grid cells with one-tile passages, retaining walls between adjacent routes.
        const glm::ivec2 origin(W / 2, H / 2);
        const std::array<glm::ivec2, 4> directions = {
            glm::ivec2(1, 0), glm::ivec2(-1, 0), glm::ivec2(0, 1), glm::ivec2(0, -1)
        };
        std::vector<glm::ivec2> path = {origin};
        floor[origin.x][origin.y] = true;
        while (!path.empty()) {
            const glm::ivec2 here = path.back();
            auto choices = directions;
            std::shuffle(choices.begin(), choices.end(), rng);
            bool extended = false;
            for (const auto& step : choices) {
                const glm::ivec2 next = here + 2 * step;
                if (next.x < 1 || next.x >= W - 1 || next.y < 1 || next.y >= H - 1 ||
                    floor[next.x][next.y]) continue;
                const glm::ivec2 between = here + step;
                floor[between.x][between.y] = floor[next.x][next.y] = true;
                path.push_back(next);
                extended = true;
                break;
            }
            if (!extended) path.pop_back();
        }

        // Open extra links to form loops and junctions, then widen three areas into rooms.
        for (int i = 0; i < 10; ++i) {
            const int x = 2 + rng() % (W - 4);
            const int z = 2 + rng() % (H - 4);
            if ((x + z) % 2 == 1) floor[x][z] = true;
        }
        for (int i = 0; i < 3; ++i) {
            const int x = 1 + 2 * (rng() % ((W - 3) / 2));
            const int z = 1 + 2 * (rng() % ((H - 3) / 2));
            for (int dx = 0; dx < 3; ++dx)
                for (int dz = 0; dz < 3; ++dz)
                    floor[x + dx][z + dz] = true;
        }

        const int upStart = 3 + rng() % 3;
        const int downStart = upStart + 4;
        for (int x = 0; x <= W; ++x) {
            const float rise = (x - upStart) / 3.0f;
            const float fall = (downStart + 3 - x) / 3.0f;
            height[x] = 0.9f * glm::clamp(std::min(rise, fall), 0.0f, 1.0f);
        }
        spawn = cellCenter(origin.x, origin.y) + glm::vec3(0, EYE_HEIGHT, 0);
        buildGeometry();
    }

    int countFloor() const {
        int n = 0;
        for (int x = 0; x < W; ++x) for (int y = 0; y < H; ++y) if (floor[x][y]) ++n;
        return n;
    }

    void buildGeometry() {
        vertices.clear();
        lights.clear();
        const float h = CELL * 0.5f;
        for (int x = 0; x < W; ++x) {
            for (int y = 0; y < H; ++y) {
                if (!floor[x][y]) continue;
                const glm::vec3 center = cellCenter(x, y);
                const float x0 = center.x - h, x1 = center.x + h;
                const float z0 = center.z - h, z1 = center.z + h;
                const float left = height[x], right = height[x + 1];
                const glm::vec3 a(x0, left, z0), b(x1, right, z0);
                const glm::vec3 c(x1, right, z1), d(x0, left, z1);
                const glm::vec3 up(0, CEIL, 0);
                const glm::vec3 normal = glm::normalize(glm::vec3(left - right, CELL, 0));

                addQuad(a, b, c, d, normal, 0);
                addQuad(b + up, a + up, d + up, c + up, -normal, 2);
                if (!isFloor(x - 1, y)) addQuad(d, a, a + up, d + up, glm::vec3(1, 0, 0), 1);
                if (!isFloor(x + 1, y)) addQuad(b, c, c + up, b + up, glm::vec3(-1, 0, 0), 1);
                if (!isFloor(x, y - 1)) addQuad(b, a, a + up, b + up, glm::vec3(0, 0, 1), 1);
                if (!isFloor(x, y + 1)) addQuad(d, c, c + up, d + up, glm::vec3(0, 0, -1), 1);

                // These locations lie on the maze lattice in different areas.
                if (y % 2 == 1 && (x + 2 * y) % 8 == 3)
                    lights.push_back(center + glm::vec3(0, CEIL - 0.12f, 0));
            }
        }
    }

private:
    void addQuad(const glm::vec3& a, const glm::vec3& b,
                 const glm::vec3& c, const glm::vec3& d,
                 const glm::vec3& n, int surface) {
        // two triangles: a,b,c and a,c,d
        pushVert(a, n, surface); pushVert(b, n, surface); pushVert(c, n, surface);
        pushVert(a, n, surface); pushVert(c, n, surface); pushVert(d, n, surface);
    }
    void pushVert(const glm::vec3& p, const glm::vec3& n, int surface) {
        Vertex v;
        v.pos = p;
        v.normal = n;
        // Project UV onto the dominant plane so textures look right on all surfaces.
        if (surface == 1) {
            if (n.x != 0) v.uv = glm::vec2(p.z, p.y) * 0.35f;
            else          v.uv = glm::vec2(p.x, p.y) * 0.35f;
        } else {
            v.uv = glm::vec2(p.x, p.z) * 0.35f;
        }
        v.surface = surface;
        vertices.push_back(v);
    }
};

#endif
