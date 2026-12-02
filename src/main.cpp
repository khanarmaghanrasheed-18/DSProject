// main.cpp - PaperTrail entry point.
//   papertrail              interactive: reads commands from the keyboard
//   papertrail script.txt   runs the script, then behaves as if exit was typed
// The allocation report is printed after the engine has freed everything.
#include <fstream>
#include <iostream>
#include "engine.h"
#include "tracker.h"

int main(int argc, char** argv) {
    trackerBegin();
    int rc = 0;
    {
        Engine* engine = new Engine;
        if (argc > 1) {
            std::ifstream script(argv[1]);
            if (!script) std::cout << "error: cannot open " << argv[1] << "\n";
            else engine->runStream(script, true, false);
        } else {
            engine->runStream(std::cin, false, true);
        }
        engine->finish();
        rc = engine->exitCode;
        delete engine;
    }
    std::cout.flush();
    int leak = trackerReport();
    return rc != 0 ? rc : leak;
}
