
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

        // 3. Detect and parse pipeline
        vector<string> left;
        vector<string> right;

        bool p = false;
        bool valid = true;

        for (const auto& s : tokens) {

            if (s == "|") {

                if (p) {
                    cerr << "Multiple pipes not supported yet\n";
                    valid = false;
                    break;
                }

                p = true;
                continue;
            }

            if (p)
                right.push_back(s);
            else
                left.push_back(s);
        }

        if (!valid)
            continue;

        // 4. Execute pipeline
        if (p) {

            if (left.empty()) {
                cerr << "Missing left command\n";
                continue;
            }

            if (right.empty()) {
                cerr << "Missing right command\n";
                continue;
            }

            // Reject redirection inside pipelines for now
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

            // Reject built-in commands inside pipelines
            if (left[0] == "cd" || left[0] == "exit" ||
                left[0] == "pwd" || left[0] == "help" ||
                right[0] == "cd" || right[0] == "exit" ||
                right[0] == "pwd" || right[0] == "help") {

                cerr << "Built-ins in pipes not supported yet\n";
                continue;
            }

            // Prepare arguments
            vector<char*> left_args;
            vector<char*> right_args;

            for (auto& str : left) {
                left_args.push_back(&str[0]);
            }

            left_args.push_back(nullptr);

            for (auto& str : right) {
                right_args.push_back(&str[0]);
            }

            right_args.push_back(nullptr);

            // Create pipe
            int pipefd[2];

            if (pipe(pipefd) == -1) {
                perror("pipe");
                continue;
            }

            // Create first child
            pid_t pid1 = fork();

            if (pid1 == -1) {
                perror("fork");

                close(pipefd[0]);
                close(pipefd[1]);

                continue;
            }

            if (pid1 == 0) {

                // Redirect stdout to pipe write end
                if (dup2(pipefd[1], STDOUT_FILENO) == -1) {
                    perror("dup2");
                    _exit(1);
                }

                // Close original pipe descriptors
                close(pipefd[0]);
                close(pipefd[1]);

                // Execute left command
                execvp(left_args[0], left_args.data());

                perror("execvp");
                _exit(1);
            }

            // Create second child
            pid_t pid2 = fork();

            if (pid2 == -1) {
                perror("fork");

                close(pipefd[0]);
                close(pipefd[1]);

                // Terminate and reap first child
                kill(pid1, SIGKILL);

                while (waitpid(pid1, nullptr, 0) == -1 &&
                       errno == EINTR) {}

                continue;
            }

            if (pid2 == 0) {

                // Redirect stdin to pipe read end
                if (dup2(pipefd[0], STDIN_FILENO) == -1) {
                    perror("dup2");
                    _exit(1);
                }

                // Close original pipe descriptors
                close(pipefd[0]);
                close(pipefd[1]);

                // Execute right command
                execvp(right_args[0], right_args.data());

                perror("execvp");
                _exit(1);
            }

            // Parent closes both pipe descriptors
            close(pipefd[0]);
            close(pipefd[1]);

            // Wait for both children
            while (waitpid(pid1, nullptr, 0) == -1 &&
                   errno == EINTR) {}

            while (waitpid(pid2, nullptr, 0) == -1 &&
                   errno == EINTR) {}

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

