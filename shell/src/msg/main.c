/* eclipse-msg: send one command to the running eclipsed and print its answer.
 *
 *   eclipse-msg volume up 5
 *   eclipse-msg dnd toggle
 *   eclipse-msg help
 *
 * This is what keybinds run, so it is written in C against libc alone: it starts in well
 * under a millisecond, where a program linked against the drawing libraries takes ten.
 * Exit status: 0 done, 1 eclipsed isn't running, 2 eclipsed refused the command.
 */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int main(int argc, char** argv) {
    if (argc < 2) {
        fputs("usage: eclipse-msg <command...>   (try: eclipse-msg help)\n", stderr);
        return 2;
    }
    char   cmd[2048];
    size_t len = 0;
    for (int i = 1; i < argc; i++) {
        size_t n = strlen(argv[i]);
        if (len + n + 2 >= sizeof cmd) {
            fputs("eclipse-msg: command too long\n", stderr);
            return 2;
        }
        if (i > 1) cmd[len++] = ' ';
        memcpy(cmd + len, argv[i], n);
        len += n;
    }
    cmd[len++] = '\n';

    const char*        dir = getenv("XDG_RUNTIME_DIR");
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (snprintf(addr.sun_path, sizeof addr.sun_path, "%s/eclipse.sock", dir && *dir ? dir : "/tmp") >= (int)sizeof addr.sun_path) return 1;

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0 || connect(fd, (struct sockaddr*)&addr, sizeof addr) < 0) return 1; /* quiet: binds fall back with || */
    if (write(fd, cmd, len) != (ssize_t)len) return 1;

    char   reply[4096];
    size_t got = 0;
    for (;;) {
        struct pollfd p = {fd, POLLIN, 0};
        if (poll(&p, 1, 1000) <= 0) break;
        ssize_t n = read(fd, reply + got, sizeof reply - 1 - got);
        if (n <= 0) break;
        got += (size_t)n;
        if (got >= sizeof reply - 1 || memchr(reply, '\n', got)) break;
    }
    reply[got] = 0;
    close(fd);
    if (got && strcmp(reply, "ok\n") != 0) fputs(reply, strncmp(reply, "error", 5) == 0 ? stderr : stdout);
    return strncmp(reply, "error", 5) == 0 ? 2 : 0;
}
