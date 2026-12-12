#pragma once
#include <string>
#include <vector>
struct Editor2DOptions {
    std::string path, renderOut, preselect;
    std::vector<std::string> cmds;
    int width = 1280, height = 720;
    bool saveInRender = false, play = false;
};
// The 2D level editor (.fmap files). Returns a process exit code.
int run2D(const Editor2DOptions& opt);
