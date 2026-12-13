#pragma once
// AI pilots fly the same flight model and suffer the same damage as the player: they only move the stick,
// throttle, trigger and switches.
#include "World.hpp"

namespace pac {

enum class Role : uint8_t { Fighter, Escort, DiveBomber, TorpedoBomber, Drone, Patrol, Ferry, Strafer, LevelBomber };
enum class AIState : uint8_t { Cruise, Engage, Defend, Extend, Approach, Dive, PullOut, Egress, RTB, Bailing,
                               TorpedoRun, Join, Final, Bolter, Landed };

struct AIPilot {
    int id = -1; Role role = Role::Fighter;
    int leader = -1; V3 slot{};        // formation offset in the leader's body frame
    int target = -1; AIState state = AIState::Cruise;
    float skill = 0.6f;                // 0 green .. 1 ace
    float timer = 0, burst = 0, retarget = 0, bailTimer = -1;
    V3 home{}; float cruiseAlt = 3500, cruiseIas = 85;
    V3 patrolCenter{}; float patrolRadius = 3000;
    V3 aimJitter{};
    V3 aimBias{};
    V3 aimDir{}; bool aimValid = false;  // strafing: where the guns should be pointing (the fine stick work the steering can't do)                      // strafing: the integral of the aim error (trims out the steady offset)
    float maxG = 6.0f;
    bool launch = true;                // on deck: take off when the timer allows (false: parked)
    float launchAt = 3.0f;             // seconds after spawn
    bool recover = true;               // land back aboard when the job is done
    int targetShip = -1;               // bombers: the ship to attack
    float joinSide = 1;                // which side of the wake the join point is on
    // ground attack: the area (an airfield, a beachhead) and the target picked in it: a ground unit or a parked aircraft
    bool groundAttack = false; V3 groundPoint{}; int gKind = -1, gId = -1; int passes = 0;
};

void aiThink(World& w, AIPilot& p, float dt);
// Fly the carrier approach and land (used by the AI and the player's autopilot). Returns false once aboard.
bool flyRecovery(World& w, AIPilot& p, Aircraft& a, float dt);

// Flight-control helpers (exposed for the player's autopilot and tests).
// velocityVector: steer the flight path (the approach) instead of the nose (gunnery)
void steerTo(Aircraft& a, V3 dirWorld, float maxG, float precision = 0, bool velocityVector = false);
void holdSpeed(Aircraft& a, float targetIas);
V3 leadDirection(const Aircraft& shooter, const Aircraft& target, float muzzleVel);

} // namespace pac
