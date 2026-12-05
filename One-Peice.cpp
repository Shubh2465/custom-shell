
#include <iostream>
#include <unistd.h>
#include <sys/wait.h>
#include <vector>
#include <sstream>
#include <cstdlib>
#include <cstdio>
#include <fcntl.h>
#include <cerrno>
#include <signal.h>
#include <array>

using namespace std;

struct Redirection {
    string pathname;
    int flags;
    int target_fd;
};

int main() {
    string input;

    while (true) {

        // 1. Display shell prompt
        char cwd[1024];

        if (getcwd(cwd, sizeof(cwd)) == nullptr) {
            perror("getcwd");
            return 1;
        }

        string current = cwd;
        char* home = getenv("HOME");

        if (home != nullptr) {
            string home_dir = home;

            if (current == home_dir ||
                current.find(home_dir + "/") == 0) {
                current.replace(0, home_dir.size(), "~");
            }
        }

        cout << "Enma:" << current << ">";

        if (!getline(cin, input))
            break;

        // 2. Tokenize input
        stringstream ss(input);
        vector<string> tokens;
        string token;

        while (ss >> token) {
            tokens.push_back(token);
        }

        if (tokens.empty())
            continue;

        // 3. Parse pipeline
        vector<vector<string>> commands;
        vector<string> current_command;
        bool valid = true;

        for (const auto& s : tokens) {

            if (s == "|") {

                if (!current_command.empty()) {
                    commands.push_back(current_command);
                    current_command.clear();
                }
                else {
                    cerr << "Missing command\n";
                    valid = false;
                    break;
                }
            }
            else {
                current_command.push_back(s);
            }
        }

        if (!valid)
            continue;

        if (current_command.empty()) {
            cerr << "Missing command\n";
            continue;
        }

        // Push final command
        commands.push_back(current_command);

        int n = commands.size();

        // 4. Execute pipeline
        if (n > 1) {

            // Reject redirections inside pipelines for now
            for (const auto& s : tokens) {
                if (s == ">" || s == ">>" ||
                    s == "<" || s == "2>") {

                    cerr << "Redirection with pipes not supported yet\n";
                    valid = false;
                    break;
                }
            }

            if (!valid)
                continue;

            // Reject built-ins inside pipelines
            for (const auto& cmd : commands) {
                if (cmd[0] == "cd" ||
                    cmd[0] == "pwd" ||
                    cmd[0] == "help" ||
                    cmd[0] == "exit") {

                    cerr << "Built-ins in pipes not supported yet\n";
                    valid = false;
                    break;
                }
            }

            if (!valid)
                continue;

            // Create N-1 pipes
            vector<array<int, 2>> pipes(n - 1);
            vector<pid_t> pids;

            pids.reserve(n);

            for (int i = 0; i < n - 1; i++) {

                if (pipe(pipes[i].data()) == -1) {
                    perror("pipe");

                    // Close previously created pipes
                    for (int j = 0; j < i; j++) {
                        close(pipes[j][0]);
                        close(pipes[j][1]);
                    }

                    valid = false;
                    break;
                }
            }

            if (!valid)
                continue;

            // Create N child processes
            for (int i = 0; i < n; i++) {

                pid_t pid = fork();

                if (pid == 0) {

                    // Redirect stdin from previous pipe
                    if (i > 0) {
                        if (dup2(pipes[i - 1][0],
                                 STDIN_FILENO) == -1) {

                            perror("dup2");
                            _exit(1);
                        }
                    }

                    // Redirect stdout to current pipe
                    if (i < n - 1) {
                        if (dup2(pipes[i][1],
                                 STDOUT_FILENO) == -1) {

                            perror("dup2");
                            _exit(1);
                        }
                    }

                    // Close all original pipe descriptors
                    for (int j = 0; j < n - 1; j++) {
                        close(pipes[j][0]);
                        close(pipes[j][1]);
                    }

                    // Prepare arguments for current command
                    vector<char*> args;

                    for (auto& str : commands[i]) {
                        args.push_back(&str[0]);
                    }

                    args.push_back(nullptr);

                    // Execute current command
                    execvp(args[0], args.data());

                    perror("execvp");
                    _exit(1);
                }
                else if (pid > 0) {

                    // Store child PID
                    pids.push_back(pid);
                }
                else {
                    perror("fork");
                    valid = false;
                    break;
                }
            }

            // Parent closes all pipe descriptors
            for (int j = 0; j < n - 1; j++) {
                close(pipes[j][0]);
                close(pipes[j][1]);
            }

            // Handle partial fork failure
            if (!valid) {
                for (pid_t pid : pids) {
                    kill(pid, SIGKILL);
                }
            }

            // Wait for all created children
            for (pid_t pid : pids) {
                while (waitpid(pid, nullptr, 0) == -1 &&
                       errno == EINTR) {}
            }

            // Return to shell prompt
            continue;
        }

        // 5. Handle built-in commands
        if (tokens[0] == "exit") {
            break;
        }

        if (tokens[0] == "cd") {

            if (tokens.size() < 2) {
                cerr << "cd: missing arguments\n";
            }
            else if (chdir(tokens[1].c_str()) == -1) {
                perror("cd");
            }

            continue;
        }

        if (tokens[0] == "pwd") {

            char pwd[1024];

            if (getcwd(pwd, sizeof(pwd)) == nullptr) {
                perror("pwd");
            }
            else {
                cout << pwd << endl;
            }

            continue;
        }

        if (tokens[0] == "help") {

            cout << "Built-in commands:\n";
            cout << "cd <directory> - Change directory\n";
            cout << "pwd - Print working directory\n";
            cout << "help - Display available commands\n";
            cout << "exit - Exit shell\n";

            continue;
        }

        // 6. Parse redirections
        vector<Redirection> redirections;

        for (size_t i = 0; i < tokens.size();) {

            if (tokens[i] == ">" ||
                tokens[i] == ">>" ||
                tokens[i] == "<" ||
                tokens[i] == "2>") {

                // Validate filename
                if (i + 1 >= tokens.size()) {
                    cerr << "syntax error: expected filename after '"
                         << tokens[i] << "'\n";

                    valid = false;
                    break;
                }

                int flags;
                int target_fd;

                if (tokens[i] == "<") {
                    flags = O_RDONLY;
                    target_fd = STDIN_FILENO;
                }
                else if (tokens[i] == ">>") {
                    flags = O_WRONLY | O_CREAT | O_APPEND;
                    target_fd = STDOUT_FILENO;
                }
                else if (tokens[i] == "2>") {
                    flags = O_WRONLY | O_CREAT | O_TRUNC;
                    target_fd = STDERR_FILENO;
                }
                else {
                    flags = O_WRONLY | O_CREAT | O_TRUNC;
                    target_fd = STDOUT_FILENO;
                }

                string pathname = tokens[i + 1];

                redirections.push_back({
                    pathname,
                    flags,
                    target_fd
                });

                tokens.erase(tokens.begin() + i,
                             tokens.begin() + i + 2);
            }
            else {
                i++;
            }
        }

        if (!valid)
            continue;

        if (tokens.empty()) {
            cerr << "syntax error: missing command\n";
            continue;
        }

        // 7. Prepare arguments for execvp()
        vector<char*> args;

        for (auto& str : tokens) {
            args.push_back(&str[0]);
        }

        args.push_back(nullptr);

        // 8. Execute normal external command
        pid_t pid = fork();

        if (pid == 0) {

            // Apply redirections sequentially
            for (const auto& re : redirections) {

                int fd = open(re.pathname.c_str(),
                              re.flags, 0644);

                if (fd == -1) {
                    perror("open");
                    _exit(1);
                }

                if (dup2(fd, re.target_fd) == -1) {
                    perror("dup2");
                    _exit(1);
                }

                if (fd != re.target_fd && close(fd) == -1) {
                    perror("close");
                    _exit(1);
                }
            }

            execvp(args[0], args.data());

            perror("execvp");
            _exit(1);
        }
        else if (pid > 0) {

            while (waitpid(pid, nullptr, 0) == -1 &&
                   errno == EINTR) {}
        }
        else {
            perror("fork");
        }
    }

    return 0;
}

