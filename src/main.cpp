#include "app.h"

#include <SDL3/SDL_main.h>

int main(int argc, char *argv[])
{
    const cp::LaunchOptions options = cp::parseLaunchOptions(argc, argv);
    return cp::runApplication(options);
}
