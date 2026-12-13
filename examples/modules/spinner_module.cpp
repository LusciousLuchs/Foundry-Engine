// Sample Foundry module. Data-driven gameplay from scene properties, no engine changes needed:
//   prop.spin=<deg/s>        rotates the entity about Y
//   prop.bob=<amplitude>     bobs it up and down
//   trigger prop.action=hide prop.target=<entity>        hides the target when the player or a body enters
//   trigger prop.action=teleport prop.to=x,y,z           moves the player
// plus a console command:  spin <deg/s>   (sets prop.spin on every entity that has one)
#include "foundry_module.hpp"
#include <cmath>
#include <map>

struct Spinner : foundry::Module {
    std::map<int, float> baseY;
    void init() override {
        log("spinner ready");
        command("spin", "spin <deg/s>: change the spin speed of every spinning entity", [](void* user, const char* args, void*) {
            auto* self = static_cast<Spinner*>(user);
            float v = float(std::atof(args));
            int n = 0;
            for (int i = 0; i < self->count(); ++i) if (self->prop(i, "spin")) { self->exec(std::string("set ") + self->name(i) + " prop.spin=" + std::to_string(v)); ++n; }
            self->log("spin set to " + std::to_string(v) + " on " + std::to_string(n) + " entities");
        });
    }
    void update(float dt) override {
        for (int i = 0; i < count(); ++i) {
            if (const char* s = prop(i, "spin")) { float r[3]; rotation(i, r); r[1] += float(std::atof(s)) * dt; setRotation(i, r); }
            if (const char* b = prop(i, "bob")) {
                float p[3]; position(i, p);
                if (!baseY.count(i)) baseY[i] = p[1];
                p[1] = baseY[i] + float(std::atof(b)) * std::sin(time() * 2.0f);
                setPosition(i, p);
            }
        }
    }
    void onEvent(const char* type, const char* a, const char* b) override {
        if (std::string(type) != "trigger_enter") return;
        int t = find(a); if (t < 0) return;
        const char* action = prop(t, "action"); if (!action) return;
        if (std::string(action) == "hide") { if (const char* tg = prop(t, "target")) exec(std::string("set ") + tg + " visible=0"); log(std::string(b) + " triggered " + a + ": hid target"); }
        else if (std::string(action) == "teleport" && std::string(b) == "player") {
            if (const char* to = prop(t, "to")) { float p[3]; if (std::sscanf(to, "%f,%f,%f", &p[0], &p[1], &p[2]) == 3) setPlayerPosition(p); }
        }
    }
};
FOUNDRY_MODULE("spinner", Spinner)
