#pragma once
#include "AI.hpp"

namespace pac {

enum class MissionType : uint8_t { Scramble, Intercept, Dogfight, Recovery, DamagedRecovery, Gunnery, COUNT };

struct MissionInfo { MissionType type; const char* key; const char* title; const char* briefing; };
const MissionInfo& missionInfo(MissionType t);

struct Mission {
    MissionType type = MissionType::Scramble;
    std::string title;
    float time = 0, nextVector = 5, endTimer = -1, respawn = -1;
    bool over = false, success = false, raidDone = false, landed = false;
    std::string result;
    std::vector<int> raid, friends;
    V3 raidHome{};
};

void setupMission(World& w, Mission& m, MissionType t, uint64_t seed);
void updateMission(World& w, Mission& m, float dt);
std::string debrief(const World& w, const Mission& m);
// Bearing (deg, from north) and range (nm) from a to b, as a fighter director would give it.
void bearingRange(V3 from, V3 to, float& bearingDeg, float& rangeNm);

} // namespace pac
