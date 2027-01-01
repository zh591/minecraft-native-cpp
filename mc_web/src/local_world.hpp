#ifndef LOCAL_WORLD_HPP
#define LOCAL_WORLD_HPP

#include <vector>
#include <unordered_map>
#include <string>
#include <cmath>
#include <sstream>
#include <mutex>
#include <cstdint>

namespace world {

// Block IDs
enum BlockId : uint8_t {
    AIR = 0,
    GRASS = 1,
    DIRT = 2,
    STONE = 3,
    COBBLESTONE = 4,
    WOOD = 5,
    LEAVES = 6,
    PLANKS = 7,
    GLASS = 8,
    SAND = 9,
    GRAVEL = 10,
    BEDROCK = 11,
    WATER = 12,
    BRICKS = 13,
    CRAFTING_TABLE = 14,
    FURNACE = 15,
    DIAMOND_BLOCK = 16,
    GOLD_BLOCK = 17,
    IRON_BLOCK = 18,
    OBSIDIAN = 19,
    BOOKSHELF = 20,
    TNT = 21
};

struct ChunkCoord {
    int cx = 0;
    int cz = 0;
    bool operator==(const ChunkCoord& o) const { return cx == o.cx && cz == o.cz; }
};

struct ChunkHash {
    size_t operator()(const ChunkCoord& c) const {
        return (static_cast<size_t>(c.cx) * 73856093) ^ (static_cast<size_t>(c.cz) * 83492791);
    }
};

const int CHUNK_W = 16;
const int CHUNK_H = 64;

struct Chunk {
    int cx = 0;
    int cz = 0;
    // 16 * 64 * 16 blocks
    std::vector<uint8_t> blocks;

    Chunk(int x = 0, int z = 0) : cx(x), cz(z), blocks(CHUNK_W * CHUNK_H * CHUNK_W, 0) {}

    inline size_t index(int x, int y, int z) const {
        return (static_cast<size_t>(y) * CHUNK_W + static_cast<size_t>(z)) * CHUNK_W + static_cast<size_t>(x);
    }

    inline uint8_t get(int x, int y, int z) const {
        if (x < 0 || x >= CHUNK_W || y < 0 || y >= CHUNK_H || z < 0 || z >= CHUNK_W) return 0;
        return blocks[index(x, y, z)];
    }

    inline void set(int x, int y, int z, uint8_t b) {
        if (x < 0 || x >= CHUNK_W || y < 0 || y >= CHUNK_H || z < 0 || z >= CHUNK_W) return;
        blocks[index(x, y, z)] = b;
    }
};

class World {
private:
    std::unordered_map<ChunkCoord, Chunk, ChunkHash> chunks;
    std::mutex mtx;

    // Fast pseudo noise
    inline double hash2(double x, double z) const {
        double s = std::sin(x * 12.9898 + z * 78.233) * 43758.5453;
        return s - std::floor(s);
    }

    inline double smooth_noise(double x, double z) const {
        double h00 = hash2(std::floor(x), std::floor(z));
        double h10 = hash2(std::floor(x) + 1, std::floor(z));
        double h01 = hash2(std::floor(x), std::floor(z) + 1);
        double h11 = hash2(std::floor(x) + 1, std::floor(z) + 1);
        double fx = x - std::floor(x);
        double fz = z - std::floor(z);
        double u = fx * fx * (3.0 - 2.0 * fx);
        double v = fz * fz * (3.0 - 2.0 * fz);
        return (1.0 - v) * ((1.0 - u) * h00 + u * h10) + v * ((1.0 - u) * h01 + u * h11);
    }

    inline double fbm(double x, double z) const {
        double v = 0;
        v += smooth_noise(x * 0.05, z * 0.05) * 1.0;
        v += smooth_noise(x * 0.1, z * 0.1) * 0.5;
        v += smooth_noise(x * 0.2, z * 0.2) * 0.25;
        return v / 1.75;
    }

public:
    World() {}

    Chunk& get_or_generate_chunk(int cx, int cz) {
        std::lock_guard<std::mutex> lock(mtx);
        ChunkCoord cc{cx, cz};
        auto it = chunks.find(cc);
        if (it != chunks.end()) return it->second;

        // Generate chunk
        Chunk chunk(cx, cz);
        for (int lx = 0; lx < CHUNK_W; lx++) {
            for (int lz = 0; lz < CHUNK_W; lz++) {
                int wx = cx * CHUNK_W + lx;
                int wz = cz * CHUNK_W + lz;

                double n = fbm(wx, wz);
                int surface_y = 20 + static_cast<int>(n * 16.0);
                if (surface_y >= CHUNK_H - 10) surface_y = CHUNK_H - 11;

                // Bedrock at y=0
                chunk.set(lx, 0, lz, BEDROCK);

                // Stone & ores
                for (int y = 1; y < surface_y - 3; y++) {
                    double ore_n = hash2(wx * 3.1 + y * 7.7, wz * 5.3 + y * 2.1);
                    if (y < 12 && ore_n > 0.96) {
                        chunk.set(lx, y, lz, DIAMOND_BLOCK);
                    } else if (y < 20 && ore_n > 0.94) {
                        chunk.set(lx, y, lz, GOLD_BLOCK);
                    } else if (ore_n > 0.90) {
                        chunk.set(lx, y, lz, IRON_BLOCK);
                    } else {
                        chunk.set(lx, y, lz, STONE);
                    }
                }

                // Dirt
                for (int y = surface_y - 3; y < surface_y; y++) {
                    chunk.set(lx, y, lz, DIRT);
                }

                // Top block
                if (surface_y <= 22) {
                    chunk.set(lx, surface_y, lz, SAND);
                    for (int y = surface_y + 1; y <= 23; y++) {
                        chunk.set(lx, y, lz, WATER);
                    }
                } else {
                    chunk.set(lx, surface_y, lz, GRASS);

                    // Tree generation (random oak trees)
                    double tree_rng = hash2(wx * 17.13, wz * 23.47);
                    if (tree_rng > 0.96 && lx >= 2 && lx <= CHUNK_W - 3 && lz >= 2 && lz <= CHUNK_W - 3) {
                        int tree_h = 5;
                        for (int ty = 1; ty <= tree_h; ty++) {
                            chunk.set(lx, surface_y + ty, lz, WOOD);
                        }
                        for (int dx = -2; dx <= 2; dx++) {
                            for (int dz = -2; dz <= 2; dz++) {
                                for (int dy = tree_h - 1; dy <= tree_h; dy++) {
                                    if (std::abs(dx) == 2 && std::abs(dz) == 2 && dy == tree_h) continue;
                                    if (chunk.get(lx + dx, surface_y + dy, lz + dz) == AIR) {
                                        chunk.set(lx + dx, surface_y + dy, lz + dz, LEAVES);
                                    }
                                }
                            }
                        }
                        for (int dx = -1; dx <= 1; dx++) {
                            for (int dz = -1; dz <= 1; dz++) {
                                if (chunk.get(lx + dx, surface_y + tree_h + 1, lz + dz) == AIR) {
                                    chunk.set(lx + dx, surface_y + tree_h + 1, lz + dz, LEAVES);
                                }
                            }
                        }
                    }
                }
            }
        }

        auto inserted = chunks.emplace(cc, std::move(chunk));
        return inserted.first->second;
    }

    void set_block(int wx, int wy, int wz, uint8_t block_id) {
        if (wy < 0 || wy >= CHUNK_H) return;
        int cx = static_cast<int>(std::floor(static_cast<double>(wx) / CHUNK_W));
        int cz = static_cast<int>(std::floor(static_cast<double>(wz) / CHUNK_W));
        int lx = (wx % CHUNK_W + CHUNK_W) % CHUNK_W;
        int lz = (wz % CHUNK_W + CHUNK_W) % CHUNK_W;

        std::lock_guard<std::mutex> lock(mtx);
        ChunkCoord cc{cx, cz};
        auto it = chunks.find(cc);
        if (it != chunks.end()) {
            it->second.set(lx, wy, lz, block_id);
        }
    }

    std::string get_chunk_json(int cx, int cz) {
        Chunk& c = get_or_generate_chunk(cx, cz);
        std::ostringstream ss;
        ss << "{\"type\":\"chunk_data\",\"cx\":" << cx << ",\"cz\":" << cz << ",\"blocks\":[";
        // RLE compression to make json lightweight
        int cur_b = -1;
        int count = 0;
        bool first = true;
        for (uint8_t b : c.blocks) {
            if (b == cur_b) {
                count++;
            } else {
                if (cur_b != -1) {
                    if (!first) ss << ",";
                    ss << "[" << cur_b << "," << count << "]";
                    first = false;
                }
                cur_b = b;
                count = 1;
            }
        }
        if (count > 0) {
            if (!first) ss << ",";
            ss << "[" << cur_b << "," << count << "]";
        }
        ss << "]}";
        return ss.str();
    }
};

} // namespace world

#endif
