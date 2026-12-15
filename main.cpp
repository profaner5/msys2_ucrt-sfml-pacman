#include "engine.hpp"
#include <iostream>
#include <string>

int main(int argc, char* argv[]) {
    std::string mapPath;
    if (argc > 1) mapPath = argv[1];

    pacman::Game game(mapPath);
    std::cout << "Map source: " << game.mapSource() << std::endl;
    std::cout << "Controls: Arrows - move, P - pause, R - restart" << std::endl;
    game.run();
    return 0;
}
