#pragma once
// POSIX only.

#include <cerrno>
#include <fcntl.h>
#include <spawn.h>
#include <string>
#include <string_view>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

extern char** environ;

namespace sgrn::utils
{

/// Runs a tool without a shell. The password goes through the child's
/// environment, never its command line. Returns the exit code, or -1.
inline int runTool(const std::vector<std::string>& t_args, const char* t_password = nullptr, bool t_quiet = false) {
    if (t_args.empty())
        return -1;

    std::vector<char*> argv;
    for (const std::string& arg : t_args)
        argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);

    std::string password_entry;
    std::vector<char*> envp;
    for (char** entry = environ; *entry != nullptr; ++entry) {
        if (t_password == nullptr || !std::string_view(*entry).starts_with("PGPASSWORD="))
            envp.push_back(*entry);
    }
    if (t_password != nullptr) {
        password_entry = std::string("PGPASSWORD=") + t_password;
        envp.push_back(password_entry.data());
    }
    envp.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    if (t_quiet) {
        posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_adddup2(&actions, STDOUT_FILENO, STDERR_FILENO);
    }

    pid_t pid = -1;
    const int spawn_rc = ::posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), envp.data());
    posix_spawn_file_actions_destroy(&actions);
    if (spawn_rc != 0)
        return -1;

    int status = 0;
    while (::waitpid(pid, &status, 0) == -1) {
        if (errno != EINTR)
            return -1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

} // namespace sgrn::utils
