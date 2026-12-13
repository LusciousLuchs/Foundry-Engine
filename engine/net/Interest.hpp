#pragma once
// Interest management on a 2D grid of cells (e.g. world chunks). Each client has a position and a radius; the grid
// reports which cells enter and leave each client's interest (send chunk data / tell the client to drop it), and rates
// entities by distance so far things are updated less often.
//
//   InterestGrid g(19.2);                      // cell size in metres (a Polybrick chunk)
//   g.setViewer(peer, pos, 150.0);             // every tick, per client
//   g.update([&](int peer, CellKey c, bool entered) { entered ? sendChunk(peer, c) : sendDrop(peer, c); });
//   if (g.shouldSend(peer, entityPos, tick)) ...   // per entity snapshot
#include "physics/Physics.hpp"   // DV3
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <vector>

namespace foundry::net {

struct CellKey {
    int64_t x = 0, z = 0;
    bool operator<(const CellKey& o) const { return x != o.x ? x < o.x : z < o.z; }
    bool operator==(const CellKey& o) const { return x == o.x && z == o.z; }
};

class InterestGrid {
public:
    explicit InterestGrid(double cellSize) : cell_(cellSize) {}

    // Distance tiers for shouldSend(): within tiers[i].distance, send every tiers[i].interval ticks.
    struct Tier { double distance; uint32_t interval; };
    std::vector<Tier> tiers{{30.0, 1}, {80.0, 3}, {1e30, 10}};
    double hysteresis = 0.5;   // cells: a cell leaves only once it is this much further than the radius

    CellKey cellOf(physics::DV3 p) const { return {int64_t(std::floor(p.x / cell_)), int64_t(std::floor(p.z / cell_))}; }

    void setViewer(int client, physics::DV3 pos, double radius) { auto& v = viewers_[client]; v.pos = pos; v.radius = radius; v.active = true; }
    void removeViewer(int client) {   // its cells are forgotten silently (the client is gone)
        viewers_.erase(client);
    }

    // Computes interest changes since the last update. Entered cells are reported nearest first.
    void update(const std::function<void(int client, CellKey cell, bool entered)>& fn) {
        for (auto& [client, v] : viewers_) {
            if (!v.active) continue;
            const CellKey c = cellOf(v.pos);
            const int64_t r = int64_t(std::ceil(v.radius / cell_)) + 1;
            std::vector<std::pair<double, CellKey>> enter;
            for (int64_t dz = -r; dz <= r; ++dz)
                for (int64_t dx = -r; dx <= r; ++dx) {
                    CellKey k{c.x + dx, c.z + dz};
                    double d = distanceToCell(v.pos, k);
                    if (d <= v.radius && !v.cells.count(k)) enter.push_back({d, k});
                }
            std::sort(enter.begin(), enter.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (auto& [d, k] : enter) { v.cells.insert(k); fn(client, k, true); }
            for (auto it = v.cells.begin(); it != v.cells.end();) {
                if (distanceToCell(v.pos, *it) > v.radius + hysteresis * cell_) { CellKey k = *it; it = v.cells.erase(it); fn(client, k, false); }
                else ++it;
            }
        }
    }

    bool interested(int client, CellKey cell) const {
        auto it = viewers_.find(client);
        return it != viewers_.end() && it->second.cells.count(cell);
    }
    bool interested(int client, physics::DV3 p) const { return interested(client, cellOf(p)); }
    std::vector<int> clientsInterestedIn(CellKey cell) const {
        std::vector<int> out;
        for (auto& [client, v] : viewers_) if (v.cells.count(cell)) out.push_back(client);
        return out;
    }
    size_t cellCount(int client) const { auto it = viewers_.find(client); return it == viewers_.end() ? 0 : it->second.cells.size(); }

    // Rate limiting by distance: true if an entity at `p` should be sent to `client` on network tick `tick`.
    // Entities outside the client's interest are never sent. `phase` spreads equal-tier entities over ticks.
    bool shouldSend(int client, physics::DV3 p, uint32_t tick, uint32_t phase = 0) const {
        auto it = viewers_.find(client);
        if (it == viewers_.end() || !it->second.cells.count(cellOf(p))) return false;
        const physics::DV3 d = p - it->second.pos;
        const double dist = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        for (const Tier& t : tiers)
            if (dist <= t.distance) return t.interval <= 1 || (tick + phase) % t.interval == 0;
        return false;
    }

private:
    struct Viewer { physics::DV3 pos; double radius = 0; bool active = false; std::set<CellKey> cells; };
    double distanceToCell(physics::DV3 p, CellKey k) const {   // horizontal distance to the nearest point of the cell
        double x0 = double(k.x) * cell_, z0 = double(k.z) * cell_;
        double dx = std::fmax(0.0, std::fmax(x0 - p.x, p.x - (x0 + cell_)));
        double dz = std::fmax(0.0, std::fmax(z0 - p.z, p.z - (z0 + cell_)));
        return std::sqrt(dx * dx + dz * dz);
    }
    double cell_;
    std::map<int, Viewer> viewers_;
};

} // namespace foundry::net
