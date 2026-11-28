#ifndef LEVEL_H
#define LEVEL_H

#include <glm/glm.hpp>
#include <vector>
#include <random>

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

    bool floor[W][H];
    float height[W][H];
    std::vector<Vertex> vertices;
    std::vector<glm::vec3> lights;   // fluorescent lamp positions (point lights)
    glm::vec3 spawn;
    unsigned seed;

    Level() : seed(0) {
        for (int x = 0; x < W; ++x)
            for (int y = 0; y < H; ++y) { floor[x][y] = false; height[x][y] = 0.0f; }
    }

    glm::vec2 worldToCell(float x, float z) const {
        return glm::vec2(x / CELL + W * 0.5f, z / CELL + H * 0.5f);
    }
    glm::vec3 cellCenter(int cx, int cy) const {
        return glm::vec3((cx - W * 0.5f + 0.5f) * CELL, height[cx][cy],
                         (cy - H * 0.5f + 0.5f) * CELL);
    }
    bool isFloor(int cx, int cy) const {
        return cx >= 0 && cx < W && cy >= 0 && cy < H && floor[cx][cy];
    }
    bool isFloorWorld(float x, float z) const {
        glm::vec2 c = worldToCell(x, z);
        return isFloor((int)c.x, (int)c.y);
    }
    float floorHeight(float x, float z) const {
        glm::vec2 c = worldToCell(x, z);
        int cx = (int)c.x, cy = (int)c.y;
        return isFloor(cx, cy) ? height[cx][cy] : 0.0f;
    }
    // Can a circle of radius r stand at (x,z)?  Checks four corners.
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
        for (int x = 0; x < W; ++x)
            for (int y = 0; y < H; ++y) { floor[x][y] = false; height[x][y] = 0.0f; }

        // --- 1. grow a connected corridor network (tree with branches) ---
        std::vector<glm::ivec2> frontier;
        int sx = W / 2, sy = H / 2;
        floor[sx][sy] = true;
        frontier.push_back(glm::ivec2(sx, sy));
        const int dirs[4][2] = { {1,0}, {-1,0}, {0,1}, {0,-1} };
        int target = 105;
        int guard = 0;
        while (!frontier.empty() && countFloor() < target && guard++ < 4000) {
            size_t i = rng() % frontier.size();
            glm::ivec2 cur = frontier[i];
            int d = rng() % 4;
            int nx = cur.x + dirs[d][0], ny = cur.y + dirs[d][1];
            if (nx >= 1 && nx < W - 1 && ny >= 1 && ny < H - 1 && !floor[nx][ny]) {
                floor[nx][ny] = true;
                frontier.push_back(glm::ivec2(nx, ny));
            } else if (rng() % 3 == 0) {
                frontier.erase(frontier.begin() + i);
            }
        }

        // --- 2. carve a few rooms and guarantee at least one branch/loop ---
        for (int k = 0; k < 5; ++k) {
            int rx = 1 + rng() % (W - 4), ry = 1 + rng() % (H - 4);
            int rw = 2 + rng() % 2, rh = 2 + rng() % 2;
            for (int i = 0; i < rw; ++i)
                for (int j = 0; j < rh; ++j)
                    if (rx + i < W - 1 && ry + j < H - 1) floor[rx + i][ry + j] = true;
        }
        // Extra connections -> loops and branches (walkable, not dead-end only)
        for (int k = 0; k < 6; ++k) {
            int cx = 2 + rng() % (W - 4), cy = 2 + rng() % (H - 4);
            if (floor[cx][cy]) {
                int d = rng() % 4;
                int nx = cx + dirs[d][0], ny = cy + dirs[d][1];
                if (nx > 0 && nx < W - 1 && ny > 0 && ny < H - 1) floor[nx][ny] = true;
            }
        }

        // --- 3. ramps: piecewise-linear height along X (walkable slopes) ---
        int upStart = 3 + rng() % 3;
        int downStart = upStart + 4;
        for (int x = 0; x < W; ++x) {
            float h;
            if (x < upStart)            h = 0.0f;
            else if (x < upStart + 3)   h = 0.9f * (x - upStart) / 3.0f;
            else if (x < downStart)     h = 0.9f;
            else if (x < downStart + 3) h = 0.9f * (downStart + 3 - x) / 3.0f;
            else                        h = 0.0f;
            for (int y = 0; y < H; ++y) height[x][y] = h;
        }

        // --- 4. spawn on a floor tile near the middle ---
        for (int r = 0; r < W; ++r) {
            for (int dx = -r; dx <= r; ++dx) for (int dy = -r; dy <= r; ++dy) {
                int cx = sx + dx, cy = sy + dy;
                if (isFloor(cx, cy)) {
                    spawn = cellCenter(cx, cy) + glm::vec3(0.0f, 1.65f, 0.0f);
                    goto foundSpawn;
                }
            }
        }
        spawn = glm::vec3(0.0f, 1.65f, 0.0f);
    foundSpawn:

        // --- 5. guarantee connectivity: carve corridors between components ---
        connectComponents();

        // --- 6. re-pick spawn on the main connected component ---
        {
            int sx2 = W/2, sy2 = H/2;
            for (int r = 0; r < W; ++r) {
                bool found = false;
                for (int dx = -r; dx <= r && !found; ++dx)
                    for (int dy = -r; dy <= r && !found; ++dy) {
                        int cx = sx2 + dx, cy = sy2 + dy;
                        if (isFloor(cx, cy)) {
                            spawn = cellCenter(cx, cy) + glm::vec3(0.0f, 1.65f, 0.0f);
                            found = true;
                        }
                    }
                if (found) break;
            }
        }

        buildGeometry();
    }

    void connectComponents() {
        int comp[W][H];
        for (int x = 0; x < W; ++x) for (int y = 0; y < H; ++y) comp[x][y] = -1;
        std::vector<std::vector<glm::ivec2>> comps;
        const int dirs[4][2] = { {1,0}, {-1,0}, {0,1}, {0,-1} };
        for (int x0 = 0; x0 < W; ++x0) for (int y0 = 0; y0 < H; ++y0) {
            if (!floor[x0][y0] || comp[x0][y0] != -1) continue;
            int id = (int)comps.size();
            comps.push_back({});
            std::vector<glm::ivec2> q = { glm::ivec2(x0, y0) };
            comp[x0][y0] = id;
            for (size_t i = 0; i < q.size(); ++i) {
                int x = q[i].x, y = q[i].y;
                comps[id].push_back(glm::ivec2(x, y));
                for (auto& d : dirs) {
                    int nx = x + d[0], ny = y + d[1];
                    if (isFloor(nx, ny) && comp[nx][ny] == -1) {
                        comp[nx][ny] = id;
                        q.push_back(glm::ivec2(nx, ny));
                    }
                }
            }
        }
        if (comps.size() <= 1) return;
        // main component = largest
        int mainId = 0;
        for (size_t i = 1; i < comps.size(); ++i)
            if (comps[i].size() > comps[mainId].size()) mainId = (int)i;
        for (int id = 0; id < (int)comps.size(); ++id) {
            if (id == mainId) continue;
            // find the closest pair of tiles between this component and the main one
            int bestA = -1, bestB = -1, bestD = 999;
            for (size_t a = 0; a < comps[id].size(); ++a)
                for (size_t b = 0; b < comps[mainId].size(); ++b) {
                    int d = abs(comps[id][a].x - comps[mainId][b].x) +
                            abs(comps[id][a].y - comps[mainId][b].y);
                    if (d < bestD) { bestD = d; bestA = (int)a; bestB = (int)b; }
                }
            if (bestA < 0) continue;
            glm::ivec2 A = comps[id][bestA], B = comps[mainId][bestB];
            // carve an L-shaped corridor (X first, then Y)
            int x = A.x, y = A.y;
            while (x != B.x) { x += (B.x > x) ? 1 : -1; floor[x][y] = true; }
            while (y != B.y) { y += (B.y > y) ? 1 : -1; floor[x][y] = true; }
            // update component membership for the merged tiles
            for (int xx = 0; xx < W; ++xx) for (int yy = 0; yy < H; ++yy)
                if (floor[xx][yy] && comp[xx][yy] == id) comp[xx][yy] = mainId;
        }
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
                float fy = height[x][y];
                float cy = fy + CEIL;
                glm::vec3 c = cellCenter(x, y);
                float x0 = c.x - h, x1 = c.x + h;
                float z0 = c.z - h, z1 = c.z + h;

                // floor (normal +Y); uv uses world coords so the pattern repeats
                addQuad(glm::vec3(x0, fy, z0), glm::vec3(x1, fy, z0),
                        glm::vec3(x1, fy, z1), glm::vec3(x0, fy, z1),
                        glm::vec3(0, 1, 0), 0);
                // ceiling (normal -Y)
                addQuad(glm::vec3(x1, cy, z0), glm::vec3(x0, cy, z0),
                        glm::vec3(x0, cy, z1), glm::vec3(x1, cy, z1),
                        glm::vec3(0, -1, 0), 2);

                // walls on the four sides that face non-floor tiles
                if (!isFloor(x - 1, y))
                    addQuad(glm::vec3(x0, fy, z1), glm::vec3(x0, fy, z0),
                            glm::vec3(x0, cy, z0), glm::vec3(x0, cy, z1),
                            glm::vec3(1, 0, 0), 1);
                if (!isFloor(x + 1, y))
                    addQuad(glm::vec3(x1, fy, z0), glm::vec3(x1, fy, z1),
                            glm::vec3(x1, cy, z1), glm::vec3(x1, cy, z0),
                            glm::vec3(-1, 0, 0), 1);
                if (!isFloor(x, y - 1))
                    addQuad(glm::vec3(x1, fy, z0), glm::vec3(x0, fy, z0),
                            glm::vec3(x0, cy, z0), glm::vec3(x1, cy, z0),
                            glm::vec3(0, 0, 1), 1);
                if (!isFloor(x, y + 1))
                    addQuad(glm::vec3(x0, fy, z1), glm::vec3(x1, fy, z1),
                            glm::vec3(x1, cy, z1), glm::vec3(x0, cy, z1),
                            glm::vec3(0, 0, -1), 1);

                // a lamp every few tiles -> point-light sources in the scene
                if ((x * W + y) % 17 == 0)
                    lights.push_back(glm::vec3(c.x, cy - 0.12f, c.z));
            }
        }
        // Guarantee at least two lamps/lights as required.
        if (lights.size() < 2) {
            for (int x = 0; x < W && lights.size() < 2; ++x)
                for (int y = 0; y < H && lights.size() < 2; ++y)
                    if (floor[x][y]) {
                        glm::vec3 c = cellCenter(x, y);
                        lights.push_back(glm::vec3(c.x, height[x][y] + CEIL - 0.12f, c.z));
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
