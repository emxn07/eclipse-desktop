#pragma once
#include <cstddef>
#include <string>
#include <thread>

// Password checking for the lock screen. Eclipse never looks at passwords itself: the
// check is PAM's, through the same stack `login` uses (pam_unix, faillock, and whatever
// else this machine has configured: fingerprint readers, systemd-homed, LDAP...).
//
// pam_authenticate() deliberately takes a couple of seconds after a wrong password, so it
// runs on a worker thread and reports back through a file descriptor; the lock screen
// keeps drawing and the clock keeps moving.
class Auth {
  public:
    enum class Result { Pending, Ok, Denied, Error };

    Auth();
    ~Auth();
    Auth(const Auth&)            = delete;
    Auth& operator=(const Auth&) = delete;

    int  fd() const { return m_pipe[0]; } // readable when a check has finished
    bool busy() const { return m_busy; }

    // Start checking. The password is copied into memory that is never swapped out and is
    // wiped as soon as PAM has answered; the caller should wipe its own copy straight away.
    void check(const char* password, size_t len);

    // Call when fd() is readable. `message` is what PAM had to say, if anything
    // (e.g. "The account is locked due to 3 failed logins").
    Result take(std::string& message);

    // The same check, waiting for the answer (used by `eclipse-lock --check`).
    static Result check_now(const char* password, size_t len, std::string& message);

    static const char* service();  // which /etc/pam.d file is in use
    static std::string user_name();

  private:
    int         m_pipe[2] = {-1, -1};
    bool        m_busy    = false;
    std::thread m_worker;
    Result      m_result  = Result::Pending; // written by the worker before it signals the pipe
    std::string m_message;
};
