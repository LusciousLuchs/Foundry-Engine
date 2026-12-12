// Camera rig: cockpit (free look), chase, orbit, padlock, tower / LSO platform, fly-by and other aircraft.
// Works in the simulation's frame; the scene turns the result into a Godot camera at the floating origin.
#include "Camera.hpp"

namespace fd {
using namespace pac;

const char* viewName(View v) {
    static const char* n[] = {"Cockpit", "Chase", "Orbit", "Padlock", "Tower", "Fly-by", "Other aircraft"};
    return n[int(v) < int(View::COUNT) ? int(v) : 0];
}

static int pickPadlock(const World& w, const Aircraft& me) {
    int best = -1; float bd = 1e9f;
    for (size_t i = 0; i < w.aircraft.size(); ++i) {
        const Aircraft& o = *w.aircraft[i];
        if (int(i) == me.id || o.side == me.side || !o.alive() || w.doomed(o)) continue;
        const V3 d = o.pos - me.pos;
        const float dist = len(d) * (1.5f - 0.5f * dot(norm(d), me.forward()));
        if (dist < bd) { bd = dist; best = int(i); }
    }
    return best;
}

void updateCamera(CameraState& cam, const World& w, float dt, const PointerState& ptr) {
    const Aircraft* pl = w.player >= 0 ? &w.ac(w.player) : nullptr;
    if (!pl) return;
    const Aircraft* focus = pl;
    if (cam.view == View::Other) {
        const int n = int(w.aircraft.size());
        if (cam.otherIdx < 0 || cam.otherIdx >= n) cam.otherIdx = (w.player + 1) % n;
        if (w.ac(cam.otherIdx).status == Status::Sunk) {   // gone under: move on to the next aircraft above water
            for (int k = 1; k < n; ++k) {
                const int j = (cam.otherIdx + k) % n;
                if (j != w.player && w.ac(j).status != Status::Sunk) { cam.otherIdx = j; cam.smoothInit = false; break; }
            }
        }
        focus = &w.ac(cam.otherIdx);
    }
    const float mdx = ptr.delta.x, mdy = ptr.delta.y, wheel = ptr.wheel;
    const bool rmb = ptr.right;
    const Euler e = toEuler(focus->rot);
    const V3 worldUp{0, 1, 0};

    auto chase = [&](const Aircraft& a) {
        if (rmb) { cam.yaw += mdx * 0.006f; cam.pitch = clampf(cam.pitch - mdy * 0.006f, -1.3f, 1.3f); }
        else { cam.yaw *= std::exp(-dt * 1.5f); cam.pitch *= std::exp(-dt * 1.5f); }
        cam.dist = clampf(cam.dist * (1 - wheel * 0.1f), 6, 400);
        const V3 vdir = len(a.vel) > 20 ? norm(a.vel) : a.forward();
        V3 back = norm(lerp(a.forward(), vdir, 0.5f));
        if (!a.alive() || a.status != Status::Flying || a.altitude < 30) back = norm(V3{std::cos(e.heading), 0, std::sin(e.heading)});
        const V3 side = norm(cross(back, worldUp));
        V3 dir = norm(back * std::cos(cam.yaw) + side * std::sin(cam.yaw));
        dir = norm(dir * std::cos(cam.pitch + 0.16f) + worldUp * -std::sin(cam.pitch + 0.16f));
        V3 want = a.pos - dir * cam.dist;
        if (want.y < 2) want.y = 2;
        if (!cam.smoothInit) { cam.smoothEye = want; cam.smoothInit = true; }
        const V3 rel = cam.smoothEye - a.pos, relWant = want - a.pos;
        cam.smoothEye = a.pos + lerp(rel, relWant, 1 - std::exp(-dt * 6.0f));
        cam.eye = cam.smoothEye;
        cam.fwd = norm(a.pos + a.forward() * 4.0f - cam.eye);
        cam.up = norm(lerp(worldUp, a.up(), 0.35f));
        cam.fovy = 55;
    };

    switch (cam.view) {
    case View::Cockpit: case View::Padlock: {
        const Aircraft& a = *pl;
        if (cam.view == View::Padlock) {
            if (cam.padlockTarget < 0 || cam.padlockTarget >= int(w.aircraft.size()) || !w.ac(cam.padlockTarget).alive() ||
                w.doomed(w.ac(cam.padlockTarget)))
                cam.padlockTarget = pickPadlock(w, a);
            if (cam.padlockTarget >= 0) {
                const V3 d = a.rot.unrotate(norm(w.ac(cam.padlockTarget).pos - a.toWorld(a.def->eye)));
                const float ty = std::atan2(d.z, d.x), tp = std::asin(clampf(d.y, -1, 1));
                cam.headYaw = lerpf(cam.headYaw, clampf(ty, -2.6f, 2.6f), 1 - std::exp(-dt * 8));
                cam.headPitch = lerpf(cam.headPitch, clampf(tp, -0.5f, 1.45f), 1 - std::exp(-dt * 8));
            }
        } else if (rmb) {
            cam.headYaw = clampf(cam.headYaw + mdx * 0.005f, -2.7f, 2.7f);
            cam.headPitch = clampf(cam.headPitch - mdy * 0.005f, -0.6f, 1.5f);
        } else {
            cam.headYaw *= std::exp(-dt * 3); cam.headPitch *= std::exp(-dt * 3);
        }
        const V3 lb{std::cos(cam.headPitch) * std::cos(cam.headYaw), std::sin(cam.headPitch), std::cos(cam.headPitch) * std::sin(cam.headYaw)};
        const float sh = a.buffet * 0.012f + a.vibration * 0.006f + cam.shake;
        static Rng r(7);
        V3 eyeB = a.def->eye + V3{0, -std::max(0.0f, a.gLoad - 1) * 0.008f, 0} + V3{r.normal(), r.normal(), r.normal()} * sh;
        eyeB.y = std::max(eyeB.y, a.def->eye.y - 0.15f);
        cam.eye = a.toWorld(eyeB);
        cam.fwd = a.rot.rotate(lb);
        cam.up = a.rot.rotate(norm(V3{-lb.x * lb.y, 1 - lb.y * lb.y, -lb.z * lb.y}));
        if (wheel != 0) cam.fovy = clampf(cam.fovy - wheel * 4, 30, 85);
        if (cam.fovy < 30 || cam.fovy > 85) cam.fovy = 68;
        break;
    }
    case View::Chase: chase(*pl); break;
    case View::Other: chase(*focus); break;
    case View::Orbit: {
        if (rmb || ptr.left) { cam.yaw += mdx * 0.006f; cam.pitch = clampf(cam.pitch - mdy * 0.006f, -1.4f, 1.4f); }
        cam.dist = clampf(cam.dist * (1 - wheel * 0.1f), 6, 600);
        const V3 d{std::cos(cam.pitch) * std::cos(cam.yaw), std::sin(cam.pitch), std::cos(cam.pitch) * std::sin(cam.yaw)};
        cam.eye = pl->pos + d * cam.dist;
        if (cam.eye.y < 1.5f) cam.eye.y = 1.5f;
        cam.fwd = norm(pl->pos - cam.eye); cam.up = worldUp; cam.fovy = 55;
        break;
    }
    case View::Tower: {
        // near the ship: the LSO platform on the port quarter; further out: the island's flag bridge
        const int home = w.homeCarrier(*pl);
        const Ship& cv = w.ships[size_t(home >= 0 ? home : w.carrier)];
        const bool near = len(pl->pos - cv.pos) < 3500;
        cam.eye = cv.toWorld(near ? V3{cv.deckAft + 13, cv.deckY + 1.2f, -cv.deckHalfW - 1.0f} : V3{cv.island.lo.x + 14, cv.island.hi.y + 4, cv.island.lo.z});
        cam.fwd = norm(pl->pos - cam.eye); cam.up = worldUp;
        const float dist = len(pl->pos - cam.eye);
        cam.fovy = clampf(2 * std::atan(30.0f / std::max(dist, 1.0f)) / kDeg, 6, 60);
        break;
    }
    case View::FlyBy: {
        const V3 ahead = pl->pos + norm(pl->vel.y * pl->vel.y + pl->vel.x * pl->vel.x > 1 ? pl->vel : pl->forward()) * 350.0f;
        if (!cam.flyByValid || dot(pl->pos - cam.flyByPoint, pl->forward()) > 180 || len(pl->pos - cam.flyByPoint) > 900) {
            cam.flyByPoint = ahead + pl->right() * 25.0f + V3{0, -8, 0};
            if (cam.flyByPoint.y < 3) cam.flyByPoint.y = 3;
            cam.flyByValid = true;
        }
        cam.eye = cam.flyByPoint; cam.fwd = norm(pl->pos - cam.eye); cam.up = worldUp;
        cam.fovy = clampf(2 * std::atan(25.0f / std::max(len(pl->pos - cam.eye), 1.0f)) / kDeg, 8, 60);
        break;
    }
    default: break;
    }
    // keep external eyes out of the water and out of the ships
    if (cam.eye.y < 0.8f) cam.eye.y = 0.8f;
    if (cam.view != View::Cockpit && cam.view != View::Padlock && cam.view != View::Tower)
        for (const Ship& s : w.ships) {
            V3 l = s.toLocal(cam.eye);
            if (std::fabs(l.x) < s.length * 0.5f + 2 && std::fabs(l.z) < s.beam * 0.5f + 4 && l.y < s.deckY + 1.5f) {
                l.y = s.deckY + 1.5f;
                cam.eye = s.toWorld(l);
                if (cam.view == View::Chase || cam.view == View::Other) cam.smoothEye = cam.eye;
                cam.fwd = norm(focus->pos - cam.eye);
            }
        }
    cam.shake *= std::exp(-dt * 6);
    const V3 r = norm(cross(cam.fwd, cam.up));
    cam.up = norm(cross(r, cam.fwd));
}

bool project(const CameraState& cam, godot::Vector2 screen, V3 world, godot::Vector2& out) {
    const float W = screen.x, H = screen.y;
    const V3 rel = world - cam.eye;
    const V3 right = norm(cross(cam.fwd, cam.up));
    const float z = dot(rel, cam.fwd);
    if (z < 0.3f) return false;
    const float th = std::tan(cam.fovy * 0.5f * kDeg), aspect = W / H;
    out.x = W * 0.5f + dot(rel, right) / (z * th * aspect) * W * 0.5f;
    out.y = H * 0.5f - dot(rel, cam.up) / (z * th) * H * 0.5f;
    return true;
}

}  // namespace fd
