#include "auth.hpp"

#include <fcntl.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cstdlib>
#include <cstring>

namespace {

constexpr size_t MAX_PASSWORD = 512;

struct Conversation {
    const char* password;
    std::string message; // the last thing PAM told us
};

// PAM asks; we answer every hidden prompt with the password and remember what it says.
int converse(int n, const pam_message** msg, pam_response** resp, void* data) {
    auto* c = static_cast<Conversation*>(data);
    if (n <= 0 || n > PAM_MAX_NUM_MSG) return PAM_CONV_ERR;
    auto* out = static_cast<pam_response*>(calloc((size_t)n, sizeof(pam_response)));
    if (!out) return PAM_BUF_ERR;
    for (int i = 0; i < n; i++) {
        switch (msg[i]->msg_style) {
            case PAM_PROMPT_ECHO_OFF:
            case PAM_PROMPT_ECHO_ON:
                out[i].resp = strdup(c->password); // PAM wipes and frees it
                if (!out[i].resp) {
                    for (int k = 0; k < i; k++) free(out[k].resp);
                    free(out);
                    return PAM_BUF_ERR;
                }
                break;
            case PAM_ERROR_MSG:
            case PAM_TEXT_INFO:
                if (msg[i]->msg) c->message = msg[i]->msg;
                break;
            default: break;
        }
    }
    *resp = out;
    return PAM_SUCCESS;
}

Auth::Result run_pam(const char* password, std::string& message) {
    Conversation convo{password, ""};
    const pam_conv conv{converse, &convo};
    pam_handle_t*  pam  = nullptr;
    const std::string user = Auth::user_name();
    if (user.empty()) {
        message = "Can't work out who is logged in";
        return Auth::Result::Error;
    }
#ifdef ECLIPSE_LOCK_TEST_PAM_DIR
    // Test builds only (never installed): a PAM folder of our own, so the unlock path can be
    // exercised in a throwaway compositor without a real password.
    int r = pam_start_confdir("eclipse-lock-test", user.c_str(), &conv, ECLIPSE_LOCK_TEST_PAM_DIR, &pam);
#else
    int r = pam_start(Auth::service(), user.c_str(), &conv, &pam);
#endif
    if (r != PAM_SUCCESS) {
        message = "PAM isn't set up for the lock screen";
        return Auth::Result::Error;
    }
    r = pam_authenticate(pam, 0);
    if (r == PAM_SUCCESS) pam_setcred(pam, PAM_REFRESH_CRED); // e.g. renew a Kerberos ticket; failing is harmless
    message = convo.message;
    Auth::Result res;
    switch (r) {
        case PAM_SUCCESS: res = Auth::Result::Ok; break;
        case PAM_AUTH_ERR:
        case PAM_USER_UNKNOWN:
        case PAM_PERM_DENIED:
        case PAM_MAXTRIES:
        case PAM_ACCT_EXPIRED: res = Auth::Result::Denied; break;
        default:
            res = Auth::Result::Error;
            if (message.empty()) message = pam_strerror(pam, r);
            break;
    }
    pam_end(pam, r);
    return res;
}

} // namespace

const char* Auth::service() {
    // Our own file if the installer put one there; otherwise the stack every lock screen
    // ends up including anyway.
    static const char* s = access("/etc/pam.d/eclipse-lock", R_OK) == 0 ? "eclipse-lock" : "login";
    return s;
}

std::string Auth::user_name() {
    if (passwd* pw = getpwuid(getuid()); pw && pw->pw_name) return pw->pw_name;
    return "";
}

Auth::Auth() {
    if (pipe2(m_pipe, O_CLOEXEC | O_NONBLOCK) < 0) m_pipe[0] = m_pipe[1] = -1;
}

Auth::~Auth() {
    if (m_worker.joinable()) m_worker.join();
    if (m_pipe[0] >= 0) close(m_pipe[0]);
    if (m_pipe[1] >= 0) close(m_pipe[1]);
}

void Auth::check(const char* password, size_t len) {
    if (m_busy || len == 0 || len >= MAX_PASSWORD) return;
    if (m_worker.joinable()) m_worker.join();
    m_busy   = true;
    m_result = Result::Pending;
    // The copy the worker reads lives in its own locked page.
    char* copy = static_cast<char*>(mmap(nullptr, MAX_PASSWORD, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (copy == MAP_FAILED) {
        m_result  = Result::Error;
        m_message = "Out of memory";
        if (write(m_pipe[1], "x", 1) < 0) {}
        return;
    }
    mlock(copy, MAX_PASSWORD);
    memcpy(copy, password, len);
    copy[len] = 0;
    m_worker  = std::thread([this, copy] {
        std::string msg;
        Result      r = run_pam(copy, msg);
        explicit_bzero(copy, MAX_PASSWORD);
        munmap(copy, MAX_PASSWORD);
        m_message = std::move(msg);
        m_result  = r;
        if (write(m_pipe[1], "x", 1) < 0) {} // wakes the main loop; it reads the result after this
    });
}

Auth::Result Auth::take(std::string& message) {
    char buf[8];
    if (read(m_pipe[0], buf, sizeof buf) <= 0) return Result::Pending;
    if (m_worker.joinable()) m_worker.join();
    m_busy  = false;
    message = m_message;
    return m_result;
}

Auth::Result Auth::check_now(const char* password, size_t len, std::string& message) {
    if (len == 0 || len >= MAX_PASSWORD) return Result::Denied;
    return run_pam(password, message);
}
