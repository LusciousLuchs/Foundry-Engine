#pragma once
// Missions: carrier operations first. Every mission is flown in any of the four aircraft, off (and back onto)
// that aircraft's own navy's carrier. Both task groups are always at sea.
#include "AI.hpp"

namespace pac {

enum class MissionType : uint8_t { DeckLaunch, Qualification, Recovery, DamagedRecovery, Sortie, AirfieldStrike, CloseSupport, AntiShipping, FreeFlight, COUNT };

struct MissionInfo { MissionType type; const char* key; const char* title; const char* briefing; };
const MissionInfo& missionInfo(MissionType t);
const char* sortieTitle(Type t);
const char* sortieBriefing(Type t);
std::string missionTitle(MissionType m, Type t);
std::string missionBriefing(MissionType m, Type t);
Type typeFromKey(const char* key, bool* ok = nullptr);   // "f4u", "sbd", "a6m", "b5n"
const char* typeKey(Type t);

struct Mission {
    MissionType type = MissionType::DeckLaunch;
    Type aircraft = Type::F4U;
    std::string title, briefing;
    float time = 0, nextVector = 20, endTimer = -1;
    bool over = false, success = false, raidDone = false, landed = false, objective = false, airborne = false;
    std::string result, objectiveText;
    std::vector<int> raid, friends;
    int homeShip = -1, targetShip = -1;
    int targetIsland = -1, homeIsland = -1;   // the island being attacked / the side's own island
    int needKills = 0;                       // ground missions: what counts as the job done
};

void setupMission(World& w, Mission& m, MissionType t, Type playerType, uint64_t seed);
void updateMission(World& w, Mission& m, float dt);
std::string debrief(const World& w, const Mission& m);
// Bearing (deg, from north) and range (nm) from a to b, as a fighter director would give it.
void bearingRange(V3 from, V3 to, float& bearingDeg, float& rangeNm);

} // namespace pac
