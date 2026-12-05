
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
#include <string>

using namespace std;

struct Redirection {
    string pathname;
    int flags;
    int target_fd;
};

struct Command {
    vector<string> args;
    vector<Redirection> redirections;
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

        // 3. Parse commands and redirections
        vector<Command> commands;
        Command current_command;
        bool valid = true;

        for (size_t i = 0; i < tokens.size();) {

            if (tokens[i] == "|") {

                if (current_command.args.empty()) {
                    cerr << "Syntax error: missing command\n";
                    valid = false;
                    break;
                }

                commands.push_back(current_command);

                // Reset arguments and redirections
                current_command = Command{};

                i++;
            }
            else if (tokens[i] == ">" ||
                     tokens[i] == ">>" ||
                     tokens[i] == "<" ||
                     tokens[i] == "2>") {

                // Validate filename
                if (i + 1 >= tokens.size() ||
                    tokens[i + 1] == "|" ||
                    tokens[i + 1] == ">" ||
                    tokens[i + 1] == ">>" ||
                    tokens[i + 1] == "<" ||
                    tokens[i + 1] == "2>") {

                    cerr << "Syntax error: expected filename after '"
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

                current_command.redirections.push_back({
                    tokens[i + 1],
                    flags,
                    target_fd
                });

                // Skip operator and filename
                i += 2;
            }
            else {

                current_command.args.push_back(tokens[i]);
                i++;
            }
        }

        if (!valid)
            continue;

        // Validate final command
        if (current_command.args.empty()) {
            cerr << "Syntax error: missing command\n";
            continue;
        }

        commands.push_back(current_command);

        int n = commands.size();

        // 4. Validate built-in commands
        for (const auto& cmd : commands) {

            const string& name = cmd.args[0];

            if (name == "cd" ||
                name == "pwd" ||
                name == "help" ||
                name == "exit") {

                if (n > 1) {
                    cerr << "Built-ins in pipelines not supported yet\n";
                    valid = false;
                    break;
                }

                if (!cmd.redirections.empty()) {
                    cerr << "Built-in redirection not supported yet\n";
                    valid = false;
                    break;
                }
            }
        }

        if (!valid)
            continue;

        // 5. Execute built-in commands in parent
        if (n == 1) {

            const auto& args = commands[0].args;

            if (args[0] == "exit") {
                break;
            }

            if (args[0] == "cd") {

                if (args.size() < 2) {
                    cerr << "cd: missing arguments\n";
                }
                else if (chdir(args[1].c_str()) == -1) {
                    perror("cd");
                }

                continue;
            }

            if (args[0] == "pwd") {

                char pwd[1024];

                if (getcwd(pwd, sizeof(pwd)) == nullptr) {
                    perror("pwd");
                }
                else {
                    cout << pwd << endl;
                }

                continue;
            }

            if (args[0] == "help") {

                cout << "Built-in commands:\n";
                cout << "cd <directory> - Change directory\n";
                cout << "pwd - Print working directory\n";
                cout << "help - Display available commands\n";
                cout << "exit - Exit shell\n";

                cout << "\nSupported operators:\n";
                cout << "|  - Pipeline\n";
                cout << ">  - Output redirection\n";
                cout << ">> - Append output\n";
                cout << "<  - Input redirection\n";
                cout << "2> - Error redirection\n";

                continue;
            }
        }

        // 6. Create N-1 pipes
        // For a single command, this vector is empty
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

        // 7. Create N child processes
        for (int i = 0; i < n; i++) {

            pid_t pid = fork();

            if (pid == 0) {

                // Connect stdin to previous pipe
                if (i > 0) {

                    if (dup2(pipes[i - 1][0],
                             STDIN_FILENO) == -1) {

                        perror("dup2");
                        _exit(1);
                    }
                }

                // Connect stdout to current pipe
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

                // Apply command-specific redirections
                // AFTER establishing pipe connections
                for (const auto& re :
                     commands[i].redirections) {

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

                    if (fd != re.target_fd &&
                        close(fd) == -1) {

                        perror("close");
                        _exit(1);
                    }
                }

                // Prepare arguments for execvp()
                vector<char*> args;

                for (auto& str : commands[i].args) {
                    args.push_back(&str[0]);
                }

                args.push_back(nullptr);

                // Execute command
                execvp(args[0], args.data());

                perror("execvp");
                _exit(1);
            }
            else if (pid > 0) {

                // Store successfully created child
                pids.push_back(pid);
            }
            else {
                perror("fork");
                valid = false;
                break;
            }
        }

        // 8. Parent closes all pipe descriptors
        for (int j = 0; j < n - 1; j++) {
            close(pipes[j][0]);
            close(pipes[j][1]);
        }

        // 9. Handle partial fork failure
        if (!valid) {

            for (pid_t pid : pids) {
                kill(pid, SIGKILL);
            }
        }

        // 10. Wait for all children
        for (pid_t pid : pids) {

            pid_t result;

            do {
                result = waitpid(pid, nullptr, 0);
            } while (result == -1 && errno == EINTR);

            if (result == -1) {
                perror("waitpid");
            }
        }
    }

    return 0;
}

