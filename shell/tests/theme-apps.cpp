// Test helper for theme-apps-test.sh: theme_apps on or off against $XDG_CONFIG_HOME, as
// eclipsed would do it (palette files first, then the links). Prints what changed.
#include <cstdio>
#include <cstring>

#include "config.hpp"
#include "theme.hpp"

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    config().load();
    theme::apply();
    theme::export_desktop();
    printf("%s\n", theme::link_apps(strcmp(argv[1], "on") == 0).c_str());
}
