// Prints what core/apps decides, for open-test.sh to compare with xdg-mime.
//   open-test type FILE...      the MIME type of each file
//   open-test default MIME...   the desktop id of the app that opens each type ("-" for none)
//   open-test command ID TARGET the command that app would run
#include <cstdio>
#include <cstring>

#include "apps.hpp"

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    if (!strcmp(argv[1], "type"))
        for (int i = 2; i < argc; i++) printf("%s\n", mime_type(argv[i]).c_str());
    else if (!strcmp(argv[1], "default"))
        for (int i = 2; i < argc; i++) {
            auto a = default_app(argv[i]);
            printf("%s\n", a ? a->id.c_str() : "-");
        }
    else if (!strcmp(argv[1], "command") && argc == 4) {
        auto a = app_by_id(argv[2]);
        if (!a) return 1;
        printf("%s\n", open_command(*a, argv[3]).c_str());
    } else
        return 2;
    return 0;
}
